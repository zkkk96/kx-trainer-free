#pragma once

#include "config.h"

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace kx::nodes {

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

/// Reads the read-only resource-node files shipped next to the DLL.
class NodeStore {
public:
    /// Uses `root` as the `nodes` directory without touching disk at construction.
    explicit NodeStore(std::filesystem::path root);

    /// Loads `<root>/maps/<mapId>.json`. A missing file yields an empty map without an error.
    NodeMap load(std::uint32_t mapId) const;

private:
    std::filesystem::path m_root;
};

/// Returns a short human-readable label for a node `type`.
std::string nodeTypeLabel(const std::string& type);

} // namespace kx::nodes