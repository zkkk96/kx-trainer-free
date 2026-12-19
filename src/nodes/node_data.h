#pragma once

#include "config.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace kx::nodes {

struct NodeType {
    const char* key;
    const char* label;
};

inline constexpr NodeType kNodeTypes[] = {
    { "greater_arcane_chest", "大型秘法宝箱" },
    { "magic_mirror", "魔镜" },
    { "hidden_chest_large", "大型隐秘宝箱" },
    { "hidden_chest_medium", "中型隐秘宝箱" },
    { "hidden_chest", "隐秘宝箱（未分级）" },
    { "essence_chest_resilience", "坚韧宝箱" },
    { "essence_chest_valor", "勇气宝箱" },
    { "essence_chest_vigilance", "警惕宝箱" },
    { "eternal_ice", "永恒之冰节点" },
    { "pact_supply_agent", "契约团探员" },
    { "norn_chest", "诺恩宝箱" },
    { "flax", "亚麻" },
    { "rich_iron", "富铁矿" },
    { "rich_platinum", "富白金矿" },
    { "rich_mithril", "富秘银矿" },
    { "rich_orichalcum", "富星陨矿" },
    { "rich_silver", "富银矿" },
    { "rich_vein", "富矿" },
    { "honeyflower", "蜜花" },
    { "lowland_pine_sapling", "低地松树树苗" },
    { "titan_heatstone", "泰坦热力石" },
    { "mursaat_obsidian", "末世魔黑曜石" },
};

/// A single resource-node spawn point loaded from a map file.
struct Node {
    std::string id;
    std::string type;
    std::string name;
    Config::Position position;
    std::uint32_t order = 0;
};

/// The nodes of one map, or an error describing why the file could not be used.
struct NodeMap {
    std::uint32_t mapId = 0;
    std::string mapName;
    std::vector<Node> nodes;
    std::string error;
};

/// One node type and how many points the map contains for it.
struct NodeTypeCount {
    std::string type;
    std::size_t count = 0;
};

/// A compact description of one map file for the map catalog.
struct NodeMapSummary {
    std::uint32_t mapId = 0;
    std::string mapName;
    std::size_t nodeCount = 0;
    std::vector<NodeTypeCount> typeCounts;
    std::string error;
};

/// Reads the read-only resource-node files shipped next to the DLL.
class NodeStore {
public:
    /// Uses `root` as the `nodes` directory without touching disk at construction.
    explicit NodeStore(std::filesystem::path root);

    /// Loads `<root>/maps/<mapId>.json`. A missing file yields an empty map without an error.
    NodeMap load(std::uint32_t mapId) const;

    /// Lists every map file that has nodes, sorted by map name. Invalid files are included with `error`.
    std::vector<NodeMapSummary> listMaps() const;

private:
    std::filesystem::path m_root;
};

/// Returns a short human-readable label for a node `type`.
std::string nodeTypeLabel(const std::string& type);

/// Returns a compact label suitable for the map catalog.
std::string nodeTypeShortLabel(const std::string& type);

} // namespace kx::nodes