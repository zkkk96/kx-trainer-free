#include "lamplighter/lamplighter.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <tuple>
#include <utility>

namespace kx::lamplighter {
namespace {

/// Returns the Euclidean distance between `origin` and `target` in native coordinate units.
double distanceBetween(const Config::Position& origin, const Config::Position& target) {
    return std::hypot(static_cast<double>(origin.x) - target.x,
                      static_cast<double>(origin.y) - target.y,
                      static_cast<double>(origin.z) - target.z);
}

} // namespace

Lamplighter::Lamplighter(std::filesystem::path directory) : m_store(std::move(directory)) {}

bool Lamplighter::syncSession(std::optional<MapSession> session) {
    if (m_session == session)
        return false;

    const auto previousMap = mapId();
    m_session = std::move(session);
    m_selectedId.clear();
    if (mapId() != previousMap)
        reloadMap();
    if (!m_progressLoaded && mapName(mapId()))
        reloadProgress();
    return true;
}

void Lamplighter::reload() {
    if (!mapName(mapId()))
        return;
    reloadMap();
    reloadProgress();
}

void Lamplighter::reloadMap() {
    m_lanterns.clear();
    m_mapError.clear();
    if (mapName(mapId()))
        m_mapError = m_store.loadMap(mapId(), m_lanterns).error;
    if (!selected())
        m_selectedId.clear();
}

void Lamplighter::reloadProgress() {
    m_progress.clear();
    m_progressError = m_store.loadProgress(m_progress).error;
    m_progressLoaded = true;
}

std::uint32_t Lamplighter::mapId() const {
    return m_session ? m_session->mapId : 0;
}

std::vector<LanternRow> Lamplighter::rows(const ListOptions& options) const {
    std::vector<LanternRow> result;
    result.reserve(m_lanterns.size());
    const bool hasPosition = options.position && finitePosition(*options.position);
    for (const auto& lantern : m_lanterns) {
        const bool completed = isCompleted(lantern.id);
        if (options.hideCompleted && completed)
            continue;
        LanternRow row{ &lantern, completed, std::nullopt };
        if (hasPosition)
            row.distance = distanceBetween(*options.position, lantern.position);
        result.push_back(row);
    }
    std::sort(result.begin(), result.end(), [&options](const LanternRow& left, const LanternRow& right) {
        if (options.sort == Sort::Distance && left.distance != right.distance)
            return left.distance < right.distance;
        return std::tie(left.lantern->order, left.lantern->id) <
               std::tie(right.lantern->order, right.lantern->id);
    });
    return result;
}

bool Lamplighter::select(const std::string& id) {
    const auto found = std::find_if(m_lanterns.begin(), m_lanterns.end(),
                                    [&id](const Lantern& lantern) { return lantern.id == id; });
    if (found == m_lanterns.end())
        return false;
    m_selectedId = id;
    return true;
}

bool Lamplighter::moveSelection(Step step, const ListOptions& options) {
    auto unfiltered = options;
    unfiltered.hideCompleted = false;
    const auto ordered = rows(unfiltered);
    if (ordered.empty())
        return false;

    const auto found = std::find_if(ordered.begin(), ordered.end(), [this](const LanternRow& row) {
        return row.lantern->id == m_selectedId;
    });
    const auto count = ordered.size();
    const bool backwards = step == Step::Previous;
    const std::size_t stride = backwards ? count - 1 : 1;
    std::size_t index = found == ordered.end()
        ? (backwards ? 0 : count - 1)
        : static_cast<std::size_t>(found - ordered.begin());
    for (std::size_t tried = 0; tried < count; ++tried) {
        index = (index + stride) % count;
        const auto& candidate = ordered[index];
        if (!candidate.completed || (!options.hideCompleted && step != Step::NextIncomplete))
            return select(candidate.lantern->id);
    }
    return false;
}

std::optional<std::size_t> Lamplighter::selectedIndex() const {
    const auto found = std::find_if(m_lanterns.begin(), m_lanterns.end(),
                                    [this](const Lantern& lantern) { return lantern.id == m_selectedId; });
    if (found == m_lanterns.end())
        return std::nullopt;
    return static_cast<std::size_t>(found - m_lanterns.begin());
}

const Lantern* Lamplighter::selected() const {
    const auto index = selectedIndex();
    return index ? &m_lanterns[*index] : nullptr;
}

bool Lamplighter::canCapture(const std::optional<MapSession>& live) const {
    return live && live == m_session && mapName(live->mapId) && m_mapError.empty();
}

FileResult Lamplighter::teleportSelected(const std::optional<MapSession>& live,
                                         const std::function<bool(const Config::Position&)>& writer) const {
    const auto* target = selected();
    if (!canCapture(live) || !target || target->mapId != live->mapId || !finitePosition(target->position))
        return { "The map, character or target changed. Select a lantern on the current map." };
    if (!writer || !writer(target->position))
        return { "Could not move the character. Check that the game world and position are available." };
    return {};
}

FileResult Lamplighter::saveMap(Lanterns next) {
    if (!mapName(mapId()) || !m_mapError.empty())
        return { "The current map file is unavailable. Reload it before making changes." };
    auto result = m_store.saveMap(mapId(), m_lanterns, next);
    if (result) {
        m_lanterns = std::move(next);
        if (!selected())
            m_selectedId.clear();
    }
    return result;
}

FileResult Lamplighter::add(const Config::Position& position, const std::string& name,
                             const std::string& description, bool eventRequired) {
    const auto last = std::max_element(m_lanterns.begin(), m_lanterns.end(),
                                       [](const Lantern& left, const Lantern& right) {
                                           return left.order < right.order;
                                       });
    const auto lastOrder = last == m_lanterns.end() ? 0 : last->order;
    if (lastOrder == std::numeric_limits<std::uint32_t>::max())
        return { "The route order is too large to append another lantern." };
    const auto id = newLanternId();
    if (id.empty())
        return { "Could not generate a unique lantern ID." };

    auto next = m_lanterns;
    next.push_back({ id, name, mapId(), position, lastOrder + 1, description, eventRequired });
    const auto result = saveMap(std::move(next));
    if (result)
        select(id);
    return result;
}

FileResult Lamplighter::editSelected(const std::string& name, const std::string& description, bool eventRequired) {
    const auto index = selectedIndex();
    if (!index)
        return { "Select a lantern to edit." };
    auto next = m_lanterns;
    next[*index].name = name;
    next[*index].description = description;
    next[*index].eventRequired = eventRequired;
    return saveMap(std::move(next));
}

FileResult Lamplighter::updateSelectedPosition(const Config::Position& position) {
    const auto index = selectedIndex();
    if (!index)
        return { "Select a lantern to update." };
    auto next = m_lanterns;
    next[*index].position = position;
    return saveMap(std::move(next));
}

FileResult Lamplighter::deleteSelected() {
    const auto index = selectedIndex();
    if (!index)
        return { "Select a lantern to delete." };
    auto next = m_lanterns;
    next.erase(next.begin() + *index);
    return saveMap(std::move(next));
}

FileResult Lamplighter::importMap(const std::filesystem::path& path) {
    Lanterns next;
    const auto result = m_store.importMap(path, mapId(), next);
    return result ? saveMap(std::move(next)) : result;
}

FileResult Lamplighter::exportMap(const std::filesystem::path& path) const {
    if (!m_mapError.empty())
        return { "The current map file is unavailable. Reload it before exporting." };
    return m_store.exportMap(path, mapId(), m_lanterns);
}

FileResult Lamplighter::saveProgress(Progress next) {
    if (!m_progressLoaded || !m_progressError.empty())
        return { "Progress is unavailable. Fix the file or reload before saving." };
    const auto result = m_store.saveProgress(m_progress, next);
    if (result)
        m_progress = std::move(next);
    return result;
}

FileResult Lamplighter::setSelectedCompleted(bool completed, bool advance, const ListOptions& options) {
    const auto* lantern = selected();
    if (!lantern)
        return { "Select a lantern to change its completion status." };

    if (completed != isCompleted(lantern->id)) {
        auto next = m_progress;
        if (completed) {
            next[mapId()].insert(lantern->id);
        } else {
            auto& ids = next[mapId()];
            ids.erase(lantern->id);
            if (ids.empty())
                next.erase(mapId());
        }
        const auto result = saveProgress(std::move(next));
        if (!result)
            return result;
    }
    if (completed && advance)
        moveSelection(Step::NextIncomplete, options);
    return {};
}

FileResult Lamplighter::resetProgress() {
    if (!mapName(mapId()) || !m_mapError.empty())
        return { "Progress can only be reset on an available supported map." };
    auto next = m_progress;
    next.erase(mapId());
    return saveProgress(std::move(next));
}

bool Lamplighter::isCompleted(const std::string& id) const {
    const auto found = m_progress.find(mapId());
    return found != m_progress.end() && found->second.count(id) != 0;
}

std::size_t Lamplighter::completedCount() const {
    return static_cast<std::size_t>(std::count_if(m_lanterns.begin(), m_lanterns.end(), [this](const Lantern& lantern) {
        return isCompleted(lantern.id);
    }));
}

std::filesystem::path Lamplighter::defaultExportPath() const {
    return m_store.defaultExportPath(mapId());
}

} // namespace kx::lamplighter
