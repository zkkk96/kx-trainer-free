#pragma once

#include <chrono>
#include <cstdint>
#include <optional>
#include <string>

namespace kx::lamplighter {

// Identifies the current map instance and character. Character names are held in memory only.
struct MapSession {
    std::uint32_t mapId = 0;
    std::uint32_t shardId = 0;
    std::uint32_t instance = 0;
    std::string character;

    /// Compares this session with `other`. Returns true for the same map instance and character.
    bool operator==(const MapSession& other) const;
};

class MapContext {
public:
    /// Selects the mapping named by the game's command line or its default MumbleLink name.
    MapContext();

    /// Selects a specific `mappingName` for the current process.
    explicit MapContext(std::wstring mappingName);

    /// Releases the shared-memory view and handle.
    ~MapContext();

    MapContext(const MapContext&) = delete;
    MapContext& operator=(const MapContext&) = delete;

    /// Returns a session only after an advancing tick from this process. Uses `now` for expiry.
    std::optional<MapSession> read(
        std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now());

private:
    /// Opens the named mapping and maps a read-only view. Returns false on failure.
    bool open();

    std::wstring m_mappingName;
    void* m_mapping = nullptr;
    const void* m_view = nullptr;
    std::optional<std::uint32_t> m_tick;
    std::optional<std::chrono::steady_clock::time_point> m_lastSample;
    std::optional<std::chrono::steady_clock::time_point> m_lastAdvance;
};
} // namespace kx::lamplighter
