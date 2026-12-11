#include "lamplighter/lamplighter_ui.h"

#include "hack.h"
#include "imgui/imgui.h"
#include "internal/hooks.h"
#include "log.h"
#include "path_util.h"

#include <cstdio>
#include <stdexcept>
#include <utility>

namespace kx::lamplighter {
namespace {

/// Returns the Lamplighter directory next to the DLL or an empty path if it cannot be resolved.
std::filesystem::path dataDirectory() {
    const auto directory = moduleDirectory(Hooks_Module());
    return directory.empty() ? std::filesystem::path{} : std::filesystem::path(directory) / "lamplighter";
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
        Log::add("WARN: Lamplighter: " + m_model.mapError());
    if (!m_model.progressError().empty())
        Log::add("WARN: Lamplighter: " + m_model.progressError());
}

void LamplighterUi::render(Hack& hack) {
    m_keyboardEditing = false;
    if (!m_open)
        return;

    refreshSession();
    ImGui::SetNextWindowSize(ImVec2(680.f, 660.f), ImGuiCond_FirstUseEver);
    if (ImGui::Begin("Lamplighter", &m_open)) {
        const auto mapId = m_model.mapId();
        if (!mapId) {
            ImGui::TextWrapped("Waiting for current character and map data from MumbleLink.");
        } else if (const char* name = mapName(mapId)) {
            ImGui::Text("Map: %s (%u)", name, mapId);
            renderMap(hack);
        } else {
            ImGui::Text("Map ID %u is not supported by Lamplighter.", mapId);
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
        ImGui::TextWrapped("Map file: %s", m_model.mapError().c_str());
    if (!m_model.progressError().empty())
        ImGui::TextWrapped("Progress file: %s", m_model.progressError().c_str());
    if (!m_model.mapError().empty() || !m_model.progressError().empty()) {
        if (ImGui::Button("Reload files")) {
            m_model.reload();
            setEditor(m_model.selected());
            if (!m_model.mapError().empty())
                report({ m_model.mapError() }, "");
            else
                report({ m_model.progressError() }, "Lamplighter files reloaded.");
        }
    }
    if (!m_model.mapError().empty())
        return;

    const auto total = m_model.totalCount();
    if (m_model.progressError().empty()) {
        const auto completed = m_model.completedCount();
        char label[64]{};
        std::snprintf(label, sizeof(label), "%zu / %zu lit", completed, total);
        ImGui::ProgressBar(total > 0 ? static_cast<float>(completed) / static_cast<float>(total) : 0.f,
                           ImVec2(-1.f, 0.f), label);
    }

    Config::Position position;
    const bool positionAvailable = m_model.canCapture(m_live) && hack.tryReadCurrentPosition(position);
    if (!positionAvailable)
        ImGui::TextWrapped("Current position is unavailable. Enter the game world to capture points or teleport.");

    ImGui::Checkbox("Hide completed", &m_hideCompleted);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(150.f);
    int sortIndex = m_sort == Sort::Route ? 0 : 1;
    if (ImGui::Combo("Sort", &sortIndex, "Route order\0Distance\0"))
        m_sort = sortIndex == 0 ? Sort::Route : Sort::Distance;

    const ListOptions options{ m_sort, m_hideCompleted, positionAvailable ? std::optional{ position } : std::nullopt };
    ImGui::BeginDisabled(total == 0);
    if (ImGui::Button("Previous"))
        m_model.moveSelection(Step::Previous, options);
    ImGui::SameLine();
    if (ImGui::Button("Next"))
        m_model.moveSelection(Step::Next, options);
    ImGui::SameLine();
    if (ImGui::Button("Next unfinished"))
        m_model.moveSelection(Step::NextIncomplete, options);
    ImGui::EndDisabled();

    if (total > 0) {
        renderTable(options, hack);
        renderProgressActions(options);
    } else {
        ImGui::TextWrapped("No lanterns saved for this map. Capture a point or import a JSON route.");
    }

    ImGui::Separator();
    renderEditor(hack, positionAvailable);
    renderFiles();
}

void LamplighterUi::renderTable(const ListOptions& options, Hack& hack) {
    const auto rows = m_model.rows(options);
    if (rows.empty()) {
        ImGui::TextUnformatted("No lanterns match the current filter.");
        return;
    }

    constexpr auto flags = ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY;
    if (!ImGui::BeginTable("Lanterns", 6, flags, ImVec2(0.f, 200.f)))
        return;
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableSetupColumn("Order", ImGuiTableColumnFlags_WidthFixed, 48.f);
    ImGui::TableSetupColumn("Lantern", ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableSetupColumn("Distance", ImGuiTableColumnFlags_WidthFixed, 82.f);
    ImGui::TableSetupColumn("Status", ImGuiTableColumnFlags_WidthFixed, 78.f);
    ImGui::TableSetupColumn("Event", ImGuiTableColumnFlags_WidthFixed, 68.f);
    ImGui::TableSetupColumn("Action", ImGuiTableColumnFlags_WidthFixed, 86.f);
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
            ImGui::TextUnformatted(lantern.name.c_str());
            ImGui::TableSetColumnIndex(2);
            if (row.distance)
                ImGui::Text("%.1f u", *row.distance);
            else
                ImGui::TextUnformatted("-");
            ImGui::TableSetColumnIndex(3);
            ImGui::TextUnformatted(!m_model.progressError().empty() ? "-" : row.completed ? "Lit" : "Unlit");
            ImGui::TableSetColumnIndex(4);
            ImGui::TextUnformatted(lantern.eventRequired ? "Required" : "-");
            ImGui::TableSetColumnIndex(5);
            ImGui::BeginDisabled(!options.position || !m_model.canCapture(m_live));
            if (ImGui::SmallButton("Teleport")) {
                m_model.select(lantern.id);
                const auto live = m_mapContext.read();
                report(m_model.teleportSelected(live, [&hack](const Config::Position& target) {
                    return hack.tryTeleportTo(target);
                }), "Teleported to the selected lantern.");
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
    if (ImGui::Button(completed ? "Mark unlit" : "Mark lit")) {
        report(m_model.setSelectedCompleted(!completed, false, options),
               completed ? "Lantern marked unlit." : "Lantern marked lit.");
    }
    ImGui::SameLine();
    if (ImGui::Button("Mark lit and select next")) {
        report(m_model.setSelectedCompleted(true, true, options), "Lantern marked lit.");
    }
    ImGui::EndDisabled();

    ImGui::SameLine();
    if (ImGui::Button("Reset map progress"))
        report(m_model.resetProgress(), "Progress reset for this map.");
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
    std::snprintf(m_name.data(), m_name.size(), "%s", lantern->name.c_str());
    std::snprintf(m_description.data(), m_description.size(), "%s", lantern->description.c_str());
    m_eventRequired = lantern->eventRequired;
}

void LamplighterUi::renderEditor(Hack& hack, bool positionAvailable) {
    const auto* lantern = m_model.selected();
    if (lantern && m_editId != lantern->id)
        setEditor(lantern);
    else if (!lantern && !m_editId.empty())
        setEditor(nullptr);

    if (lantern) {
        ImGui::Text("Selected: %s", lantern->name.c_str());
        ImGui::SameLine();
        if (ImGui::SmallButton("New lantern")) {
            m_model.clearSelection();
            setEditor(nullptr);
            lantern = nullptr;
        }
    } else {
        ImGui::TextUnformatted("New lantern");
    }

    ImGui::InputText("Name", m_name.data(), m_name.size());
    m_keyboardEditing |= ImGui::IsItemActive();
    ImGui::InputTextMultiline("Notes", m_description.data(), m_description.size(), ImVec2(0.f, 48.f));
    m_keyboardEditing |= ImGui::IsItemActive();
    ImGui::Checkbox("Requires an event", &m_eventRequired);

    if (lantern) {
        if (ImGui::Button("Save details"))
            report(m_model.editSelected(m_name.data(), m_description.data(), m_eventRequired), "Lantern updated.");
        ImGui::SameLine();
        ImGui::BeginDisabled(!positionAvailable);
        if (ImGui::Button("Update from current position")) {
            if (const auto position = capturePosition(hack))
                report(m_model.updateSelectedPosition(*position), "Lantern coordinates updated.");
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::Button("Delete lantern"))
            report(m_model.deleteSelected(), "Lantern deleted.");
    } else {
        ImGui::BeginDisabled(!positionAvailable);
        if (ImGui::Button("Add at current position")) {
            if (const auto position = capturePosition(hack))
                report(m_model.add(*position, m_name.data(), m_description.data(), m_eventRequired), "Lantern added.");
        }
        ImGui::EndDisabled();
    }
}

void LamplighterUi::renderFiles() {
    if (!ImGui::CollapsingHeader("Import / export"))
        return;

    ImGui::InputText("JSON file", m_filePath.data(), m_filePath.size());
    m_keyboardEditing |= ImGui::IsItemActive();
    ImGui::TextDisabled("Relative paths start in the Lamplighter folder next to the DLL.");
    ImGui::BeginDisabled(!m_filePath.front());
    const bool import = ImGui::Button("Import and replace map");
    ImGui::SameLine();
    const bool exportData = ImGui::Button("Export map");
    ImGui::EndDisabled();
    ImGui::SameLine();
    const bool reload = ImGui::Button("Reload files##ImportExport");

    if (reload) {
        m_model.reload();
        setEditor(m_model.selected());
        report({ m_model.mapError().empty() ? m_model.progressError() : m_model.mapError() },
               "Lamplighter files reloaded.");
    } else if (import || exportData) {
        try {
            auto path = std::filesystem::u8path(m_filePath.data());
            if (path.is_relative())
                path = m_model.defaultExportPath().parent_path() / path;
            if (import) {
                const auto result = m_model.importMap(path);
                if (result)
                    setEditor(m_model.selected());
                report(result, "Imported route for this map.");
            } else {
                report(m_model.exportMap(path), "Map exported.");
            }
        } catch (const std::exception&) {
            report({ "Could not process the JSON path." }, "");
        }
    }
}

std::optional<Config::Position> LamplighterUi::capturePosition(Hack& hack) {
    Config::Position position;
    if (!m_model.canCapture(m_mapContext.read()) || !hack.tryReadCurrentPosition(position)) {
        report({ "The map, character or current position is unavailable. Try again in the game world." }, "");
        m_nextRead = {};
        return std::nullopt;
    }
    return position;
}

void LamplighterUi::report(FileResult result, const char* success) {
    m_statusError = !result;
    m_status = result ? success : std::move(result.error);
    Log::add(std::string(m_statusError ? "WARN: " : "INFO: ") + "Lamplighter: " + m_status);
}

} // namespace kx::lamplighter
