#pragma once

#include "lamplighter/lamplighter_data.h"
#include "lamplighter/map_context.h"

#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace kx::lamplighter {

enum class Sort { Route, Distance };
enum class Step { Previous, Next, NextIncomplete };

struct ListOptions {
    Sort sort = Sort::Route;
    bool hideCompleted = false;
    std::optional<Config::Position> position;
};

struct LanternRow {
    const Lantern* lantern = nullptr;
    bool completed = false;
    std::optional<double> distance;
};

class Lamplighter {
public:
    /// Configures the module to use the DLL-relative data `directory`.
    explicit Lamplighter(std::filesystem::path directory);

    /// Applies the latest `session`. Returns true when the active map or character changed.
    bool syncSession(std::optional<MapSession> session);

    /// Reloads the active map and progress files after an external edit or a write conflict.
    void reload();

    /// Returns rows ordered and filtered according to `options`. Rows expire on data changes.
    std::vector<LanternRow> rows(const ListOptions& options) const;

    /// Selects the active map's lantern with `id`. Returns false if it no longer exists.
    bool select(const std::string& id);

    /// Clears the current lantern selection so a new point can be entered.
    void clearSelection() { m_selectedId.clear(); }

    /// Advances selection using `step` and `options`. Returns false when no matching target exists.
    bool moveSelection(Step step, const ListOptions& options);

    /// Returns the selected lantern, or nullptr if it is unavailable.
    const Lantern* selected() const;

    /// Returns the active map ID, or zero if the session is unavailable.
    std::uint32_t mapId() const;

    /// Returns true when `live` matches the active session on a supported map with usable data.
    bool canCapture(const std::optional<MapSession>& live) const;

    /// Handles an explicit manual request using `live` and the provided position `writer`.
    FileResult teleportSelected(const std::optional<MapSession>& live,
                                const std::function<bool(const Config::Position&)>& writer) const;

    /// Adds a uniquely identified lantern at `position` with the given `name`, `description` and event flag.
    FileResult add(const Config::Position& position, const std::string& name,
                   const std::string& description, bool eventRequired);

    /// Changes the selected lantern's `name`, `description`, and event flag.
    FileResult editSelected(const std::string& name, const std::string& description, bool eventRequired);

    /// Changes only the selected lantern's coordinates to the current `position`.
    FileResult updateSelectedPosition(const Config::Position& position);

    /// Removes the selected lantern from the map file and clears the selection on success.
    FileResult deleteSelected();

    /// Replaces the current map with validated data from `path`, retaining progress by stable ID.
    FileResult importMap(const std::filesystem::path& path);

    /// Exports the map's coordinate data to a new file at `path`.
    FileResult exportMap(const std::filesystem::path& path) const;

    /// Sets the selected lantern's `completed` state. Advances only if `advance` is true and saving succeeds.
    FileResult setSelectedCompleted(bool completed, bool advance, const ListOptions& options);

    /// Clears saved progress for the current map only.
    FileResult resetProgress();

    /// Returns whether `id` is marked complete on the active map.
    bool isCompleted(const std::string& id) const;

    /// Returns the number of completed lanterns still present in the active route.
    std::size_t completedCount() const;

    /// Returns the current route size.
    std::size_t totalCount() const { return m_lanterns.size(); }

    /// Returns the active route's file error, or an empty string when usable.
    const std::string& mapError() const { return m_mapError; }

    /// Returns the progress file's error, or an empty string when usable.
    const std::string& progressError() const { return m_progressError; }

    /// Returns the suggested export file for the active map.
    std::filesystem::path defaultExportPath() const;

private:
    /// Loads the active route from storage and drops any invalid selection.
    void reloadMap();

    /// Reads the progress file and stores its load status.
    void reloadProgress();

    /// Returns the selected entry's index in the route, or no index.
    std::optional<std::size_t> selectedIndex() const;

    /// Persists `next` to the active map before switching the in-memory route.
    FileResult saveMap(Lanterns next);

    /// Persists `next` progress before switching the in-memory copy.
    FileResult saveProgress(Progress next);

    DataStore m_store;
    std::optional<MapSession> m_session;
    Lanterns m_lanterns;
    Progress m_progress;
    std::string m_selectedId;
    std::string m_mapError;
    std::string m_progressError;
    bool m_progressLoaded = false;
};

} // namespace kx::lamplighter
