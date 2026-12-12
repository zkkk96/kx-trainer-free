#pragma once

#include "lamplighter/map_context.h"
#include "nodes/node_data.h"

#include <chrono>
#include <cstdint>
#include <optional>
#include <set>
#include <string>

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

    /// Draws the map header, filters, list and teleport actions.
    void renderMap(Hack& hack);

    /// Sets the status line and writes it to the shared log.
    void report(const std::string& message, bool error);

    lamplighter::MapContext m_mapContext;
    NodeStore m_store;
    std::optional<lamplighter::MapSession> m_live;
    NodeMap m_map;
    std::chrono::steady_clock::time_point m_nextRead{};
    std::uint32_t m_loadedMapId = 0;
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