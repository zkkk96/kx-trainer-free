#include "lamplighter/map_context.h"

#include "internal/nlohmann/json.hpp"

#include <windows.h>
#include <shellapi.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstring>
#include <cwchar>
#include <iterator>
#include <utility>

namespace kx::lamplighter {
namespace {

constexpr auto kTelemetryTimeout = std::chrono::milliseconds(750);

// Wire layout through the context block. The full mapping also reserves a UTF-16 description.
struct LinkSnapshot {
    std::uint32_t version;
    std::uint32_t tick;
    std::array<float, 9> avatarVectors;
    wchar_t application[256];
    std::array<float, 9> cameraVectors;
    wchar_t identity[256];
    std::uint32_t contextLength;
    std::array<unsigned char, 256> context;
};

constexpr DWORD kMappingSize = sizeof(LinkSnapshot) + 2048 * sizeof(wchar_t);
constexpr std::size_t kMapIdOffset = 28;
constexpr std::size_t kShardIdOffset = 36;
constexpr std::size_t kInstanceOffset = 40;
constexpr std::size_t kProcessIdOffset = 80;

static_assert(offsetof(LinkSnapshot, identity) == 592);
static_assert(offsetof(LinkSnapshot, context) == 1108);
static_assert(kMappingSize == 5460);

/// Returns the game's MumbleLink name, including a custom name passed with -mumble.
std::wstring mappingNameFromCommandLine() {
    int count = 0;
    wchar_t** arguments = CommandLineToArgvW(GetCommandLineW(), &count);
    std::wstring name = L"MumbleLink";
    if (arguments) {
        for (int index = 1; index + 1 < count; ++index) {
            if (_wcsicmp(arguments[index], L"-mumble") == 0 && arguments[index + 1][0]) {
                name = arguments[index + 1];
                break;
            }
        }
        LocalFree(arguments);
    }
    return name;
}

/// Reads the 32-bit field at `offset` in `snapshot`'s context block.
std::uint32_t contextValue(const LinkSnapshot& snapshot, std::size_t offset) {
    std::uint32_t value = 0;
    std::memcpy(&value, snapshot.context.data() + offset, sizeof(value));
    return value;
}

/// Decodes the character and map in `snapshot`. Returns no session for invalid identity data.
std::optional<MapSession> decodeSession(const LinkSnapshot& snapshot) {
    const auto identityEnd = std::find(std::begin(snapshot.identity), std::end(snapshot.identity), L'\0');
    if (identityEnd == snapshot.identity || identityEnd == std::end(snapshot.identity))
        return std::nullopt;

    const auto identity = nlohmann::json::parse(std::begin(snapshot.identity), identityEnd, nullptr, false);
    if (!identity.is_object())
        return std::nullopt;

    const auto name = identity.find("name");
    const auto identityMap = identity.find("map_id");
    const std::uint32_t mapId = contextValue(snapshot, kMapIdOffset);
    if (name == identity.end() || !name->is_string() || name->get_ref<const std::string&>().empty() ||
        identityMap == identity.end() || !identityMap->is_number_unsigned() ||
        identityMap->get<std::uint64_t>() != mapId || mapId == 0)
        return std::nullopt;

    return MapSession{ mapId, contextValue(snapshot, kShardIdOffset),
                       contextValue(snapshot, kInstanceOffset), name->get<std::string>() };
}

} // namespace

bool MapSession::operator==(const MapSession& other) const {
    return mapId == other.mapId && shardId == other.shardId &&
           instance == other.instance && character == other.character;
}

MapContext::MapContext() : MapContext(mappingNameFromCommandLine()) {}

MapContext::MapContext(std::wstring mappingName) : m_mappingName(std::move(mappingName)) {}

MapContext::~MapContext() {
    if (m_view)
        UnmapViewOfFile(m_view);
    if (m_mapping)
        CloseHandle(m_mapping);
}

bool MapContext::open() {
    m_mapping = OpenFileMappingW(FILE_MAP_READ, FALSE, m_mappingName.c_str());
    if (!m_mapping && GetLastError() == ERROR_FILE_NOT_FOUND) {
        // A client can open an existing mapping on its next update. This view never writes data.
        m_mapping = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE,
                                       0, kMappingSize, m_mappingName.c_str());
    }
    if (!m_mapping)
        return false;

    m_view = MapViewOfFile(m_mapping, FILE_MAP_READ, 0, 0, sizeof(LinkSnapshot));
    if (!m_view) {
        CloseHandle(m_mapping);
        m_mapping = nullptr;
    }
    return m_view != nullptr;
}

std::optional<MapSession> MapContext::read(std::chrono::steady_clock::time_point now) {
    if (!m_view && !open())
        return std::nullopt;

    if (m_lastSample && now - *m_lastSample >= kTelemetryTimeout) {
        m_tick.reset();
        m_lastAdvance.reset();
    }
    m_lastSample = now;

    const auto* tickAddress = &static_cast<const volatile LinkSnapshot*>(m_view)->tick;
    LinkSnapshot snapshot{};
    bool stable = false;
    for (int attempt = 0; attempt < 3 && !stable; ++attempt) {
        const auto tickBefore = *tickAddress;
        std::memcpy(&snapshot, m_view, sizeof(snapshot));
        stable = tickBefore == snapshot.tick && snapshot.tick == *tickAddress;
    }
    if (!stable)
        return std::nullopt;

    // GW2's context length describes the shared prefix. The process ID is in its extension.
    if (snapshot.version != 2 || snapshot.contextLength < kInstanceOffset + sizeof(std::uint32_t) ||
        snapshot.contextLength > snapshot.context.size() ||
        contextValue(snapshot, kProcessIdOffset) != GetCurrentProcessId()) {
        m_tick.reset();
        m_lastAdvance.reset();
        return std::nullopt;
    }

    auto session = decodeSession(snapshot);
    if (!session) {
        m_tick.reset();
        m_lastAdvance.reset();
        return std::nullopt;
    }
    if (m_tick && *m_tick != snapshot.tick)
        m_lastAdvance = now;
    m_tick = snapshot.tick;
    if (!m_lastAdvance || now - *m_lastAdvance >= kTelemetryTimeout)
        return std::nullopt;
    return session;
}

} // namespace kx::lamplighter
