#include "nodes/nodes_ui.h"

#include "hack.h"
#include "imgui/imgui.h"
#include "internal/hooks.h"
#include "log.h"
#include "path_util.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <string>
#include <vector>

namespace kx::nodes {
namespace {

constexpr auto kPollInterval = std::chrono::milliseconds(100);

// The keys must stay in sync with kTypeLabels.
constexpr const char* const kTypeKeys[] = {
    "",
    "flax",
    "rich_iron",
    "rich_platinum",
    "rich_mithril",
    "rich_orichalcum",
    "rich_silver",
    "rich_vein",
    "honeyflower",
    "lowland_pine_sapling",
    "titan_heatstone",
    "mursaat_obsidian",
};
constexpr const char* const kTypeLabels[] = {
    "All",
    "Flax (亚麻)",
    "Rich Iron (富铁矿)",
    "Rich Platinum (富铂矿)",
    "Rich Mithril (富秘银矿)",
    "Rich Orichalcum (富奥里卡铜矿)",
    "Rich Silver (富银矿)",
    "Rich Vein (富矿)",
    "Honey Flower (蜜花)",
    "Lowland Pine Sapling (低地松树树苗)",
    "Titan Heatstone (泰坦热力石)",
    "Mursaat Obsidian (末世魔黑曜石)",
};
constexpr int kTypeFilterCount = static_cast<int>(sizeof(kTypeLabels) / sizeof(kTypeLabels[0]));
static_assert(sizeof(kTypeKeys) / sizeof(kTypeKeys[0]) == sizeof(kTypeLabels) / sizeof(kTypeLabels[0]),
              "Node type keys and labels must match.");

/// Returns the resource-node directory next to the DLL, or an empty path.
std::filesystem::path dataDirectory() {
    const auto directory = moduleDirectory(Hooks_Module());
    return directory.empty() ? std::filesystem::path{} : std::filesystem::path(directory) / "nodes";
}

/// Returns the Euclidean distance between `origin` and `target` in native units.
double distanceBetween(const Config::Position& origin, const Config::Position& target) {
    return std::hypot(static_cast<double>(origin.x) - target.x,
                      static_cast<double>(origin.y) - target.y,
                      static_cast<double>(origin.z) - target.z);
}

struct Row {
    const Node* node = nullptr;
    std::optional<double> distance;
};

/// Filters and sorts a map's nodes for the table. `position` is null when distance is unavailable.
std::vector<Row> buildRows(const NodeMap& map, const char* selectedType, bool hideVisited,
                           const std::set<std::string>& visited, const Config::Position* position,
                           bool sortByDistance) {
    std::vector<Row> rows;
    rows.reserve(map.nodes.size());
    for (const auto& node : map.nodes) {
        if (selectedType[0] != '\0' && node.type != selectedType)
            continue;
        if (hideVisited && visited.count(node.id) != 0)
            continue;
        Row row{ &node, std::nullopt };
        if (position)
            row.distance = distanceBetween(*position, node.position);
        rows.push_back(row);
    }

    if (sortByDistance && position) {
        std::sort(rows.begin(), rows.end(), [](const Row& left, const Row& right) {
            if (left.distance != right.distance)
                return left.distance < right.distance;
            return left.node->order < right.node->order;
        });
    } else {
        std::sort(rows.begin(), rows.end(), [](const Row& left, const Row& right) {
            return left.node->order < right.node->order;
        });
    }
    return rows;
}

} // namespace

NodesUi::NodesUi() : m_store(dataDirectory()) {}

void NodesUi::suspend() {
    m_nextRead = {};
}

void NodesUi::refreshSession() {
    const auto now = std::chrono::steady_clock::now();
    if (now < m_nextRead)
        return;
    m_nextRead = now + kPollInterval;
    m_live = m_mapContext.read(now);

    const std::uint32_t mapId = m_live ? m_live->mapId : 0;
    if (mapId == m_loadedMapId)
        return;

    m_loadedMapId = mapId;
    m_selectedMapId = mapId;
    m_previewMap = {};
    m_typeFilter = 0;
    m_status.clear();
    m_statusError = false;
    reloadMap();
}

void NodesUi::reloadMap() {
    if (m_loadedMapId == 0) {
        m_map = {};
        return;
    }
    m_map = m_store.load(m_loadedMapId);
    if (!m_map.error.empty())
        Log::add("WARN: Resource Nodes: " + m_map.error);
}

void NodesUi::ensureCatalog() {
    if (m_catalogLoaded)
        return;

    m_catalog = m_store.listMaps();
    m_catalogLoaded = true;
    for (const auto& summary : m_catalog) {
        if (!summary.error.empty())
            Log::add("WARN: Resource Nodes: " + summary.error);
    }
}

void NodesUi::reloadCatalog() {
    m_catalogLoaded = false;
    ensureCatalog();
}

void NodesUi::reloadPreview() {
    if (m_selectedMapId == 0 || m_selectedMapId == m_loadedMapId) {
        m_previewMap = {};
        return;
    }

    m_previewMap = m_store.load(m_selectedMapId);
    if (!m_previewMap.error.empty())
        Log::add("WARN: Resource Nodes: " + m_previewMap.error);
}

void NodesUi::selectMap(std::uint32_t mapId) {
    if (m_selectedMapId == mapId)
        return;

    m_selectedMapId = mapId;
    m_typeFilter = 0;
    m_status.clear();
    m_statusError = false;
    reloadPreview();
}

void NodesUi::renderCatalog() {
    if (!ImGui::CollapsingHeader("Maps with node data", ImGuiTreeNodeFlags_DefaultOpen))
        return;

    if (ImGui::Button("Reload catalog")) {
        reloadCatalog();
        reloadMap();
        reloadPreview();
    }
    ImGui::SameLine();
    if (ImGui::Button("Current map"))
        selectMap(m_loadedMapId);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Show the map you are currently in. Teleporting is only available there.");

    if (m_catalog.empty()) {
        ImGui::TextWrapped("No map files were found in nodes/maps. Add <mapId>.json files and reload the catalog.");
        return;
    }

    constexpr auto flags = ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY;
    if (!ImGui::BeginTable("NodeMapCatalog", 5, flags, ImVec2(0.f, 190.f)))
        return;
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableSetupColumn("Map", ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableSetupColumn("ID", ImGuiTableColumnFlags_WidthFixed, 58.f);
    ImGui::TableSetupColumn("Nodes", ImGuiTableColumnFlags_WidthFixed, 58.f);
    ImGui::TableSetupColumn("Types", ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableSetupColumn("Current", ImGuiTableColumnFlags_WidthFixed, 64.f);
    ImGui::TableHeadersRow();

    for (const auto& summary : m_catalog) {
        ImGui::PushID(static_cast<int>(summary.mapId));
        ImGui::TableNextRow();

        ImGui::TableSetColumnIndex(0);
        if (ImGui::Selectable(summary.mapName.c_str(), summary.mapId == m_selectedMapId))
            selectMap(summary.mapId);
        if (!summary.error.empty() && ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", summary.error.c_str());

        ImGui::TableSetColumnIndex(1);
        ImGui::Text("%u", static_cast<unsigned>(summary.mapId));

        ImGui::TableSetColumnIndex(2);
        ImGui::Text("%zu", summary.nodeCount);

        ImGui::TableSetColumnIndex(3);
        if (!summary.error.empty()) {
            ImGui::TextUnformatted("Error");
        } else {
            std::string types;
            for (const auto& typeCount : summary.typeCounts) {
                if (!types.empty())
                    types += ", ";
                types += nodeTypeShortLabel(typeCount.type);
                types += " x";
                types += std::to_string(typeCount.count);
            }
            ImGui::TextUnformatted(types.c_str());
        }

        ImGui::TableSetColumnIndex(4);
        if (summary.mapId == m_loadedMapId)
            ImGui::TextUnformatted("Current");

        ImGui::PopID();
    }
    ImGui::EndTable();
}

void NodesUi::report(const std::string& message, bool error) {
    m_status = message;
    m_statusError = error;
    Log::add(std::string(error ? "WARN: " : "INFO: ") + "Resource Nodes: " + message);
}

void NodesUi::render(Hack& hack) {
    if (!m_open)
        return;

    refreshSession();
    ensureCatalog();

    ImGui::SetNextWindowSize(ImVec2(780.f, 780.f), ImGuiCond_FirstUseEver);
    if (ImGui::Begin("Resource Nodes", &m_open)) {
        renderCatalog();
        ImGui::Separator();

        const bool liveView = m_selectedMapId == 0 || m_selectedMapId == m_loadedMapId;
        const NodeMap& view = liveView ? m_map : m_previewMap;

        if (m_loadedMapId == 0 && m_selectedMapId == 0) {
            ImGui::TextWrapped("Waiting for current character and map data from MumbleLink.");
        } else if (view.mapId == 0) {
            ImGui::TextWrapped("Select a map with node data above, or enter the game world.");
        } else {
            const char* mapName = view.mapName.empty() ? "Unknown" : view.mapName.c_str();
            ImGui::Text("Map: %s (%u)%s", mapName, static_cast<unsigned>(view.mapId),
                        liveView ? "" : " - preview");
            if (!liveView && view.error.empty()) {
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.f, 0.78f, 0.45f, 1.f));
                ImGui::TextWrapped(
                    "Preview only: teleporting is available when this map is your current map.");
                ImGui::PopStyleColor();
            }

            if (!view.error.empty()) {
                ImGui::TextWrapped("Map file: %s", view.error.c_str());
                if (ImGui::Button("Reload data")) {
                    if (liveView)
                        reloadMap();
                    else
                        reloadPreview();
                }
            } else if (view.nodes.empty()) {
                ImGui::TextWrapped("No resource node data is available for this map.");
                if (ImGui::Button("Reload data")) {
                    if (liveView)
                        reloadMap();
                    else
                        reloadPreview();
                }
            } else {
                renderMap(hack, view, liveView);
            }
        }

        if (!m_status.empty()) {
            ImGui::Separator();
            if (m_statusError)
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.f, 0.55f, 0.44f, 1.f));
            ImGui::TextWrapped("%s", m_status.c_str());
            if (m_statusError)
                ImGui::PopStyleColor();
        }
    }
    ImGui::End();
}

void NodesUi::renderMap(Hack& hack, const NodeMap& map, bool allowTeleport) {
    Config::Position position;
    const bool positionAvailable = allowTeleport && m_live && hack.tryReadCurrentPosition(position);
    if (allowTeleport && !positionAvailable)
        ImGui::TextWrapped("Current position is unavailable. Enter the game world to teleport.");

    ImGui::SetNextItemWidth(220.f);
    ImGui::Combo("Type", &m_typeFilter, kTypeLabels, kTypeFilterCount);
    ImGui::SameLine();
    ImGui::BeginDisabled(!allowTeleport);
    ImGui::Checkbox("Sort by distance", &m_sortByDistance);
    ImGui::SameLine();
    ImGui::Checkbox("Raise landing by 1", &m_raiseLanding);
    if (allowTeleport && ImGui::IsItemHovered())
        ImGui::SetTooltip("Adds one native unit to the landing height. Enable if a teleport ends inside terrain.");
    ImGui::EndDisabled();

    ImGui::Checkbox("Hide visited", &m_hideVisited);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Visited marks are kept for this session only.");
    ImGui::SameLine();
    if (ImGui::Button("Clear visited"))
        m_visited.clear();
    ImGui::SameLine();
    if (ImGui::Button("Reload data")) {
        if (allowTeleport)
            reloadMap();
        else
            reloadPreview();
    }

    const char* selectedType = kTypeKeys[m_typeFilter];
    const std::vector<Row> rows = buildRows(map, selectedType, m_hideVisited, m_visited,
                                           positionAvailable ? &position : nullptr,
                                           m_sortByDistance);

    ImGui::Text("%zu of %zu nodes", rows.size(), map.nodes.size());
    if (rows.empty()) {
        ImGui::TextUnformatted("No nodes match the current filter.");
        return;
    }

    constexpr auto flags = ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY;
    if (!ImGui::BeginTable("ResourceNodes", 6, flags, ImVec2(0.f, 360.f)))
        return;
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableSetupColumn("Order", ImGuiTableColumnFlags_WidthFixed, 48.f);
    ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableSetupColumn("Type", ImGuiTableColumnFlags_WidthFixed, 200.f);
    ImGui::TableSetupColumn("Visited", ImGuiTableColumnFlags_WidthFixed, 64.f);
    ImGui::TableSetupColumn("Distance", ImGuiTableColumnFlags_WidthFixed, 82.f);
    ImGui::TableSetupColumn("Action", ImGuiTableColumnFlags_WidthFixed, 86.f);
    ImGui::TableHeadersRow();

    ImGuiListClipper clipper;
    clipper.Begin(static_cast<int>(rows.size()));
    while (clipper.Step()) {
        for (int index = clipper.DisplayStart; index < clipper.DisplayEnd; ++index) {
            const auto& row = rows[static_cast<std::size_t>(index)];
            const auto& node = *row.node;
            const std::string typeLabel = nodeTypeLabel(node.type);

            ImGui::PushID(node.id.c_str());
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            ImGui::Text("%u", static_cast<unsigned>(node.order));
            ImGui::TableSetColumnIndex(1);
            ImGui::TextUnformatted(node.name.c_str());
            ImGui::TableSetColumnIndex(2);
            ImGui::TextUnformatted(typeLabel.c_str());
            ImGui::TableSetColumnIndex(3);
            bool visited = m_visited.count(node.id) != 0;
            if (ImGui::Checkbox("##visited", &visited)) {
                if (visited)
                    m_visited.insert(node.id);
                else
                    m_visited.erase(node.id);
            }
            ImGui::TableSetColumnIndex(4);
            if (row.distance)
                ImGui::Text("%.1f u", *row.distance);
            else
                ImGui::TextUnformatted("-");
            ImGui::TableSetColumnIndex(5);
            ImGui::BeginDisabled(!allowTeleport || !positionAvailable || !m_live);
            if (ImGui::SmallButton("Teleport"))
                teleportTo(hack, node, map, allowTeleport);
            ImGui::EndDisabled();
            ImGui::PopID();
        }
    }
    ImGui::EndTable();
}

void NodesUi::teleportTo(Hack& hack, const Node& node, const NodeMap& map, bool allowTeleport) {
    if (!allowTeleport) {
        report("Teleport is only available in the current map.", true);
        return;
    }

    const auto live = m_mapContext.read();
    if (!live || live->mapId != map.mapId) {
        report("The map or character changed. Try again in the game world.", true);
        return;
    }

    Config::Position target = node.position;
    if (m_raiseLanding)
        target.y += 1.0f;
    if (hack.tryTeleportTo(target))
        report("Teleported to " + node.name + ".", false);
    else
        report("Could not move the character. Check that the game world is available.", true);
    m_nextRead = {};
}

} // namespace kx::nodes