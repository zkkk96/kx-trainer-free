#pragma once

#include "lamplighter/map_context.h"
#include "nodes/node_data.h"

#include <chrono>
#include <cstdint>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace kx {

class Hack;

namespace nodes {

/// Draws the read-only resource-node teleport window.
class NodesUi {
public:
    /// Creates the window rooted at the DLL's `nodes` data directory.
    NodesUi();

    /// Opens the node window.
    void open() { m_open = true; }

    /// Resets session polling when the main menu is hidden.
    void suspend();

    /// Draws the window and handles explicit teleport clicks.
    void render(Hack& hack);

private:
    /// Polls MumbleLink at a fixed interval and reloads the map on a map change.
    void refreshSession();

    /// Reloads the map file for the current map ID.
    void reloadMap();

    /// Loads the map catalog on first use.
    void ensureCatalog();

    /// Re-scans the maps directory and refreshes the catalog.
    void reloadCatalog();

    /// Loads the selected map when it differs from the current map.
    void reloadPreview();

    /// Selects a catalog map and resets per-map filters and status.
    void selectMap(std::uint32_t mapId);

    /// Draws the table of every map that has node data.
    void renderCatalog();

    /// Draws the filters, node list and teleport actions. Preview maps pass `allowTeleport = false`.
    void renderMap(Hack& hack, const NodeMap& map, bool allowTeleport);

    /// Teleports to `node` when it belongs to the current map.
    void teleportTo(Hack& hack, const Node& node, const NodeMap& map, bool allowTeleport);

    /// Sets the status line and writes it to the shared log.
    void report(const std::string& message, bool error);

    lamplighter::MapContext m_mapContext;
    NodeStore m_store;
    std::optional<lamplighter::MapSession> m_live;
    NodeMap m_map;
    NodeMap m_previewMap;
    std::vector<NodeMapSummary> m_catalog;
    std::chrono::steady_clock::time_point m_nextRead{};
    std::uint32_t m_loadedMapId = 0;
    std::uint32_t m_selectedMapId = 0;
    bool m_catalogLoaded = false;
    bool m_open = false;
    bool m_sortByDistance = false;
    bool m_raiseLanding = false;
    bool m_hideVisited = false;
    int m_typeFilter = 0;
    bool m_statusError = false;
    std::string m_status;
    std::set<std::string> m_visited;
};

} // namespace nodes
} // namespace kx