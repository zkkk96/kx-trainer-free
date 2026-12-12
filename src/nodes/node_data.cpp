#include "nodes/node_data.h"

#include "internal/nlohmann/json.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <fstream>
#include <limits>
#include <map>
#include <set>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace kx::nodes {
namespace {

using Json = nlohmann::json;
using Path = std::filesystem::path;

constexpr std::uint32_t kSchemaVersion = 1;
constexpr const char* kCoordinateSystem = "kx-trainer-native";
constexpr std::uintmax_t kMaxFileBytes = 4 * 1024 * 1024;
constexpr std::size_t kMaxNodes = 10000;

/// Reads a bounded JSON object from `path`. A missing file yields a null document.
std::string readDocument(const Path& path, Json& document) {
    std::error_code error;
    const bool exists = std::filesystem::exists(path, error);
    if (error)
        return "Could not inspect the node JSON file (" + std::to_string(error.value()) + ").";
    if (!exists) {
        document = nullptr;
        return {};
    }

    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file)
        return "Could not open the node JSON file for reading.";
    const auto length = file.tellg();
    if (length < 0 || static_cast<std::uintmax_t>(length) > kMaxFileBytes)
        return "Could not read the node JSON file size, or it exceeds 4 MiB.";
    std::string contents(static_cast<std::size_t>(length), '\0');
    file.seekg(0);
    if (!file.read(contents.data(), static_cast<std::streamsize>(contents.size())) ||
        file.peek() != std::char_traits<char>::eof() || file.bad())
        return "Could not read the complete node JSON file.";
    document = Json::parse(contents, nullptr, false);
    if (!document.is_object())
        return "Expected a valid JSON object.";
    return {};
}

/// Reads a nonnegative 32-bit integer from `object[key]` into `value`.
bool readUnsigned(const Json& object, const char* key, std::uint32_t& value) {
    const auto field = object.find(key);
    if (field == object.end() || !field->is_number_unsigned() ||
        field->get<std::uint64_t>() > std::numeric_limits<std::uint32_t>::max())
        return false;
    value = field->get<std::uint32_t>();
    return true;
}

/// Reads the coordinate at `object[key]` into `value` when representable as a finite float.
bool readCoordinate(const Json& object, const char* key, float& value) {
    const auto field = object.find(key);
    if (field == object.end() || !field->is_number())
        return false;
    const double number = field->get<double>();
    if (!std::isfinite(number) || std::abs(number) > std::numeric_limits<float>::max())
        return false;
    value = static_cast<float>(number);
    return true;
}

/// Decodes `document` for `mapId`, returning a map with `error` set on any invalid field.
NodeMap parseDocument(const Json& document, std::uint32_t mapId) {
    NodeMap result;
    result.mapId = mapId;

    std::uint32_t version = 0;
    std::uint32_t fileMap = 0;
    const auto units = document.find("coordinateSystem");
    const auto records = document.find("nodes");
    if (!readUnsigned(document, "schemaVersion", version) || version != kSchemaVersion ||
        !readUnsigned(document, "mapId", fileMap) || fileMap != mapId ||
        units == document.end() || !units->is_string() || units->get<std::string>() != kCoordinateSystem ||
        records == document.end() || !records->is_array()) {
        result.error = "Expected native resource-node JSON for this map (schema version 1).";
        return result;
    }

    if (records->size() > kMaxNodes) {
        result.error = "The node file contains too many entries.";
        return result;
    }

    const auto name = document.find("mapName");
    if (name != document.end()) {
        if (!name->is_string()) {
            result.error = "The map name is not a string.";
            return result;
        }
        result.mapName = name->get<std::string>();
    }

    std::vector<Node> nodes;
    nodes.reserve(records->size());
    std::set<std::string> ids;
    std::size_t entryNumber = 0;
    for (const auto& record : *records) {
        ++entryNumber;
        if (!record.is_object()) {
            result.error = "Invalid node entry " + std::to_string(entryNumber) + ".";
            return result;
        }

        const auto id = record.find("id");
        const auto type = record.find("type");
        const auto nodeName = record.find("name");
        if (id == record.end() || !id->is_string() || id->get<std::string>().empty() ||
            type == record.end() || !type->is_string() || type->get<std::string>().empty() ||
            nodeName == record.end() || !nodeName->is_string()) {
            result.error = "Invalid node fields at entry " + std::to_string(entryNumber) + ".";
            return result;
        }

        Node node;
        node.id = id->get<std::string>();
        node.type = type->get<std::string>();
        node.name = nodeName->get<std::string>();
        if (!ids.insert(node.id).second) {
            result.error = "Duplicate node ID at entry " + std::to_string(entryNumber) + ".";
            return result;
        }
        if (!readCoordinate(record, "x", node.position.x) ||
            !readCoordinate(record, "y", node.position.y) ||
            !readCoordinate(record, "z", node.position.z) ||
            !readUnsigned(record, "order", node.order) || node.order == 0) {
            result.error = "Invalid node coordinates or order at entry " + std::to_string(entryNumber) + ".";
            return result;
        }
        nodes.push_back(std::move(node));
    }

    result.nodes = std::move(nodes);
    return result;
}

} // namespace

NodeStore::NodeStore(std::filesystem::path root) : m_root(std::move(root)) {}

NodeMap NodeStore::load(std::uint32_t mapId) const {
    NodeMap result;
    result.mapId = mapId;
    if (m_root.empty()) {
        result.error = "The resource-node data directory is unavailable.";
        return result;
    }
    if (mapId == 0) {
        result.error = "No active map.";
        return result;
    }

    const Path path = m_root / "maps" / (std::to_string(mapId) + ".json");
    Json document;
    const std::string error = readDocument(path, document);
    if (!error.empty()) {
        result.error = error;
        return result;
    }
    if (document.is_null())
        return result;
    return parseDocument(document, mapId);
}

std::vector<NodeMapSummary> NodeStore::listMaps() const {
    std::vector<NodeMapSummary> summaries;
    if (m_root.empty())
        return summaries;

    const Path mapsDirectory = m_root / "maps";
    std::error_code error;
    if (!std::filesystem::is_directory(mapsDirectory, error) || error)
        return summaries;

    // Use the error_code overloads so a permissions problem cannot throw out of the UI.
    std::filesystem::directory_iterator iterator(mapsDirectory, error);
    const std::filesystem::directory_iterator end;
    while (!error && iterator != end) {
        const auto& entry = *iterator;

        std::error_code entryError;
        if (entry.is_regular_file(entryError) && !entryError &&
            entry.path().extension() == ".json") {
            // Map files are named by their numeric map ID, for example 1550.json.
            const std::string stem = entry.path().stem().string();
            std::uint32_t mapId = 0;
            const auto parsed = std::from_chars(stem.data(), stem.data() + stem.size(), mapId);
            if (parsed.ec == std::errc{} && parsed.ptr == stem.data() + stem.size() && mapId != 0) {
                const NodeMap map = load(mapId);

                // The catalog answers "which maps have gathering points", so skip valid empty files.
                if (!map.error.empty() || !map.nodes.empty()) {
                    NodeMapSummary summary;
                    summary.mapId = mapId;
                    summary.mapName = map.mapName.empty() ? "Map " + std::to_string(mapId) : map.mapName;
                    summary.nodeCount = map.nodes.size();
                    summary.error = map.error;

                    std::map<std::string, std::size_t> counts;
                    for (const auto& node : map.nodes)
                        ++counts[node.type];
                    summary.typeCounts.reserve(counts.size());
                    for (const auto& [type, count] : counts)
                        summary.typeCounts.push_back(NodeTypeCount{ type, count });

                    summaries.push_back(std::move(summary));
                }
            }
        }

        iterator.increment(error);
    }

    std::sort(summaries.begin(), summaries.end(),
              [](const NodeMapSummary& left, const NodeMapSummary& right) {
                  if (left.mapName != right.mapName)
                      return left.mapName < right.mapName;
                  return left.mapId < right.mapId;
              });
    return summaries;
}

std::string nodeTypeLabel(const std::string& type) {
    if (type == "flax")
        return "Flax (亚麻)";
    if (type == "rich_iron")
        return "Rich Iron (富铁矿)";
    if (type == "rich_platinum")
        return "Rich Platinum (富铂矿)";
    if (type == "rich_mithril")
        return "Rich Mithril (富秘银矿)";
    if (type == "rich_orichalcum")
        return "Rich Orichalcum (富奥里卡铜矿)";
    if (type == "rich_silver")
        return "Rich Silver (富银矿)";
    if (type == "rich_vein")
        return "Rich Vein (富矿)";
    if (type == "honeyflower")
        return "Honey Flower (蜜花)";
    if (type == "lowland_pine_sapling")
        return "Lowland Pine Sapling (低地松树树苗)";
    if (type == "titan_heatstone")
        return "Titan Heatstone (泰坦热力石)";
    if (type == "mursaat_obsidian")
        return "Mursaat Obsidian (末世魔黑曜石)";
    return type;
}

std::string nodeTypeShortLabel(const std::string& type) {
    if (type == "flax")
        return "Flax";
    if (type == "rich_iron")
        return "Rich Iron";
    if (type == "rich_platinum")
        return "Rich Platinum";
    if (type == "rich_mithril")
        return "Rich Mithril";
    if (type == "rich_orichalcum")
        return "Rich Orichalcum";
    if (type == "rich_silver")
        return "Rich Silver";
    if (type == "rich_vein")
        return "Rich Vein";
    if (type == "honeyflower")
        return "Honey Flower";
    if (type == "lowland_pine_sapling")
        return "Lowland Pine Sapling";
    if (type == "titan_heatstone")
        return "Titan Heatstone";
    if (type == "mursaat_obsidian")
        return "Mursaat Obsidian";
    return type;
}

} // namespace kx::nodes