#pragma once

#include "config.h"

#include <cstdint>
#include <filesystem>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace kx::lamplighter {

inline constexpr std::size_t kNameCapacity = 128;
inline constexpr std::size_t kDescriptionCapacity = 2048;

struct Lantern {
    std::string id;
    std::string name;
    std::uint32_t mapId = 0;
    Config::Position position;
    std::uint32_t order = 0;
    std::string description;
    bool eventRequired = false;
};

using Lanterns = std::vector<Lantern>;
using Progress = std::map<std::uint32_t, std::set<std::string>>;

struct FileResult {
    std::string error;
    explicit operator bool() const { return error.empty(); }
};

/// Returns the display name for a supported `mapId`, or nullptr for other maps.
const char* mapName(std::uint32_t mapId);

/// Validates whether all three coordinates in `position` are finite.
bool finitePosition(const Config::Position& position);

/// Returns a new unique identifier, or an empty string on system failure.
std::string newLanternId();

class DataStore {
public:
    /// Uses `root` for per-map files and progress, without accessing disk at construction.
    explicit DataStore(std::filesystem::path root);

    /// Loads the active `mapId` into `lanterns`. Missing files represent empty data.
    FileResult loadMap(std::uint32_t mapId, Lanterns& lanterns) const;

    /// Replaces the file for `mapId` with `next` only if it still matches `previous`.
    FileResult saveMap(std::uint32_t mapId, const Lanterns& previous, const Lanterns& next) const;

    /// Parses `path` for the current `mapId`, storing validated points in `lanterns`.
    FileResult importMap(const std::filesystem::path& path, std::uint32_t mapId, Lanterns& lanterns) const;

    /// Creates a new `path` for `mapId` and `lanterns` without overwriting an existing file.
    FileResult exportMap(const std::filesystem::path& path, std::uint32_t mapId, const Lanterns& lanterns) const;

    /// Loads completion `progress` from disk. A missing file represents no completed lanterns.
    FileResult loadProgress(Progress& progress) const;

    /// Writes `next` progress only if the file still matches `previous`.
    FileResult saveProgress(const Progress& previous, const Progress& next) const;

    /// Creates an unused export path for `mapId` under the module's data directory.
    std::filesystem::path defaultExportPath(std::uint32_t mapId) const;

private:
    /// Returns the configured path to the data file for `mapId`.
    std::filesystem::path mapPath(std::uint32_t mapId) const;

    std::filesystem::path m_root;
};

} // namespace kx::lamplighter
