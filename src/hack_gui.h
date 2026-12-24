#pragma once

#include "config.h"
#include "lamplighter/lamplighter_ui.h"
#include "nodes/nodes_ui.h"

#include <array>
#include <functional>
#include <vector>

namespace kx {

class Hack;

struct Hotkey {
    const char* name; // Stable key in config.json.
    const char* label;
    Config::KeyChord recommendedBinding;
    Config::KeyChord currentBinding;
    std::function<void(Hack&)> action;
};

class HackGUI {
public:
    explicit HackGUI(Hack& hack, void (*unload)());
    void render(bool* showMenu);
    void flushWindowLayout();

private:
    enum class RebindPhase { None, WaitRelease, Listen };

    Hack& m_hack;
    lamplighter::LamplighterUi m_lamplighter;
    nodes::NodesUi m_nodes;
    void (*m_unload)();
    std::vector<Hotkey> m_hotkeys;
    std::vector<bool> m_holdMode;
    int m_rebindingIndex = -1;
    RebindPhase m_rebindPhase = RebindPhase::None;
    Config::KeyChord m_rebindPreview;
    std::vector<bool> m_prevChordHeld;
    std::array<bool, 256> m_keyWasDown{};

    Config::WindowLayout m_window{};
    Config::WindowLayout m_savedLayout{ -1.f, -1.f, -1.f, -1.f };
    bool m_windowApplied = false;
    bool m_hasWindow = false;
    bool m_menuWasVisible = false;
    bool m_additionalControlsOpen = false;
    bool m_hotkeysRequireFocus = true;

    void loadHoldModes();
    void setHoldMode(std::size_t toggleIndex, bool hold);
    bool shouldProcessHotkeys() const;
    void releaseHoldToggles();
    void handleHotkeys();
    void handleHoldHotkeys();
    void handlePressedHotkeys();
    void handleRebinding();
    void beginRebind(int index);
    void endRebind();
    bool bindingInUseByOther(int exceptIndex, const Config::KeyChord& binding) const;
    bool tryAssignBinding(int index, const Config::KeyChord& binding);
    bool keyDown(int vk) const;
    bool keyPressed(int vk);
    void updateKeyState();
    void renderHotkeyRow(int index);

    /// Draws the scrollable pages, reserving space below them for the footer.
    void renderTabs();

    /// Draws the movement, position and additional controls on the default page.
    void renderControls();

    /// Draws the toggle at `index` and persists changes made to it.
    void renderToggle(std::size_t index);

    void renderSprintMultiplier();
    void renderActions();
    void renderHotkeys();
    void renderLog();
    void renderInfo();
    void requestUnload();
    void persistHotkeys();
    void persistToggles();
    void restoreTogglesFromConfig();
    void applyWindowLayout();
    void saveWindowLayout(bool force = false);
};

}
