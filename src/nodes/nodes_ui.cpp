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
#include <iterator>
#include <string>
#include <vector>

namespace kx::nodes {
namespace {

constexpr auto kPollInterval = std::chrono::milliseconds(100);

// The first entry is the unfiltered view.
const char* typeFilterLabel(int index) {
    return index == 0 ? "全部" : kNodeTypes[index - 1].label;
}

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
        Log::add("警告： 资源点：" + m_map.error);
}

void NodesUi::ensureCatalog() {
    if (m_catalogLoaded)
        return;

    m_catalog = m_store.listMaps();
    m_catalogLoaded = true;
    for (const auto& summary : m_catalog) {
        if (!summary.error.empty())
            Log::add("警告： 资源点：" + summary.error);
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
        Log::add("警告： 资源点：" + m_previewMap.error);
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
    if (!ImGui::CollapsingHeader("地图列表", ImGuiTreeNodeFlags_DefaultOpen))
        return;

    if (ImGui::Button("刷新列表")) {
        reloadCatalog();
        reloadMap();
        reloadPreview();
    }
    ImGui::SameLine();
    if (ImGui::Button("回到当前地图"))
        selectMap(m_loadedMapId);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("显示角色所在的地图。只能在当前地图内传送。");

    if (m_catalog.empty()) {
        ImGui::TextWrapped("在 nodes/maps 中没有找到地图文件。请添加对应的地图 ID.json 文件后刷新列表。");
        return;
    }

    constexpr auto flags = ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY;
    if (!ImGui::BeginTable("NodeMapCatalog", 5, flags, ImVec2(0.f, 190.f)))
        return;
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableSetupColumn("地图", ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableSetupColumn("ID", ImGuiTableColumnFlags_WidthFixed, 58.f);
    ImGui::TableSetupColumn("点位数", ImGuiTableColumnFlags_WidthFixed, 58.f);
    ImGui::TableSetupColumn("类型与数量", ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableSetupColumn("当前", ImGuiTableColumnFlags_WidthFixed, 64.f);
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
            ImGui::TextUnformatted("读取失败");
        } else {
            std::string types;
            for (const auto& typeCount : summary.typeCounts) {
                if (!types.empty())
                    types += "、";
                types += nodeTypeShortLabel(typeCount.type);
                types += " × ";
                types += std::to_string(typeCount.count);
            }
            ImGui::TextUnformatted(types.c_str());
        }

        ImGui::TableSetColumnIndex(4);
        if (summary.mapId == m_loadedMapId)
            ImGui::TextUnformatted("当前");

        ImGui::PopID();
    }
    ImGui::EndTable();
}

void NodesUi::report(const std::string& message, bool error) {
    m_status = message;
    m_statusError = error;
    Log::add(std::string(error ? "警告： " : "提示： ") + "资源点：" + message);
}

void NodesUi::render(Hack& hack) {
    if (!m_open)
        return;

    refreshSession();
    ensureCatalog();

    ImGui::SetNextWindowSize(ImVec2(780.f, 780.f), ImGuiCond_FirstUseEver);
    if (ImGui::Begin("资源点 / 宝箱 / 魔镜", &m_open)) {
        renderCatalog();
        ImGui::Separator();

        const bool liveView = m_selectedMapId == 0 || m_selectedMapId == m_loadedMapId;
        const NodeMap& view = liveView ? m_map : m_previewMap;

        if (m_loadedMapId == 0 && m_selectedMapId == 0) {
            ImGui::TextWrapped("正在等待 MumbleLink 提供角色和地图信息。");
        } else if (view.mapId == 0) {
            ImGui::TextWrapped("请从上方选择地图，或进入游戏地图。");
        } else {
            const char* mapName = view.mapName.empty() ? "未知地图" : view.mapName.c_str();
            ImGui::Text("地图：%s（%u）%s", mapName, static_cast<unsigned>(view.mapId),
                        liveView ? "" : " · 预览");
            if (!liveView && view.error.empty()) {
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.f, 0.78f, 0.45f, 1.f));
                ImGui::TextWrapped(
                    "当前仅供预览。进入这张地图后才可传送。");
                ImGui::PopStyleColor();
            }

            if (!view.error.empty()) {
                ImGui::TextWrapped("地图文件：%s", view.error.c_str());
                if (ImGui::Button("重新加载数据")) {
                    if (liveView)
                        reloadMap();
                    else
                        reloadPreview();
                }
            } else if (view.nodes.empty()) {
                ImGui::TextWrapped("本地图暂无资源点数据。");
                if (ImGui::Button("重新加载数据")) {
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
    if (std::any_of(map.nodes.begin(), map.nodes.end(), [](const Node& node) {
            return node.type == "greater_arcane_chest";
        })) {
        ImGui::TextWrapped("宝箱位置可能变化。带 * 的点位仅见于一份路线包。");
    }
    if (std::any_of(map.nodes.begin(), map.nodes.end(), [](const Node& node) {
            return node.type == "magic_mirror" || node.type == "hidden_chest_large" ||
                   node.type == "hidden_chest_medium" || node.type == "hidden_chest";
        })) {
        ImGui::TextWrapped("魔镜与隐秘宝箱需在游戏内完成魔镜小游戏后才会出现；点位为候选位置，宝箱可能未刷出。");
    }
    if (std::any_of(map.nodes.begin(), map.nodes.end(), [](const Node& node) {
            return node.type == "hidden_chest";
        })) {
        ImGui::TextWrapped("本地图的隐秘宝箱未按大小分类，因为现有标记包没有记录尺寸。");
    }
    if (std::any_of(map.nodes.begin(), map.nodes.end(), [](const Node& node) {
            return node.type == "essence_chest_resilience" || node.type == "essence_chest_valor" ||
                   node.type == "essence_chest_vigilance" || node.type == "eternal_ice";
        })) {
        ImGui::TextWrapped("坚韧/勇气/警惕宝箱需要对应精华才能开启；永恒之冰节点为可采集点。");
    }
    if (std::any_of(map.nodes.begin(), map.nodes.end(), [](const Node& node) {
            return node.type == "pact_supply_agent";
        })) {
        ImGui::TextWrapped("契约团探员为补给商人，按星期轮换；只有对应星期会出现。");
    }
    if (std::any_of(map.nodes.begin(), map.nodes.end(), [](const Node& node) {
            return node.type == "norn_chest";
        })) {
        ImGui::TextWrapped("诺恩宝箱 E2 为候选刷新点，不一定每次都有宝箱；其余为固定位置。");
    }
    Config::Position position;
    const bool positionAvailable = allowTeleport && m_live && hack.tryReadCurrentPosition(position);
    if (allowTeleport && !positionAvailable)
        ImGui::TextWrapped("暂时无法获取当前位置，请进入游戏地图后再传送。");

    ImGui::SetNextItemWidth(220.f);
    ImGui::Combo("类型", &m_typeFilter,
                 [](void*, int index) { return typeFilterLabel(index); },
                 nullptr, static_cast<int>(std::size(kNodeTypes)) + 1);
    ImGui::SameLine();
    ImGui::BeginDisabled(!allowTeleport);
    ImGui::Checkbox("按距离排序", &m_sortByDistance);
    ImGui::SameLine();
    ImGui::Checkbox("落点抬高 1 单位", &m_raiseLanding);
    if (allowTeleport && ImGui::IsItemHovered())
        ImGui::SetTooltip("如果落点在地形内部，勾选后可将落点抬高 1 个单位。");
    ImGui::EndDisabled();

    ImGui::Checkbox("隐藏已访问", &m_hideVisited);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("访问标记仅在本次运行期间保留。");
    ImGui::SameLine();
    if (ImGui::Button("清空所有访问标记"))
        m_visited.clear();
    ImGui::SameLine();
    if (ImGui::Button("重新加载数据")) {
        if (allowTeleport)
            reloadMap();
        else
            reloadPreview();
    }

    const char* selectedType = m_typeFilter == 0 ? "" : kNodeTypes[m_typeFilter - 1].key;
    const std::vector<Row> rows = buildRows(map, selectedType, m_hideVisited, m_visited,
                                           positionAvailable ? &position : nullptr,
                                           m_sortByDistance);

    ImGui::Text("显示 %zu 个点位，共 %zu 个", rows.size(), map.nodes.size());
    if (rows.empty()) {
        ImGui::TextUnformatted("没有符合条件的点位。");
        return;
    }

    constexpr auto flags = ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY;
    if (!ImGui::BeginTable("ResourceNodes", 6, flags, ImVec2(0.f, 360.f)))
        return;
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableSetupColumn("序号", ImGuiTableColumnFlags_WidthFixed, 48.f);
    ImGui::TableSetupColumn("名称", ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableSetupColumn("类型", ImGuiTableColumnFlags_WidthFixed, 140.f);
    ImGui::TableSetupColumn("已访问", ImGuiTableColumnFlags_WidthFixed, 64.f);
    ImGui::TableSetupColumn("距离", ImGuiTableColumnFlags_WidthFixed, 82.f);
    ImGui::TableSetupColumn("操作", ImGuiTableColumnFlags_WidthFixed, 86.f);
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
            if (ImGui::SmallButton("传送"))
                teleportTo(hack, node, map, allowTeleport);
            ImGui::EndDisabled();
            ImGui::PopID();
        }
    }
    ImGui::EndTable();
}

void NodesUi::teleportTo(Hack& hack, const Node& node, const NodeMap& map, bool allowTeleport) {
    if (!allowTeleport) {
        report("只能在当前地图内传送。", true);
        return;
    }

    const auto live = m_mapContext.read();
    if (!live || live->mapId != map.mapId) {
        report("地图或角色已切换，请进入游戏地图后重试。", true);
        return;
    }

    Config::Position target = node.position;
    if (m_raiseLanding)
        target.y += 1.0f;
    if (hack.tryTeleportTo(target))
        report("已传送到：" + node.name + "。", false);
    else
        report("传送失败，请确认已进入游戏地图。", true);
    m_nextRead = {};
}

} // namespace kx::nodes
