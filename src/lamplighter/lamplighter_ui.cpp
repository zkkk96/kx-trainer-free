#include "lamplighter/lamplighter_ui.h"

#include "hack.h"
#include "imgui/imgui.h"
#include "internal/hooks.h"
#include "log.h"
#include "path_util.h"

#include <cstdio>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace kx::lamplighter {
namespace {

/// Returns the Lamplighter directory next to the DLL or an empty path if it cannot be resolved.
std::filesystem::path dataDirectory() {
    const auto directory = moduleDirectory(Hooks_Module());
    return directory.empty() ? std::filesystem::path{} : std::filesystem::path(directory) / "lamplighter";
}

// Localize only the bundled templates. Keep custom names and notes verbatim.
std::string lanternLabel(const std::string& name) {
    constexpr std::string_view prefix = "Starlight Lantern ";
    if (name.size() == prefix.size() + 2 && name.compare(0, prefix.size(), prefix) == 0 &&
        name.find_first_not_of("0123456789", prefix.size()) == std::string::npos)
        return "星光灯笼 " + name.substr(prefix.size());
    return name;
}

std::string lanternNotes(const std::string& notes) {
    constexpr std::string_view prefix = "Lady Elyssa, trail ";
    constexpr std::string_view suffix = ". Event requirement unverified.";
    constexpr std::string_view warning = " Position differs from the published KX reference route. Verify in game.";
    if (notes.compare(0, prefix.size(), prefix) != 0)
        return notes;
    const auto end = notes.find_first_not_of("0123456789", prefix.size());
    if (end == std::string::npos || end == prefix.size() || notes.compare(end, suffix.size(), suffix) != 0)
        return notes;
    const auto extra = std::string_view(notes).substr(end + suffix.size());
    if (!extra.empty() && extra != warning)
        return notes;
    std::string text = "Lady Elyssa 路线 " + notes.substr(prefix.size(), end - prefix.size()) + "。是否需要完成事件尚未确认。";
    if (!extra.empty())
        text += "此点与 KX 参考路线有偏差，请在游戏内核实。";
    return text;
}

} // namespace

LamplighterUi::LamplighterUi() : m_model(dataDirectory()) {}

void LamplighterUi::suspend() {
    m_keyboardEditing = false;
    m_nextRead = {};
}

void LamplighterUi::refreshSession() {
    const auto now = std::chrono::steady_clock::now();
    if (now < m_nextRead)
        return;
    m_nextRead = now + std::chrono::milliseconds(100);
    m_live = m_mapContext.read(now);
    const auto lastMap = m_model.mapId();
    if (!m_model.syncSession(m_live))
        return;

    setEditor(nullptr);
    m_status.clear();
    if (lastMap != m_model.mapId()) {
        m_filePath.fill(0);
        if (mapName(m_model.mapId())) {
            const auto path = m_model.defaultExportPath();
            std::snprintf(m_filePath.data(), m_filePath.size(), "%s", path.filename().u8string().c_str());
        }
    }
    if (!m_model.mapError().empty())
        Log::add("警告： 点灯助手：" + m_model.mapError());
    if (!m_model.progressError().empty())
        Log::add("警告： 点灯助手：" + m_model.progressError());
}

void LamplighterUi::render(Hack& hack) {
    m_keyboardEditing = false;
    if (!m_open)
        return;

    refreshSession();
    ImGui::SetNextWindowSize(ImVec2(680.f, 660.f), ImGuiCond_FirstUseEver);
    if (ImGui::Begin("点灯助手", &m_open)) {
        const auto mapId = m_model.mapId();
        if (!mapId) {
            ImGui::TextWrapped("正在等待 MumbleLink 提供角色和地图信息。");
        } else if (const char* name = mapName(mapId)) {
            ImGui::Text("地图：%s（%u）", name, mapId);
            renderMap(hack);
        } else {
            ImGui::Text("当前地图（%u）暂不支持点灯。", mapId);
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

void LamplighterUi::renderMap(Hack& hack) {
    if (!m_model.mapError().empty())
        ImGui::TextWrapped("地图文件：%s", m_model.mapError().c_str());
    if (!m_model.progressError().empty())
        ImGui::TextWrapped("进度文件：%s", m_model.progressError().c_str());
    if (!m_model.mapError().empty() || !m_model.progressError().empty()) {
        if (ImGui::Button("重新加载文件")) {
            m_model.reload();
            setEditor(m_model.selected());
            if (!m_model.mapError().empty())
                report({ m_model.mapError() }, "");
            else
                report({ m_model.progressError() }, "已重新加载点灯数据。");
        }
    }
    if (!m_model.mapError().empty())
        return;

    const auto total = m_model.totalCount();
    if (m_model.progressError().empty()) {
        const auto completed = m_model.completedCount();
        char label[64]{};
        std::snprintf(label, sizeof(label), "已点亮 %zu / %zu", completed, total);
        ImGui::ProgressBar(total > 0 ? static_cast<float>(completed) / static_cast<float>(total) : 0.f,
                           ImVec2(-1.f, 0.f), label);
    }

    Config::Position position;
    const bool positionAvailable = m_model.canCapture(m_live) && hack.tryReadCurrentPosition(position);
    if (!positionAvailable)
        ImGui::TextWrapped("暂时无法获取当前位置，请进入游戏地图后再记录位置或传送。");

    ImGui::Checkbox("隐藏已点亮", &m_hideCompleted);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(150.f);
    int sortIndex = m_sort == Sort::Route ? 0 : 1;
    if (ImGui::Combo("排序", &sortIndex, "路线顺序\0距离由近到远\0"))
        m_sort = sortIndex == 0 ? Sort::Route : Sort::Distance;

    const ListOptions options{ m_sort, m_hideCompleted, positionAvailable ? std::optional{ position } : std::nullopt };
    ImGui::BeginDisabled(total == 0);
    if (ImGui::Button("上一个"))
        m_model.moveSelection(Step::Previous, options);
    ImGui::SameLine();
    if (ImGui::Button("下一个"))
        m_model.moveSelection(Step::Next, options);
    ImGui::SameLine();
    if (ImGui::Button("下一个未点亮"))
        m_model.moveSelection(Step::NextIncomplete, options);
    ImGui::EndDisabled();

    if (total > 0) {
        renderTable(options, hack);
        renderProgressActions(options);
    } else {
        ImGui::TextWrapped("本地图还没有灯笼。可记录当前位置或导入 JSON 路线。");
    }

    ImGui::Separator();
    renderEditor(hack, positionAvailable);
    renderFiles();
}

void LamplighterUi::renderTable(const ListOptions& options, Hack& hack) {
    const auto rows = m_model.rows(options);
    if (rows.empty()) {
        ImGui::TextUnformatted("没有符合条件的灯笼。");
        return;
    }

    constexpr auto flags = ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY;
    if (!ImGui::BeginTable("Lanterns", 6, flags, ImVec2(0.f, 200.f)))
        return;
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableSetupColumn("序号", ImGuiTableColumnFlags_WidthFixed, 48.f);
    ImGui::TableSetupColumn("灯笼", ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableSetupColumn("距离", ImGuiTableColumnFlags_WidthFixed, 82.f);
    ImGui::TableSetupColumn("状态", ImGuiTableColumnFlags_WidthFixed, 78.f);
    ImGui::TableSetupColumn("事件", ImGuiTableColumnFlags_WidthFixed, 68.f);
    ImGui::TableSetupColumn("操作", ImGuiTableColumnFlags_WidthFixed, 86.f);
    ImGui::TableHeadersRow();

    ImGuiListClipper clipper;
    clipper.Begin(static_cast<int>(rows.size()));
    while (clipper.Step()) {
        for (int index = clipper.DisplayStart; index < clipper.DisplayEnd; ++index) {
            const auto& row = rows[static_cast<std::size_t>(index)];
            const auto& lantern = *row.lantern;
            ImGui::PushID(static_cast<const void*>(&lantern));
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            const auto orderLabel = std::to_string(lantern.order);
            if (ImGui::Selectable(orderLabel.c_str(), m_model.selected() == &lantern))
                m_model.select(lantern.id);
            ImGui::TableSetColumnIndex(1);
            ImGui::TextUnformatted(lanternLabel(lantern.name).c_str());
            ImGui::TableSetColumnIndex(2);
            if (row.distance)
                ImGui::Text("%.1f u", *row.distance);
            else
                ImGui::TextUnformatted("-");
            ImGui::TableSetColumnIndex(3);
            ImGui::TextUnformatted(!m_model.progressError().empty() ? "-" : row.completed ? "已点亮" : "未点亮");
            ImGui::TableSetColumnIndex(4);
            ImGui::TextUnformatted(lantern.eventRequired ? "需要" : "-");
            ImGui::TableSetColumnIndex(5);
            ImGui::BeginDisabled(!options.position || !m_model.canCapture(m_live));
            if (ImGui::SmallButton("传送")) {
                m_model.select(lantern.id);
                const auto live = m_mapContext.read();
                report(m_model.teleportSelected(live, [&hack](const Config::Position& target) {
                    return hack.tryTeleportTo(target);
                }), "已传送到选中的灯笼。");
                m_nextRead = {};
            }
            ImGui::EndDisabled();
            ImGui::PopID();
        }
    }
    ImGui::EndTable();
}

void LamplighterUi::renderProgressActions(const ListOptions& options) {
    const auto* lantern = m_model.selected();
    ImGui::BeginDisabled(!m_model.progressError().empty());
    ImGui::BeginDisabled(!lantern);
    const bool completed = lantern && m_model.isCompleted(lantern->id);
    if (ImGui::Button(completed ? "标为未点亮" : "标为已点亮")) {
        report(m_model.setSelectedCompleted(!completed, false, options),
               completed ? "已标为未点亮。" : "已标为点亮。");
    }
    ImGui::SameLine();
    if (ImGui::Button("标为已点亮并选中下一个")) {
        report(m_model.setSelectedCompleted(true, true, options), "已标为点亮。");
    }
    ImGui::EndDisabled();

    ImGui::SameLine();
    if (ImGui::Button("重置本图进度"))
        report(m_model.resetProgress(), "已重置本图进度。");
    ImGui::EndDisabled();
}

void LamplighterUi::setEditor(const Lantern* lantern) {
    m_editId.clear();
    m_name.fill(0);
    m_description.fill(0);
    m_eventRequired = false;
    if (!lantern)
        return;
    m_editId = lantern->id;
    std::snprintf(m_name.data(), m_name.size(), "%s", lanternLabel(lantern->name).c_str());
    std::snprintf(m_description.data(), m_description.size(), "%s", lanternNotes(lantern->description).c_str());
    m_eventRequired = lantern->eventRequired;
}

void LamplighterUi::renderEditor(Hack& hack, bool positionAvailable) {
    const auto* lantern = m_model.selected();
    if (lantern && m_editId != lantern->id)
        setEditor(lantern);
    else if (!lantern && !m_editId.empty())
        setEditor(nullptr);

    if (lantern) {
        ImGui::Text("已选中：%s", lanternLabel(lantern->name).c_str());
        ImGui::SameLine();
        if (ImGui::SmallButton("新增灯笼")) {
            m_model.clearSelection();
            setEditor(nullptr);
            lantern = nullptr;
        }
    } else {
        ImGui::TextUnformatted("新增灯笼");
    }

    ImGui::InputText("名称", m_name.data(), m_name.size());
    m_keyboardEditing |= ImGui::IsItemActive();
    ImGui::InputTextMultiline("备注", m_description.data(), m_description.size(), ImVec2(0.f, 48.f));
    m_keyboardEditing |= ImGui::IsItemActive();
    ImGui::Checkbox("需要先完成事件", &m_eventRequired);

    if (lantern) {
        if (ImGui::Button("保存修改")) {
            // Preserve the original JSON text when only the other fields changed.
            const std::string name = m_name.data();
            const std::string notes = m_description.data();
            report(m_model.editSelected(name == lanternLabel(lantern->name) ? lantern->name : name,
                                        notes == lanternNotes(lantern->description) ? lantern->description : notes,
                                        m_eventRequired), "已更新灯笼信息。");
        }
        ImGui::SameLine();
        ImGui::BeginDisabled(!positionAvailable);
        if (ImGui::Button("用当前位置更新坐标")) {
            if (const auto position = capturePosition(hack))
                report(m_model.updateSelectedPosition(*position), "已更新灯笼坐标。");
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::Button("删除灯笼"))
            report(m_model.deleteSelected(), "已删除灯笼。");
    } else {
        ImGui::BeginDisabled(!positionAvailable);
        if (ImGui::Button("在当前位置添加灯笼")) {
            if (const auto position = capturePosition(hack))
                report(m_model.add(*position, m_name.data(), m_description.data(), m_eventRequired), "已添加灯笼。");
        }
        ImGui::EndDisabled();
    }
}

void LamplighterUi::renderFiles() {
    if (!ImGui::CollapsingHeader("导入与导出"))
        return;

    ImGui::InputText("JSON 文件", m_filePath.data(), m_filePath.size());
    m_keyboardEditing |= ImGui::IsItemActive();
    ImGui::TextDisabled("相对路径以 DLL 旁的 lamplighter 文件夹为起点。");
    ImGui::BeginDisabled(!m_filePath.front());
    const bool import = ImGui::Button("导入并覆盖本图路线");
    ImGui::SameLine();
    const bool exportData = ImGui::Button("导出本图路线");
    ImGui::EndDisabled();
    ImGui::SameLine();
    const bool reload = ImGui::Button("重新加载文件##ImportExport");

    if (reload) {
        m_model.reload();
        setEditor(m_model.selected());
        report({ m_model.mapError().empty() ? m_model.progressError() : m_model.mapError() },
               "已重新加载点灯数据。");
    } else if (import || exportData) {
        try {
            auto path = std::filesystem::u8path(m_filePath.data());
            if (path.is_relative())
                path = m_model.defaultExportPath().parent_path() / path;
            if (import) {
                const auto result = m_model.importMap(path);
                if (result)
                    setEditor(m_model.selected());
                report(result, "已导入本图路线。");
            } else {
                report(m_model.exportMap(path), "已导出本图路线。");
            }
        } catch (const std::exception&) {
            report({ "无法解析 JSON 文件路径。" }, "");
        }
    }
}

std::optional<Config::Position> LamplighterUi::capturePosition(Hack& hack) {
    Config::Position position;
    if (!m_model.canCapture(m_mapContext.read()) || !hack.tryReadCurrentPosition(position)) {
        report({ "无法获取地图、角色或当前位置，请进入游戏地图后重试。" }, "");
        m_nextRead = {};
        return std::nullopt;
    }
    return position;
}

void LamplighterUi::report(FileResult result, const char* success) {
    m_statusError = !result;
    m_status = result ? success : std::move(result.error);
    Log::add(std::string(m_statusError ? "警告： " : "提示： ") + "点灯助手：" + m_status);
}

} // namespace kx::lamplighter
