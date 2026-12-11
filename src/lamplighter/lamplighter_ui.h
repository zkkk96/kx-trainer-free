#pragma once

#include "lamplighter/lamplighter.h"

#include <array>
#include <chrono>

namespace kx {
class Hack;

namespace lamplighter {

class LamplighterUi {
public:
    /// Creates an editor rooted at the DLL's data directory.
    LamplighterUi();

    /// Opens the Lamplighter window.
    void open() { m_open = true; }

    /// Clears the keyboard capture when the main menu is hidden.
    void suspend();

    /// Returns true when a Lamplighter text input owns the keyboard.
    bool capturesKeyboard() const { return m_open && m_keyboardEditing; }

    /// Draws the window and uses `hack` to read current coordinates and handle explicit teleport clicks.
    void render(Hack& hack);

private:
    /// Polls MumbleLink at a fixed interval, refreshing the model if the session changed.
    void refreshSession();

    /// Draws the map route, reading `hack` only when valid player coordinates are available.
    void renderMap(Hack& hack);

    /// Draws the list according to `options`. Only a row button calls the position writer in `hack`.
    void renderTable(const ListOptions& options, Hack& hack);

    /// Draws the selected lantern's progress actions using the current list `options`.
    void renderProgressActions(const ListOptions& options);

    /// Draws the editor, using `hack` to capture the current coordinates on request.
    void renderEditor(Hack& hack, bool positionAvailable);

    /// Draws JSON import and export controls for the current map.
    void renderFiles();

    /// Returns current coordinates from `hack` after freshly validating the session.
    std::optional<Config::Position> capturePosition(Hack& hack);

    /// Updates the edit fields from `lantern`, or clears them for a new point.
    void setEditor(const Lantern* lantern);

    /// Shows and logs the `result` or the provided `success` message.
    void report(FileResult result, const char* success);

    MapContext m_mapContext;
    Lamplighter m_model;
    std::optional<MapSession> m_live;
    std::chrono::steady_clock::time_point m_nextRead{};
    bool m_open = false;
    bool m_keyboardEditing = false;
    bool m_hideCompleted = false;
    bool m_eventRequired = false;
    bool m_statusError = false;
    Sort m_sort = Sort::Route;
    std::string m_status;
    std::string m_editId;
    std::array<char, kNameCapacity> m_name{};
    std::array<char, kDescriptionCapacity> m_description{};
    std::array<char, 2048> m_filePath{};
};

} // namespace lamplighter
} // namespace kx
