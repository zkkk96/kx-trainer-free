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

void NodesUi::report(const std::string& message, bool error) {
    m_status = message;
    m_statusError = error;
    Log::add(std::string(error ? "WARN: " : "INFO: ") + "Resource Nodes: " + message);
}

void NodesUi::render(Hack& hack) {
    if (!m_open)
        return;

    refreshSession();

    ImGui::SetNextWindowSize(ImVec2(700.f, 640.f), ImGuiCond_FirstUseEver);
    if (ImGui::Begin("Resource Nodes", &m_open)) {
        if (m_loadedMapId == 0) {
            ImGui::TextWrapped("Waiting for current character and map data from MumbleLink.");
        } else {
            const char* mapName = m_map.mapName.empty() ? "Unknown" : m_map.mapName.c_str();
            ImGui::Text("Map: %s (%u)", mapName, static_cast<unsigned>(m_map.mapId));
            if (!m_map.error.empty()) {
                ImGui::TextWrapped("Map file: %s", m_map.error.c_str());
                if (ImGui::Button("Reload data"))
                    reloadMap();
            } else if (m_map.nodes.empty()) {
                ImGui::TextWrapped("No resource node data is available for this map.");
                if (ImGui::Button("Reload data"))
                    reloadMap();
            } else {
                renderMap(hack);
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

void NodesUi::renderMap(Hack& hack) {
    Config::Position position;
    const bool positionAvailable = m_live && hack.tryReadCurrentPosition(position);
    if (!positionAvailable)
        ImGui::TextWrapped("Current position is unavailable. Enter the game world to teleport.");

    ImGui::SetNextItemWidth(220.f);
    ImGui::Combo("Type", &m_typeFilter, kTypeLabels, kTypeFilterCount);
    ImGui::SameLine();
    ImGui::Checkbox("Sort by distance", &m_sortByDistance);
    ImGui::SameLine();
    ImGui::Checkbox("Raise landing by 1", &m_raiseLanding);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Adds one native unit to the landing height. Enable if a teleport ends inside terrain.");

    ImGui::Checkbox("Hide visited", &m_hideVisited);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Visited marks are kept for this session only.");
    ImGui::SameLine();
    if (ImGui::Button("Clear visited"))
        m_visited.clear();
    ImGui::SameLine();
    if (ImGui::Button("Reload data"))
        reloadMap();

    const char* selectedType = kTypeKeys[m_typeFilter];
    std::vector<Row> rows;
    rows.reserve(m_map.nodes.size());
    for (const auto& node : m_map.nodes) {
        if (selectedType[0] != '\0' && node.type != selectedType)
            continue;
        if (m_hideVisited && m_visited.count(node.id) != 0)
            continue;
        Row row{ &node, std::nullopt };
        if (positionAvailable)
            row.distance = distanceBetween(position, node.position);
        rows.push_back(row);
    }

    if (m_sortByDistance && positionAvailable) {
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

    ImGui::Text("%zu of %zu nodes", rows.size(), m_map.nodes.size());
    if (rows.empty()) {
        ImGui::TextUnformatted("No nodes match the current filter.");
        return;
    }

    constexpr auto flags = ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY;
    if (!ImGui::BeginTable("ResourceNodes", 6, flags, ImVec2(0.f, 400.f)))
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
            ImGui::BeginDisabled(!positionAvailable || !m_live);
            if (ImGui::SmallButton("Teleport")) {
                const auto live = m_mapContext.read();
                if (!live || live->mapId != m_map.mapId) {
                    report("The map or character changed. Try again in the game world.", true);
                } else {
                    Config::Position target = node.position;
                    if (m_raiseLanding)
                        target.y += 1.0f;
                    if (hack.tryTeleportTo(target)) {
                        report("Teleported to " + node.name + ".", false);
                    } else {
                        report("Could not move the character. Check that the game world is available.", true);
                    }
                    m_nextRead = {};
                }
            }
            ImGui::EndDisabled();
            ImGui::PopID();
        }
    }
    ImGui::EndTable();
}

} // namespace kx::nodes