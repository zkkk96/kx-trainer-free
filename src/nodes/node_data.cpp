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
        return "无法检查资源点文件（错误码 " + std::to_string(error.value()) + "）。";
    if (!exists) {
        document = nullptr;
        return {};
    }

    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file)
        return "无法打开资源点文件。";
    const auto length = file.tellg();
    if (length < 0 || static_cast<std::uintmax_t>(length) > kMaxFileBytes)
        return "无法读取资源点文件大小，或文件超过 4 MiB。";
    std::string contents(static_cast<std::size_t>(length), '\0');
    file.seekg(0);
    if (!file.read(contents.data(), static_cast<std::streamsize>(contents.size())) ||
        file.peek() != std::char_traits<char>::eof() || file.bad())
        return "资源点文件读取不完整。";
    document = Json::parse(contents, nullptr, false);
    if (!document.is_object())
        return "JSON 对象无效。";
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

// Translate bundled map names without replacing custom map labels.
std::string displayMapName(const std::string& name) {
    static const std::map<std::string, const char*> names = {
        { "Queensdale", "女王谷" },
        { "Plains of Ashford", "阿什福德平原" },
        { "Wayfarer Foothills", "旅者丘陵" },
        { "Caledon Forest", "卡勒顿之森" },
        { "Metrica Province", "度量领域" },
        { "Southsun Cove", "南阳海湾" },
        { "Dry Top", "干涸高地" },
        { "The Silverwastes", "白银荒地" },
        { "Harathi Hinterlands", "哈拉希腹地" },
        { "Blazeridge Steppes", "裂脊草原" },
        { "Fields of Ruin", "废墟原野" },
        { "Fireheart Rise", "炎心高地" },
        { "Kessex Hills", "凯席斯山" },
        { "Gendarran Fields", "甘达拉战区" },
        { "Iron Marches", "钢铁平原" },
        { "Dredgehaunt Cliffs", "掘洞悬崖" },
        { "Lornar's Pass", "罗纳通道" },
        { "Timberline Falls", "林线瀑布" },
        { "Frostgorge Sound", "霜谷之音" },
        { "Snowden Drifts", "漂流雪境" },
        { "Diessa Plateau", "底耶沙高地" },
        { "Mount Maelstrom", "漩涡山" },
        { "Straits of Devastation", "浩劫海峡" },
        { "Sparkfly Fen", "闪萤沼泽" },
        { "Brisban Wildlands", "布里斯班野地" },
        { "Cursed Shore", "诅咒海岸" },
        { "Malchor's Leap", "马尔科之跃" },
        { "Bloodtide Coast", "血潮海岸" },
        { "Tangled Depths", "缠藤深渊" },
        { "Verdant Brink", "苍翠边界" },
        { "Bloodstone Fen", "血石沼泽" },
        { "Bitterfrost Frontier", "酷寒前线" },
        { "Draconis Mons", "巨龙之山" },
        { "Crystal Oasis", "水晶绿洲" },
        { "Desert Highlands", "沙漠高地" },
        { "The Desolation", "荒芜之地" },
        { "Elon Riverlands", "伊伦河湾" },
        { "Domain of Vabbi", "瓦比领域" },
        { "Jahai Bluffs", "亚哈悬崖" },
        { "Skywatch Archipelago", "天空哨站群岛" },
        { "Amnytas", "阿姆尼塔斯" },
        { "Inner Nayos", "纳约斯内层" },
        { "Lowland Shore", "低地海岸" },
        { "Mistburned Barrens", "雾灼荒地" },
        { "Starlit Weald", "星光林地" },
        { "Shipwreck Strand", "船难海岸" },
        { "Eternity's Garden", "永恒花园" },
        { "Leyspring Hollows", "魔泉空洞" },
        { "Bjora Marches", "波卓拉边境" },
    };
    const auto it = names.find(name);
    return it == names.end() ? name : it->second;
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
        result.error = "资源点文件与当前地图或格式版本不符，请使用第 1 版格式。";
        return result;
    }

    if (records->size() > kMaxNodes) {
        result.error = "文件中的点位数量超过上限。";
        return result;
    }

    const auto name = document.find("mapName");
    if (name != document.end()) {
        if (!name->is_string()) {
            result.error = "地图名称必须是文本。";
            return result;
        }
        result.mapName = displayMapName(name->get<std::string>());
    }

    std::vector<Node> nodes;
    nodes.reserve(records->size());
    std::set<std::string> ids;
    std::size_t entryNumber = 0;
    for (const auto& record : *records) {
        ++entryNumber;
        if (!record.is_object()) {
            result.error = "无效的点位记录，序号 " + std::to_string(entryNumber) + "。";
            return result;
        }

        const auto id = record.find("id");
        const auto type = record.find("type");
        const auto nodeName = record.find("name");
        if (id == record.end() || !id->is_string() || id->get<std::string>().empty() ||
            type == record.end() || !type->is_string() || type->get<std::string>().empty() ||
            nodeName == record.end() || !nodeName->is_string()) {
            result.error = "点位字段无效，序号 " + std::to_string(entryNumber) + "。";
            return result;
        }

        Node node;
        node.id = id->get<std::string>();
        node.type = type->get<std::string>();
        node.name = nodeName->get<std::string>();
        if (!ids.insert(node.id).second) {
            result.error = "点位 ID 重复，序号 " + std::to_string(entryNumber) + "。";
            return result;
        }
        if (!readCoordinate(record, "x", node.position.x) ||
            !readCoordinate(record, "y", node.position.y) ||
            !readCoordinate(record, "z", node.position.z) ||
            !readUnsigned(record, "order", node.order) || node.order == 0) {
            result.error = "坐标或顺序无效，序号 " + std::to_string(entryNumber) + "。";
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
        result.error = "无法访问资源点数据目录。";
        return result;
    }
    if (mapId == 0) {
        result.error = "当前未进入地图。";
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
                    summary.mapName = map.mapName.empty() ? "地图 " + std::to_string(mapId) : map.mapName;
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
    for (const auto& entry : kNodeTypes)
        if (type == entry.key)
            return entry.label;
    return type;
}

std::string nodeTypeShortLabel(const std::string& type) {
    return nodeTypeLabel(type);
}

} // namespace kx::nodes
