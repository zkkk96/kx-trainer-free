#include "nodes/node_data.h"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {

using namespace kx::nodes;
using Path = std::filesystem::path;

/// Throws a test failure with `message` when `condition` is false.
void check(bool condition, std::string_view message) {
    if (!condition)
        throw std::runtime_error(std::string(message));
}

/// Node counts shipped for the bundled data (flax, rich ore, and Janthir Wilds gathering).
const std::map<std::uint32_t, std::size_t> kExpectedCounts = {
    { 17, 1 }, { 20, 1 }, { 21, 2 }, { 22, 3 }, { 23, 3 }, { 24, 2 }, { 25, 2 },
    { 26, 1 }, { 27, 2 }, { 29, 1 }, { 30, 2 }, { 31, 2 }, { 32, 2 }, { 39, 2 },
    { 51, 1 }, { 53, 2 }, { 54, 2 }, { 62, 2 }, { 65, 2 }, { 73, 1 },
    { 1045, 8 }, { 1052, 16 }, { 1165, 5 }, { 1178, 1 }, { 1195, 10 },
    { 1210, 3 }, { 1211, 2 }, { 1226, 3 }, { 1228, 1 }, { 1248, 2 }, { 1301, 11 },
    { 1550, 146 }, { 1575, 54 },
};

const std::set<std::string> kKnownTypes = {
    "flax", "rich_iron", "rich_platinum", "rich_mithril",
    "rich_orichalcum", "rich_silver", "rich_vein",
    "honeyflower", "lowland_pine_sapling", "titan_heatstone", "mursaat_obsidian",
};

/// Verifies every shipped map file loads with the expected size and valid fields.
void testTemplates(const Path& root) {
    NodeStore store(root);
    check(std::filesystem::is_directory(root / "maps"), "Node maps directory is missing");

    std::size_t fileCount = 0;
    for (const auto& entry : std::filesystem::directory_iterator(root / "maps")) {
        if (entry.is_regular_file() && entry.path().extension() == ".json")
            ++fileCount;
    }
    check(fileCount == kExpectedCounts.size(), "Unexpected number of node map files");

    std::size_t total = 0;
    for (const auto& [mapId, expectedCount] : kExpectedCounts) {
        const auto map = store.load(mapId);
        check(map.error.empty(), "A shipped node map failed to load: " + std::to_string(mapId) + " " + map.error);
        check(map.mapId == mapId, "Loaded map ID does not match the file: " + std::to_string(mapId));
        check(map.nodes.size() == expectedCount, "Unexpected node count for map " + std::to_string(mapId));
        check(!map.mapName.empty(), "Map name is missing for " + std::to_string(mapId));

        std::set<std::string> ids;
        for (const auto& node : map.nodes) {
            check(!node.id.empty() && ids.insert(node.id).second,
                  "Duplicate or empty node ID on map " + std::to_string(mapId));
            check(node.order > 0, "Node order must be positive on map " + std::to_string(mapId));
            check(std::isfinite(node.position.x) && std::isfinite(node.position.y) &&
                      std::isfinite(node.position.z),
                  "Non-finite node coordinate on map " + std::to_string(mapId));
            check(!node.type.empty(), "Node type is empty on map " + std::to_string(mapId));
            if (kKnownTypes.count(node.type) != 0)
                check(nodeTypeLabel(node.type) != node.type,
                      "Known node type is missing a label: " + node.type);
        }
        total += map.nodes.size();
    }
    check(total == 298, "Unexpected total number of shipped nodes");
}

/// Writes exactly `text` to the disposable fixture at `path`.
void writeFixture(const Path& path, std::string_view text) {
    std::ofstream stream(path, std::ios::binary | std::ios::trunc);
    stream.write(text.data(), static_cast<std::streamsize>(text.size()));
    stream.close();
    check(static_cast<bool>(stream), "Could not create a JSON fixture");
}

/// Verifies valid files load and malformed files are rejected.
void testValidation() {
    const Path root = std::filesystem::temp_directory_path() / "kx-node-data-test";
    std::error_code error;
    std::filesystem::remove_all(root, error);
    std::filesystem::create_directories(root / "maps", error);
    check(!error, "Could not create the test fixture directory");

    NodeStore store(root);
    check(store.load(123).nodes.empty() && store.load(123).error.empty(),
          "A missing map file should yield empty data without an error");

    const Path mapPath = root / "maps" / "123.json";
    writeFixture(mapPath, R"({"schemaVersion":1,"mapId":123,"coordinateSystem":"kx-trainer-native","nodes":[]})");
    const auto empty = store.load(123);
    check(empty.error.empty() && empty.nodes.empty(), "A valid empty map should load");

    writeFixture(mapPath, R"({"schemaVersion":1,"mapId":123,"coordinateSystem":"taco","nodes":[]})");
    check(!store.load(123).error.empty(), "A wrong coordinate system should be rejected");

    writeFixture(mapPath,
                 R"({"schemaVersion":1,"mapId":123,"coordinateSystem":"kx-trainer-native","nodes":[{"id":"a","type":"flax","name":"Flax","x":1,"y":2,"z":3,"order":1},{"id":"a","type":"flax","name":"Flax","x":1,"y":2,"z":3,"order":2}]})");
    check(!store.load(123).error.empty(), "Duplicate node IDs should be rejected");

    writeFixture(mapPath, R"({"schemaVersion":1,"mapId":999,"coordinateSystem":"kx-trainer-native","nodes":[]})");
    check(!store.load(123).error.empty(), "A mismatched map ID should be rejected");

    std::filesystem::remove_all(root, error);
}

} // namespace

int main(int argc, char** argv) {
    try {
        if (argc >= 3 && std::string_view(argv[1]) == "templates") {
            testTemplates(std::filesystem::path(argv[2]));
            std::cout << "Node templates OK\n";
            return 0;
        }
        if (argc >= 2 && std::string_view(argv[1]) == "validation") {
            testValidation();
            std::cout << "Node validation OK\n";
            return 0;
        }
        std::cerr << "Usage: NodeDataTests templates <data/nodes> | validation\n";
        return 2;
    } catch (const std::exception& error) {
        std::cerr << "FAILED: " << error.what() << "\n";
        return 1;
    }
}