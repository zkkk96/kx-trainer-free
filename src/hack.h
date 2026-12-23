#pragma once

#include "constants.h"
#include "memory.h"

#include <cstddef>
#include <cstdint>

namespace kx {

namespace Config {
struct Position;
}

class Hack {
public:
    ~Hack();

    bool initialize();
    void tick();
    void restoreAll();

    void setFog(bool enabled);
    void setObjectClipping(bool enabled);
    void setFullStrafe(bool enabled);
    void setSprint(bool enabled);
    void setSuperSprint(bool enabled);
    void setInvisibility(bool enabled);
    void setWallClimb(bool enabled);
    void setClipping(bool enabled);
    void setFly(bool enabled);
    void savePosition();
    void loadPosition();

    /// Reads the live coordinates into `position`. Returns false if any coordinate is unavailable.
    bool tryReadCurrentPosition(Config::Position& position) const;

    /// Applies `position` using the existing writer. Returns false if the move cannot be completed.
    bool tryTeleportTo(const Config::Position& position);

    bool isFogEnabled() const { return m_fogEnabled; }
    bool isObjectClippingEnabled() const { return m_objectClippingEnabled; }
    bool isFullStrafeEnabled() const { return m_fullStrafeEnabled; }
    bool isSprintEnabled() const { return m_sprintEnabled; }
    bool isSuperSprintEnabled() const { return m_superSprintEnabled; }
    bool isInvisibilityEnabled() const { return m_invisibilityEnabled; }
    bool isWallClimbEnabled() const { return m_wallClimbEnabled; }
    bool isClippingEnabled() const { return m_clippingEnabled; }
    bool isFlyEnabled() const { return m_flyEnabled; }

    /// Returns the multiplier applied to normal movement speed while Sprint is enabled.
    float sprintMultiplier() const { return m_sprintMultiplier; }

    /// Clamps and stores the Sprint speed multiplier. Non-finite values are ignored.
    void setSprintMultiplier(float multiplier);

private:
    Memory m_mem;

    std::uintptr_t m_baseSlot = 0;
    std::uintptr_t m_fogAddr = 0;
    std::uintptr_t m_objectClippingAddr = 0;
    std::uintptr_t m_fullStrafeAddr = 0;

    std::uintptr_t m_xAddr = 0;
    std::uintptr_t m_yAddr = 0;
    std::uintptr_t m_zAddr = 0;
    std::uintptr_t m_zHeight1Addr = 0;
    std::uintptr_t m_zHeight2Addr = 0;
    std::uintptr_t m_gravityAddr = 0;
    std::uintptr_t m_speedAddr = 0;
    std::uintptr_t m_wallClimbAddr = 0;

    float m_xSaved = 0.f, m_ySaved = 0.f, m_zSaved = 0.f;
    float m_savedSpeed = 0.f;
    float m_sprintMultiplier = Constants::Settings::SPRINT_MULTIPLIER_DEFAULT;
    bool m_hasSavedSpeed = false;
    bool m_positionSaved = false;

    bool m_fogEnabled = false;
    bool m_objectClippingEnabled = false;
    bool m_fullStrafeEnabled = false;
    bool m_sprintEnabled = false;
    bool m_superSprintEnabled = false;
    bool m_invisibilityEnabled = false;
    bool m_wallClimbEnabled = false;
    bool m_clippingEnabled = false;
    bool m_flyEnabled = false;

    void scanBase();
    void scanFeatures();
    void fail(const char* message);
    void refreshAddresses();

    std::uintptr_t scanCodePatch(
        const char* label, const char* pattern, const char* mask, std::size_t patchOffset,
        std::uint8_t offByte, std::uint8_t onByte);
    void applyCodePatch(const char* label, std::uintptr_t addr, bool enabled,
        std::uint8_t offByte, std::uint8_t onByte) const;

    /// Returns the movement speed written to memory while Sprint is enabled.
    float sprintTargetSpeed() const;

    bool readPosition(float& x, float& y, float& z) const;
    /// Writes the three target axes. Returns false and attempts to restore any changed axes on failure.
    bool writePosition(float targetX, float targetY, float targetZ) const;
};

} // namespace kx
