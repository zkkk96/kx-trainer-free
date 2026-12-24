#define NOMINMAX

#include "hack_gui.h"

#include "constants.h"
#include "gui_style.h"
#include "hack.h"
#include "internal/overlay.h"
#include "key_chord.h"
#include "log.h"
#include "shell_util.h"

#include "imgui/imgui.h"

#include <windows.h>

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <initializer_list>
#include <string>

namespace kx {
namespace {

struct ToggleDef {
    const char* name;
    const char* label;
    int defaultVk;
    bool (Hack::*isEnabled)() const;
    void (Hack::*setEnabled)(bool);
};

struct ActionDef {
    const char* name;
    int defaultVk;
    void (Hack::*action)();
};

using namespace Constants::Hotkeys;

// Keep the existing hotkey order while arranging the same toggles in groups on Controls.
enum ToggleIndex : std::size_t {
    NoFog, ObjectClipping, FullStrafe, Sprint, SuperSprint, Fly, Invisibility, WallClimb, Clipping,
    ToggleCount
};

constexpr ToggleDef kToggles[] = {
    { "No Fog", "No Fog", NO_FOG, &Hack::isFogEnabled, &Hack::setFog },
    { "Object Clipping", "Object Clipping", OBJECT_CLIPPING, &Hack::isObjectClippingEnabled, &Hack::setObjectClipping },
    { "Full Strafe", "Full Strafe", FULL_STRAFE, &Hack::isFullStrafeEnabled, &Hack::setFullStrafe },
    { "Sprint", "Sprint", SPRINT, &Hack::isSprintEnabled, &Hack::setSprint },
    { "Super Sprint", "Super Sprint", SUPER_SPRINT, &Hack::isSuperSprintEnabled, &Hack::setSuperSprint },
    { "Fly", "Fly", FLY, &Hack::isFlyEnabled, &Hack::setFly },
    { "Invisibility", "Invisibility (Mobs)", INVISIBILITY, &Hack::isInvisibilityEnabled, &Hack::setInvisibility },
    { "Wall Climb", "Wall Climb", WALL_CLIMB, &Hack::isWallClimbEnabled, &Hack::setWallClimb },
    { "Clipping", "Clipping", CLIPPING, &Hack::isClippingEnabled, &Hack::setClipping },
};
static_assert(std::size(kToggles) == ToggleCount);

constexpr ActionDef kActions[] = {
    { "Save Position", SAVE_POS, &Hack::savePosition },
    { "Load Position", LOAD_POS, &Hack::loadPosition },
};

constexpr size_t kToggleHotkeyBegin = std::size(kActions);
constexpr size_t kToggleHotkeyEnd = kToggleHotkeyBegin + std::size(kToggles);
constexpr size_t kToggleCount = std::size(kToggles);
constexpr char kAdditionalControls[] = "Additional Controls";

bool isToggleHotkeyIndex(int index) {
    return index >= static_cast<int>(kToggleHotkeyBegin) &&
        index < static_cast<int>(kToggleHotkeyEnd);
}

std::size_t toggleIndexFromHotkey(int hotkeyIndex) {
    return static_cast<std::size_t>(hotkeyIndex - static_cast<int>(kToggleHotkeyBegin));
}

bool isForcedHoldToggle(std::size_t toggleIndex) {
    return toggleIndex == SuperSprint || toggleIndex == Fly;
}

std::vector<Hotkey> buildHotkeys(std::function<void(Hack&)> onUnload) {
    std::vector<Hotkey> keys;
    keys.reserve(kToggleHotkeyEnd + 1);

    for (const auto& action : kActions) {
        keys.push_back({
            action.name,
            Config::KeyChord::single(action.defaultVk),
            {},
            [fn = action.action](Hack& h) { (h.*fn)(); },
        });
    }

    for (const auto& toggle : kToggles) {
        keys.push_back({
            toggle.name,
            Config::KeyChord::single(toggle.defaultVk),
            {},
            [get = toggle.isEnabled, set = toggle.setEnabled](Hack& h) {
                (h.*set)(!(h.*get)());
            },
        });
    }

    keys.push_back({
        "Unload",
        {}, // Unload requires an explicit hotkey binding.
        {},
        std::move(onUnload),
    });

    return keys;
}

bool layoutNearEqual(const Config::WindowLayout& a, const Config::WindowLayout& b) {
    constexpr float kEpsilon = 0.5f;
    return std::abs(a.x - b.x) < kEpsilon &&
        std::abs(a.y - b.y) < kEpsilon &&
        std::abs(a.width - b.width) < kEpsilon &&
        std::abs(a.height - b.height) < kEpsilon;
}

/// Draws a non-interactive section heading using the available width and `label`.
void drawSectionTitle(const char* label) {
    const ImGuiStyle& style = ImGui::GetStyle();
    const ImVec2 start = ImGui::GetCursorScreenPos();
    const ImVec2 size(ImGui::GetContentRegionAvail().x, ImGui::GetFrameHeight());
    ImGui::GetWindowDrawList()->AddRectFilled(start, ImVec2(start.x + size.x, start.y + size.y),
                                             ImGui::GetColorU32(ImGuiCol_Header), style.FrameRounding);
    ImGui::GetWindowDrawList()->AddText(ImVec2(start.x + style.FramePadding.x, start.y + style.FramePadding.y),
                                       ImGui::GetColorU32(ImGuiCol_Text), label);
    ImGui::Dummy(size);
}

/// Places the menu shortcut hint in the native title bar, leaving room for the close button.
void drawMenuHint() {
    constexpr char hint[] = "Insert \u00b7 Toggle menu";
    const ImGuiStyle& style = ImGui::GetStyle();
    const ImVec2 position = ImGui::GetWindowPos();
    const float hintWidth = ImGui::CalcTextSize(hint).x;
    const float rightPadding = ImGui::GetFrameHeight() + style.FramePadding.x;
    ImGui::GetWindowDrawList()->AddText(
        ImVec2(position.x + ImGui::GetWindowWidth() - rightPadding - hintWidth,
               position.y + style.FramePadding.y),
        ImGui::GetColorU32(ImGuiCol_TextDisabled), hint);
}

}

HackGUI::HackGUI(Hack& hack, void (*unload)())
    : m_hack(hack),
      m_unload(unload),
      m_hotkeys(buildHotkeys([this](Hack&) { requestUnload(); })) {
    m_prevChordHeld.resize(m_hotkeys.size());
    for (auto& hotkey : m_hotkeys)
        hotkey.currentBinding = Config::hotkeyBindingFor(hotkey.name);
    m_hotkeysRequireFocus = Config::hotkeysRequireFocus();
    loadHoldModes();
    restoreTogglesFromConfig();
    m_additionalControlsOpen = Config::sectionOpen(kAdditionalControls);
}

void HackGUI::loadHoldModes() {
    m_holdMode.resize(kToggleCount);
    for (std::size_t i = 0; i < kToggleCount; ++i)
        m_holdMode[i] = isForcedHoldToggle(i) || Config::hotkeyHoldFor(kToggles[i].name, false);
}

void HackGUI::setHoldMode(std::size_t toggleIndex, bool hold) {
    if (toggleIndex >= kToggleCount || (isForcedHoldToggle(toggleIndex) && !hold))
        return;

    m_holdMode[toggleIndex] = hold;
    const auto& toggle = kToggles[toggleIndex];
    Config::setHotkeyHold(toggle.name, hold);

    if (hold) {
        if ((m_hack.*toggle.isEnabled)())
            (m_hack.*toggle.setEnabled)(false);
        Config::setToggle(toggle.name, false);
    }

    Config::save();
}

void HackGUI::applyWindowLayout() {
    if (m_windowApplied)
        return;

    const Config::WindowLayout layout = Config::loadWindowLayout();
    ImGui::SetNextWindowPos(ImVec2(layout.x, layout.y), ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2(layout.width, layout.height), ImGuiCond_Always);
    m_windowApplied = true;
}

void HackGUI::saveWindowLayout(bool force) {
    if (!m_hasWindow)
        return;
    if (!force && m_savedLayout.width >= 0.f && layoutNearEqual(m_window, m_savedLayout))
        return;

    m_savedLayout = m_window;
    Config::setWindowLayout(m_window.x, m_window.y, m_window.width, m_window.height);
    Config::save();
}

void HackGUI::flushWindowLayout() {
    if (m_hasWindow) {
        m_savedLayout = m_window;
        Config::setWindowLayout(m_window.x, m_window.y, m_window.width, m_window.height);
    }
    Config::save(true);
}

void HackGUI::restoreTogglesFromConfig() {
    for (std::size_t i = 0; i < kToggleCount; ++i) {
        const auto& toggle = kToggles[i];
        if (m_holdMode[i]) {
            (m_hack.*toggle.setEnabled)(false);
            continue;
        }
        if (Config::toggleFor(toggle.name, false))
            (m_hack.*toggle.setEnabled)(true);
    }
}

void HackGUI::persistHotkeys() {
    for (const auto& hotkey : m_hotkeys)
        Config::setHotkeyBinding(hotkey.name, hotkey.currentBinding);
    Config::save();
}

void HackGUI::persistToggles() {
    for (std::size_t i = 0; i < kToggleCount; ++i) {
        const auto& toggle = kToggles[i];
        Config::setToggle(toggle.name, m_holdMode[i] ? false : (m_hack.*toggle.isEnabled)());
    }
    Config::save();
}

void HackGUI::renderHotkeyRow(int index) {
    Hotkey& hotkey = m_hotkeys[index];
    ImGui::PushID(index);

    ImGui::TableNextRow();
    ImGui::TableSetColumnIndex(0);
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(hotkey.name);
    ImGui::TableSetColumnIndex(1);
    ImGui::AlignTextToFramePadding();

    if (m_rebindingIndex == index) {
        if (m_rebindPhase == RebindPhase::WaitRelease)
            ImGui::TextDisabled("<Release all keys...>");
        else if (!m_rebindPreview.empty())
            ImGui::TextWrapped("<%s>", chordLabel(m_rebindPreview).c_str());
        else
            ImGui::TextWrapped("Press combo, release to set. Esc cancels. Del clears.");
        ImGui::PopID();
        return;
    }

    ImGui::TextWrapped("%s", chordLabel(hotkey.currentBinding).c_str());
    ImGui::TableSetColumnIndex(2);
    if (ImGui::Button("Change"))
        beginRebind(index);

    if (isToggleHotkeyIndex(index)) {
        const std::size_t ti = toggleIndexFromHotkey(index);
        ImGui::TableSetColumnIndex(3);
        if (isForcedHoldToggle(ti)) {
            ImGui::BeginDisabled();
            bool hold = true;
            ImGui::Checkbox("Hold", &hold);
            ImGui::EndDisabled();
        } else {
            bool hold = m_holdMode[ti];
            if (ImGui::Checkbox("Hold", &hold))
                setHoldMode(ti, hold);
        }
    }

    ImGui::PopID();
}

bool HackGUI::keyDown(int vk) const {
    return (GetAsyncKeyState(vk) & 0x8000) != 0;
}

bool HackGUI::keyPressed(int vk) {
    return keyDown(vk) && !m_keyWasDown[vk];
}

void HackGUI::updateKeyState() {
    for (int vk = 0; vk < 256; ++vk)
        m_keyWasDown[vk] = keyDown(vk);
}

void HackGUI::beginRebind(int index) {
    m_rebindingIndex = index;
    m_rebindPhase = RebindPhase::WaitRelease;
    m_rebindPreview = {};
    updateKeyState();
}

void HackGUI::endRebind() {
    m_rebindingIndex = -1;
    m_rebindPhase = RebindPhase::None;
    m_rebindPreview = {};
}

bool HackGUI::bindingInUseByOther(int exceptIndex, const Config::KeyChord& binding) const {
    if (binding.empty())
        return false;

    for (int i = 0; i < static_cast<int>(m_hotkeys.size()); ++i) {
        if (i == exceptIndex || m_hotkeys[i].currentBinding.empty())
            continue;
        if (m_hotkeys[i].currentBinding == binding)
            return true;
    }
    return false;
}

bool HackGUI::tryAssignBinding(int index, const Config::KeyChord& binding) {
    if (index < 0 || index >= static_cast<int>(m_hotkeys.size()))
        return false;

    if (!binding.empty() && bindingInUseByOther(index, binding)) {
        Log::add("WARN: " + chordLabel(binding) + " is already bound to another feature.");
        return false;
    }

    m_hotkeys[index].currentBinding = binding;
    return true;
}

void HackGUI::handleHoldHotkeys() {
    for (std::size_t i = 0; i < kToggleCount; ++i) {
        if (!m_holdMode[i])
            continue;

        const auto& toggle = kToggles[i];
        const auto& binding = m_hotkeys[kToggleHotkeyBegin + i].currentBinding;
        if (binding.empty())
            continue;

        const bool on = chordHeld(binding);
        if ((m_hack.*toggle.isEnabled)() == on)
            continue;

        (m_hack.*toggle.setEnabled)(on);
    }
}

void HackGUI::handlePressedHotkeys() {
    for (std::size_t i = 0; i < m_hotkeys.size(); ++i) {
        if (isToggleHotkeyIndex(static_cast<int>(i)) &&
            m_holdMode[toggleIndexFromHotkey(static_cast<int>(i))]) {
            continue;
        }

        const auto& hotkey = m_hotkeys[i];
        if (hotkey.currentBinding.empty() || !hotkey.action)
            continue;

        const bool active = chordHeld(hotkey.currentBinding);
        if (!active || m_prevChordHeld[i])
            continue;

        hotkey.action(m_hack);
        if (isToggleHotkeyIndex(static_cast<int>(i)))
            persistToggles();
    }
}

void HackGUI::handleHotkeys() {
    if (m_rebindPhase != RebindPhase::None)
        return;

    if (m_lamplighter.capturesKeyboard()) {
        releaseHoldToggles();
        for (std::size_t index = 0; index < m_hotkeys.size(); ++index)
            m_prevChordHeld[index] = chordHeld(m_hotkeys[index].currentBinding);
        return;
    }

    if (!shouldProcessHotkeys()) {
        releaseHoldToggles();
        std::fill(m_prevChordHeld.begin(), m_prevChordHeld.end(), false);
        return;
    }

    handleHoldHotkeys();
    handlePressedHotkeys();

    for (std::size_t i = 0; i < m_hotkeys.size(); ++i)
        m_prevChordHeld[i] = chordHeld(m_hotkeys[i].currentBinding);
}

bool HackGUI::shouldProcessHotkeys() const {
    if (!m_hotkeysRequireFocus)
        return true;
    const HWND game = Overlay_GameHwnd();
    return game && GetForegroundWindow() == game;
}

void HackGUI::releaseHoldToggles() {
    for (std::size_t i = 0; i < kToggleCount; ++i) {
        if (!m_holdMode[i])
            continue;
        const auto& toggle = kToggles[i];
        if ((m_hack.*toggle.isEnabled)())
            (m_hack.*toggle.setEnabled)(false);
    }
}

void HackGUI::handleRebinding() {
    if (m_rebindPhase == RebindPhase::None)
        return;

    if (keyPressed(VK_ESCAPE)) {
        endRebind();
        return;
    }

    if (keyPressed(VK_DELETE) || keyPressed(VK_BACK)) {
        if (m_rebindingIndex >= 0)
            m_hotkeys[m_rebindingIndex].currentBinding = {};
        persistHotkeys();
        endRebind();
        return;
    }

    if (m_rebindPhase == RebindPhase::WaitRelease) {
        if (anyInputHeld())
            return;
        m_rebindPhase = RebindPhase::Listen;
        m_rebindPreview = {};
        return;
    }

    for (int vk = 1; vk < 256; ++vk) {
        if (isBindableKey(vk) && keyPressed(vk))
            addKeyToChord(m_rebindPreview, vk);
    }

    const Config::KeyChord held = readHeldBindableKeys();
    for (int vk : held.keys)
        addKeyToChord(m_rebindPreview, vk);

    if (held.empty()) {
        if (!m_rebindPreview.empty() && m_rebindingIndex >= 0) {
            if (tryAssignBinding(m_rebindingIndex, m_rebindPreview))
                persistHotkeys();
            endRebind();
        }
    }
}

void HackGUI::renderToggle(std::size_t index) {
    const auto& toggle = kToggles[index];
    const bool hold = m_holdMode[index];
    ImGui::BeginDisabled(hold);
    bool enabled = (m_hack.*toggle.isEnabled)();
    if (ImGui::Checkbox(toggle.label, &enabled)) {
        (m_hack.*toggle.setEnabled)(enabled);
        persistToggles();
    }
    ImGui::EndDisabled();
    if (hold && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("Hold hotkey controls this");
}

void HackGUI::renderControls() {
    const auto drawToggles = [this](const char* tableId, std::initializer_list<ToggleIndex> toggles) {
        if (!ImGui::BeginTable(tableId, 2, ImGuiTableFlags_SizingStretchSame))
            return;
        for (const auto index : toggles) {
            ImGui::TableNextColumn();
            renderToggle(index);
        }
        ImGui::EndTable();
    };

    drawSectionTitle("Movement");
    drawToggles("Movement toggles", { Sprint, SuperSprint, WallClimb, Fly });
    renderSprintMultiplier();

    ImGui::Spacing();
    drawSectionTitle("Position");
    renderActions();

    ImGui::SetNextItemOpen(m_additionalControlsOpen, ImGuiCond_Once);
    const bool showAdditional = ImGui::CollapsingHeader(kAdditionalControls);
    if (showAdditional != m_additionalControlsOpen) {
        m_additionalControlsOpen = showAdditional;
        Config::setSectionOpen(kAdditionalControls, showAdditional);
        Config::save();
    }
    if (showAdditional)
        drawToggles("Additional toggles", { NoFog, ObjectClipping, FullStrafe, Invisibility, Clipping });
}

void HackGUI::renderSprintMultiplier() {
    float multiplier = m_hack.sprintMultiplier();
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Sprint multiplier");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(-FLT_MIN);
    if (ImGui::SliderFloat("##Sprint multiplier", &multiplier,
                           Constants::Settings::SPRINT_MULTIPLIER_MIN,
                           Constants::Settings::SPRINT_MULTIPLIER_MAX,
                           "%.2f\u00d7", ImGuiSliderFlags_AlwaysClamp)) {
        m_hack.setSprintMultiplier(multiplier);
        Config::setSprintMultiplier(m_hack.sprintMultiplier());
    }
    if (ImGui::IsItemDeactivatedAfterEdit())
        Config::save();
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Normal movement speed x this multiplier while Sprint is enabled.");
}

void HackGUI::renderActions() {
    const float width = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) / 2.f;
    for (std::size_t i = 0; i < std::size(kActions); ++i) {
        if (i > 0)
            ImGui::SameLine();
        const ImVec2 size(i + 1 < std::size(kActions) ? ImVec2(width, 0) : ImVec2(-1.f, 0));
        if (ImGui::Button(kActions[i].name, size))
            (m_hack.*kActions[i].action)();
    }
    ImGui::Spacing();
}

void HackGUI::renderHotkeys() {
    handleRebinding();
    if (ImGui::Checkbox("Only when game is focused", &m_hotkeysRequireFocus)) {
        Config::setHotkeysRequireFocus(m_hotkeysRequireFocus);
        Config::save();
    }
    ImGui::Spacing();

    const bool disableHotkeyControls = m_rebindingIndex >= 0;
    if (disableHotkeyControls)
        ImGui::BeginDisabled();

    constexpr auto tableFlags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH;
    if (ImGui::BeginTable("Hotkey bindings", 4, tableFlags)) {
        const float padding = ImGui::GetStyle().FramePadding.x * 2.f;
        ImGui::TableSetupColumn("Action", ImGuiTableColumnFlags_WidthFixed, ImGui::CalcTextSize("Object Clipping").x);
        ImGui::TableSetupColumn("Binding", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("Edit", ImGuiTableColumnFlags_WidthFixed, ImGui::CalcTextSize("Change").x + padding);
        ImGui::TableSetupColumn("Mode", ImGuiTableColumnFlags_WidthFixed, ImGui::CalcTextSize("Hold").x +
                               ImGui::GetFrameHeight() + ImGui::GetStyle().ItemInnerSpacing.x);
        ImGui::TableHeadersRow();
        for (int index = 0; index < static_cast<int>(m_hotkeys.size()); ++index)
            renderHotkeyRow(index);
        ImGui::EndTable();
    }

    if (disableHotkeyControls)
        ImGui::EndDisabled();

    ImGui::Separator();
    if (ImGui::Button("Apply Recommended Defaults")) {
        for (auto& hotkey : m_hotkeys)
            hotkey.currentBinding = hotkey.recommendedBinding;
        persistHotkeys();
    }
    ImGui::SameLine();
    if (ImGui::Button("Unbind All")) {
        for (auto& hotkey : m_hotkeys)
            hotkey.currentBinding = {};
        persistHotkeys();
    }
    ImGui::Spacing();
}

void HackGUI::renderLog() {
    Log::renderInline(std::max(100.f, ImGui::GetContentRegionAvail().y - ImGui::GetFrameHeightWithSpacing()));
    if (ImGui::Button("Copy Log"))
        Log::copyToClipboard();
    ImGui::SameLine();
    if (ImGui::Button("Clear Log"))
        Log::clear();
    ImGui::Spacing();
}

void HackGUI::renderInfo() {
    ImGui::Text("KX Trainer by Krixx");
    ImGui::Text("Consider the paid version at kxtools.xyz!");
    ImGui::Separator();

    if (ImGui::Button("Repository"))
        openUrl("https://github.com/Krixx1337/KX-Trainer-Free");
    ImGui::SameLine();
    if (ImGui::Button("kxtools.xyz"))
        openUrl("https://kxtools.xyz");
    ImGui::SameLine();
    if (ImGui::Button("Discord"))
        openUrl("https://discord.gg/z92rnB4kHm");
}

void HackGUI::requestUnload() {
    flushWindowLayout();
    if (m_unload)
        m_unload();
}

void HackGUI::renderTabs() {
    bool lamplighterDrawn = false;
    bool hotkeysDrawn = false;
    if (ImGui::BeginTabBar("Trainer pages", ImGuiTabBarFlags_FittingPolicyResizeDown)) {
        constexpr float pageCount = 5.f;
        const float tabWidth = (ImGui::GetContentRegionAvail().x -
                                (pageCount - 1.f) * ImGui::GetStyle().ItemInnerSpacing.x) / pageCount;

        // Each page owns its scroll position and leaves the same amount of room for the footer.
        const auto drawTab = [tabWidth](const char* name, const auto& drawContent) {
            ImGui::SetNextItemWidth(tabWidth);
            if (!ImGui::BeginTabItem(name))
                return false;
            const bool visible = ImGui::BeginChild(name, ImVec2(0.f, -Gui::unloadFooterHeight()));
            if (visible)
                drawContent();
            ImGui::EndChild();
            ImGui::EndTabItem();
            return visible;
        };

        drawTab("Controls", [this] { renderControls(); });
        lamplighterDrawn = drawTab("Lamplighter", [this] { m_lamplighter.render(m_hack); });
        hotkeysDrawn = drawTab("Hotkeys", [this] { renderHotkeys(); });
        drawTab("Log", [this] { renderLog(); });
        drawTab("Info", [this] { renderInfo(); });
        ImGui::EndTabBar();
    }
    if (!lamplighterDrawn)
        m_lamplighter.suspend();
    if (!hotkeysDrawn && m_rebindPhase != RebindPhase::None)
        endRebind();
}

void HackGUI::render(bool* showMenu) {
    handleHotkeys();
    m_hack.tick();

    const bool visible = showMenu && *showMenu;
    if (!m_menuWasVisible && visible)
        updateKeyState();
    if (m_menuWasVisible && !visible) {
        if (m_rebindPhase != RebindPhase::None)
            endRebind();
        saveWindowLayout(true);
    }
    m_menuWasVisible = visible;

    if (!visible) {
        m_lamplighter.suspend();
        return;
    }

    applyWindowLayout();
    ImGui::SetNextWindowSizeConstraints(ImVec2(560.f, 280.f), ImVec2(FLT_MAX, FLT_MAX));
    constexpr auto windowFlags = ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
    const bool expanded = ImGui::Begin("KX Trainer Free###KXTrainer", showMenu, windowFlags);
    const ImVec2 position = ImGui::GetWindowPos();
    if (expanded) {
        const ImVec2 size = ImGui::GetWindowSize();
        m_window = { position.x, position.y, size.x, size.y };
        m_hasWindow = true;
        drawMenuHint();
        renderTabs();
        if (Gui::drawUnloadFooter())
            requestUnload();
    } else {
        m_window.x = position.x;
        m_window.y = position.y;
        m_lamplighter.suspend();
        if (m_rebindPhase != RebindPhase::None)
            endRebind();
    }

    saveWindowLayout();
    updateKeyState();
    ImGui::End();
}

}
