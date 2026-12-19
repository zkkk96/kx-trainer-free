#include "nodes/node_data.h"

#include <algorithm>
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

/// Node counts shipped for the bundled gathering, chest, mirror and vendor maps.
const std::map<std::uint32_t, std::size_t> kExpectedCounts = {
    { 15, 1 }, { 17, 2 }, { 19, 1 }, { 20, 2 }, { 21, 3 }, { 22, 5 },
    { 23, 4 }, { 24, 3 }, { 25, 3 }, { 26, 2 }, { 27, 3 }, { 28, 1 },
    { 29, 2 }, { 30, 4 }, { 31, 3 }, { 32, 3 }, { 34, 2 }, { 35, 1 },
    { 39, 4 }, { 51, 4 }, { 53, 3 }, { 54, 3 }, { 62, 4 }, { 65, 4 },
    { 73, 3 }, { 873, 1 }, { 988, 4 }, { 1015, 3 },
    { 1045, 8 }, { 1052, 16 }, { 1165, 5 }, { 1178, 1 }, { 1195, 10 },
    { 1210, 3 }, { 1211, 2 }, { 1226, 3 }, { 1228, 1 }, { 1248, 2 }, { 1301, 11 },
    { 1343, 174 },
    { 1510, 12 }, { 1517, 8 }, { 1526, 9 }, { 1550, 146 }, { 1575, 54 },
    { 1593, 26 }, { 1595, 23 }, { 1622, 30 }, { 1633, 29 },
};

const std::set<std::string> kKnownTypes = {
    "flax", "rich_iron", "rich_platinum", "rich_mithril",
    "rich_orichalcum", "rich_silver", "rich_vein",
    "honeyflower", "lowland_pine_sapling", "titan_heatstone", "mursaat_obsidian",
    "greater_arcane_chest", "magic_mirror",
    "hidden_chest_large", "hidden_chest_medium", "hidden_chest",
    "essence_chest_resilience", "essence_chest_valor", "essence_chest_vigilance",
    "eternal_ice", "pact_supply_agent", "norn_chest",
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

        const bool chestMap = mapId == 1510 || mapId == 1517 || mapId == 1526;
        if (mapId == 1517)
            check(map.mapName == u8"阿姆尼塔斯", "Missing Chinese map name");
        if (mapId == 1593)
            check(map.mapName == u8"星光林地", "Missing Chinese map name");
        if (mapId == 1633)
            check(map.mapName == u8"魔泉空洞", "Missing Chinese map name");
        if (mapId == 1343)
            check(map.mapName == u8"波卓拉边境", "Missing Chinese map name");
        if (mapId == 15)
            check(map.mapName == u8"女王谷", "Missing Chinese map name");
        if (mapId == 19)
            check(map.mapName == u8"阿什福德平原", "Missing Chinese map name");
        if (mapId == 28)
            check(map.mapName == u8"旅者丘陵", "Missing Chinese map name");
        if (mapId == 34)
            check(map.mapName == u8"卡勒顿之森", "Missing Chinese map name");
        if (mapId == 35)
            check(map.mapName == u8"度量领域", "Missing Chinese map name");
        if (mapId == 873)
            check(map.mapName == u8"南阳海湾", "Missing Chinese map name");
        if (mapId == 988)
            check(map.mapName == u8"干涸高地", "Missing Chinese map name");
        if (mapId == 1015)
            check(map.mapName == u8"白银荒地", "Missing Chinese map name");
        if (chestMap)
            check(nodeTypeLabel("greater_arcane_chest") == u8"大型秘法宝箱",
                  "Missing Chinese chest label");
        std::set<std::string> ids;
        for (const auto& node : map.nodes) {
            check((node.type == "greater_arcane_chest") == chestMap,
                  "Unexpected chest category on map " + std::to_string(mapId));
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
    check(total == 651, "Unexpected total number of shipped nodes");
}

/// Verifies the map catalog reports every expected map with consistent type counts.
void testCatalog(const Path& root) {
    NodeStore store(root);
    const auto catalog = store.listMaps();
    check(catalog.size() == kExpectedCounts.size(), "The map catalog has an unexpected number of entries");

    std::set<std::uint32_t> mapIds;
    std::size_t total = 0;
    for (const auto& summary : catalog) {
        check(summary.error.empty(),
              "A catalog map failed to load: " + std::to_string(summary.mapId) + " " + summary.error);
        check(summary.mapId != 0 && !summary.mapName.empty(), "Catalog entry has no map ID or name");
        check(mapIds.insert(summary.mapId).second,
              "The map catalog contains a duplicate map ID: " + std::to_string(summary.mapId));

        const auto expected = kExpectedCounts.find(summary.mapId);
        check(expected != kExpectedCounts.end(),
              "The map catalog contains an unexpected map: " + std::to_string(summary.mapId));
        check(summary.nodeCount == expected->second,
              "Catalog node count does not match map " + std::to_string(summary.mapId));

        std::size_t counted = 0;
        for (const auto& typeCount : summary.typeCounts) {
            check(!typeCount.type.empty() && typeCount.count > 0,
                  "Catalog has an empty type or zero count on map " + std::to_string(summary.mapId));
            if (kKnownTypes.count(typeCount.type) != 0)
                check(nodeTypeShortLabel(typeCount.type) != typeCount.type,
                      "Known node type is missing a short label: " + typeCount.type);
            counted += typeCount.count;
        }
        check(counted == summary.nodeCount,
              "Catalog type counts do not add up on map " + std::to_string(summary.mapId));
        total += summary.nodeCount;
    }
    check(total == 651, "Unexpected total number of nodes in the catalog");

    check(std::is_sorted(catalog.begin(), catalog.end(),
                         [](const NodeMapSummary& left, const NodeMapSummary& right) {
                             if (left.mapName != right.mapName)
                                 return left.mapName < right.mapName;
                             return left.mapId < right.mapId;
                         }),
          "The map catalog is not sorted by map name");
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

    writeFixture(mapPath, R"({"schemaVersion":1,"mapId":123,"mapName":"Custom map","coordinateSystem":"kx-trainer-native","nodes":[]})");
    check(store.load(123).mapName == "Custom map", "Localization replaced a custom map name");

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
        if (argc >= 3 && std::string_view(argv[1]) == "catalog") {
            testCatalog(std::filesystem::path(argv[2]));
            std::cout << "Node catalog OK\n";
            return 0;
        }
        if (argc >= 2 && std::string_view(argv[1]) == "validation") {
            testValidation();
            std::cout << "Node validation OK\n";
            return 0;
        }
        std::cerr << "Usage: NodeDataTests templates <data/nodes> | catalog <data/nodes> | validation\n";
        return 2;
    } catch (const std::exception& error) {
        std::cerr << "FAILED: " << error.what() << "\n";
        return 1;
    }
}
