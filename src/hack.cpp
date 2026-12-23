#include "hack.h"
#include "config.h"
#include "constants.h"
#include "internal/app.h"
#include "log.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <thread>

namespace kx {
namespace {

namespace C = Constants;
namespace P = Constants::Patterns;
namespace S = Constants::Settings;

template <std::size_t N>
std::uintptr_t resolve(const Memory& mem, std::uintptr_t base, const std::array<unsigned, N>& chain) {
    return mem.ResolvePointerChain(base, chain);
}

template <typename Fn>
void setFlag(bool& flag, bool enabled, Fn&& onDisable) {
    if (flag == enabled)
        return;
    flag = enabled;
    if (!enabled)
        onDisable();
}

void sleepInterruptible(int totalMs) {
    constexpr int kSliceMs = 50;
    for (int elapsed = 0; elapsed < totalMs && !App_IsStopping(); elapsed += kSliceMs)
        std::this_thread::sleep_for(std::chrono::milliseconds(kSliceMs));
}

} // namespace

Hack::~Hack() {
    restoreAll();
}

void Hack::fail(const char* message) {
    Log::add(std::string("错误： ") + message);
    throw std::runtime_error(message);
}

std::uintptr_t Hack::scanCodePatch(
    const char* label,
    const char* pattern,
    const char* mask,
    std::size_t patchOffset,
    std::uint8_t offByte,
    std::uint8_t onByte) {
    const std::uintptr_t hit = m_mem.ScanCodeUnique(pattern, mask);
    if (!hit)
        fail((std::string("未找到唯一的") + label + "特征。").c_str());

    const std::uintptr_t addr = hit + patchOffset;
    std::uint8_t live = 0;
    if (!m_mem.Read(addr, live) || (live != offByte && live != onByte))
        fail((std::string("字节不符合预期：") + label + "修改位置。").c_str());

    return addr;
}

void Hack::applyCodePatch(
    const char* label,
    std::uintptr_t addr,
    bool enabled,
    std::uint8_t offByte,
    std::uint8_t onByte) const {
    if (!addr)
        return;

    const std::uint8_t from = enabled ? offByte : onByte;
    const std::uint8_t to = enabled ? onByte : offByte;
    if (!m_mem.SwapByte(addr, from, to)) {
        Log::add(std::string("警告： 未能") + (enabled ? "应用" : "还原") +
                 label + "设置。");
    }
}

bool Hack::initialize() {
    Log::add("提示： 正在初始化 KX Trainer…");
    try {
        setSprintMultiplier(Config::sprintMultiplier());
        scanBase();
        scanFeatures();

        if (Config::hasSavedPosition()) {
            const Config::Position pos = Config::savedPosition();
            if (std::isfinite(pos.x) && std::isfinite(pos.y) && std::isfinite(pos.z)) {
                m_xSaved = pos.x;
                m_ySaved = pos.y;
                m_zSaved = pos.z;
                m_positionSaved = true;
            }
        }

        Log::add("提示： 初始化成功。");
        return true;
    } catch (const std::exception& e) {
        Log::add(std::string("错误： 初始化失败：") + e.what());
        return false;
    }
}

void Hack::scanBase() {
    Log::add("提示： 正在查找基址…");
    m_baseSlot = 0;

    std::uintptr_t slot = 0;
    for (int attempt = 1; attempt <= C::Scan::MAX_BASE_SCAN_ATTEMPTS && slot == 0 && !App_IsStopping(); ++attempt) {
        Log::add("提示： 正在查找基址特征 (尝试 " + std::to_string(attempt) + "/" +
                 std::to_string(C::Scan::MAX_BASE_SCAN_ATTEMPTS) + ")");

        const std::uintptr_t match = m_mem.ScanMainModule(P::BASE, P::BASE_MASK);
        if (match > C::Scan::POINTER_LOCATION_OFFSET) {
            slot = match - C::Scan::POINTER_LOCATION_OFFSET;
            Log::add("提示： 已匹配特征，指针地址为 " + to_hex(slot));
            break;
        }

        if (attempt < C::Scan::MAX_BASE_SCAN_ATTEMPTS)
            sleepInterruptible(C::Scan::BASE_SCAN_RETRY_DELAY_MS);
    }

    if (slot == 0)
        fail("已达到重试上限，仍未找到基址特征。");

    m_baseSlot = slot;

    std::uintptr_t value = 0;
    if (m_mem.Read(slot, value) && value > C::Scan::BASE_ADDRESS_MIN_VALUE) {
        Log::add("提示： 角色指针已就绪，地址为 " + to_hex(slot) + " (值为 " + to_hex(value) + ")");
    } else {
        Log::add("警告： 角色信息尚未就绪，请进入游戏地图后再使用移动功能。");
    }
}

void Hack::scanFeatures() {
    Log::add("提示： 正在查找功能特征…");
    m_fogAddr = scanCodePatch("Fog", P::FOG, P::FOG_MASK, 0x3, S::NO_FOG_OFF, S::NO_FOG_ON);
    m_objectClippingAddr = scanCodePatch(
        "穿过物体", P::OBJECT_CLIPPING, P::OBJECT_CLIPPING_MASK, 0x0,
        S::OBJECT_CLIPPING_OFF, S::OBJECT_CLIPPING_ON);
    m_fullStrafeAddr = scanCodePatch(
        "全速横移", P::FULL_STRAFE, P::FULL_STRAFE_MASK, 0x2,
        S::FULL_STRAFE_OFF, S::FULL_STRAFE_ON);
    Log::add("提示： 已找到功能特征。");
}

void Hack::refreshAddresses() {
    if (m_baseSlot == 0) {
        m_xAddr = m_yAddr = m_zAddr = 0;
        m_zHeight1Addr = m_zHeight2Addr = 0;
        m_gravityAddr = m_speedAddr = m_wallClimbAddr = 0;
        return;
    }

    m_xAddr = resolve(m_mem, m_baseSlot, C::Chains::X);
    m_yAddr = resolve(m_mem, m_baseSlot, C::Chains::Y);
    m_zAddr = resolve(m_mem, m_baseSlot, C::Chains::Z);
    m_zHeight1Addr = resolve(m_mem, m_baseSlot, C::Chains::ZHeight1);
    m_zHeight2Addr = resolve(m_mem, m_baseSlot, C::Chains::ZHeight2);
    m_gravityAddr = resolve(m_mem, m_baseSlot, C::Chains::Gravity);
    m_speedAddr = resolve(m_mem, m_baseSlot, C::Chains::Speed);
    m_wallClimbAddr = resolve(m_mem, m_baseSlot, C::Chains::WallClimb);
}

void Hack::tick() {
    refreshAddresses();

    if (m_invisibilityEnabled && m_zHeight1Addr)
        m_mem.WriteFloatIfChanged(m_zHeight1Addr, S::INVISIBILITY_ON);
    if (m_wallClimbEnabled && m_wallClimbAddr)
        m_mem.WriteFloatIfChanged(m_wallClimbAddr, S::WALLCLIMB_SPEED);
    if (m_clippingEnabled && m_zHeight2Addr)
        m_mem.WriteFloatIfChanged(m_zHeight2Addr, S::CLIPPING_ON);
    if (m_flyEnabled && m_gravityAddr)
        m_mem.WriteFloatIfChanged(m_gravityAddr, S::FLY_SPEED);
    if (m_superSprintEnabled && m_speedAddr)
        m_mem.WriteFloatIfChanged(m_speedAddr, S::SUPER_SPRINT_SPEED);
    else if (m_sprintEnabled && m_speedAddr)
        m_mem.WriteFloatIfChanged(m_speedAddr, sprintTargetSpeed());
}

float Hack::sprintTargetSpeed() const {
    return S::NORMAL_SPEED * m_sprintMultiplier;
}

void Hack::setSprintMultiplier(float multiplier) {
    if (!std::isfinite(multiplier))
        return;

    const float clamped = std::clamp(multiplier, S::SPRINT_MULTIPLIER_MIN, S::SPRINT_MULTIPLIER_MAX);
    if (clamped == m_sprintMultiplier)
        return;

    m_sprintMultiplier = clamped;
    if (m_sprintEnabled && !m_superSprintEnabled && m_speedAddr)
        m_mem.Write(m_speedAddr, sprintTargetSpeed());
}

void Hack::restoreAll() {
    refreshAddresses();
    setFog(false);
    setObjectClipping(false);
    setFullStrafe(false);
    setFly(false);
    setSuperSprint(false);
    setSprint(false);
    setWallClimb(false);
    setClipping(false);
    setInvisibility(false);
}

void Hack::setFog(bool enabled) {
    if (m_fogEnabled == enabled)
        return;
    m_fogEnabled = enabled;
    applyCodePatch("Fog", m_fogAddr, enabled, S::NO_FOG_OFF, S::NO_FOG_ON);
}

void Hack::setObjectClipping(bool enabled) {
    if (m_objectClippingEnabled == enabled)
        return;
    m_objectClippingEnabled = enabled;
    applyCodePatch("穿过物体", m_objectClippingAddr, enabled, S::OBJECT_CLIPPING_OFF, S::OBJECT_CLIPPING_ON);
}

void Hack::setFullStrafe(bool enabled) {
    if (m_fullStrafeEnabled == enabled)
        return;
    m_fullStrafeEnabled = enabled;
    applyCodePatch("全速横移", m_fullStrafeAddr, enabled, S::FULL_STRAFE_OFF, S::FULL_STRAFE_ON);
}

void Hack::setSprint(bool enabled) {
    setFlag(m_sprintEnabled, enabled, [&] {
        if (m_speedAddr && !m_superSprintEnabled)
            m_mem.Write(m_speedAddr, S::NORMAL_SPEED);
    });
}

void Hack::setSuperSprint(bool enabled) {
    if (m_superSprintEnabled == enabled)
        return;

    if (enabled) {
        m_hasSavedSpeed = false;
        if (m_speedAddr && !m_sprintEnabled) {
            float speed = 0.f;
            if (m_mem.Read(m_speedAddr, speed) && std::isfinite(speed) &&
                speed >= S::NORMAL_SPEED - 0.1f && speed < S::SUPER_SPRINT_SPEED - 0.1f) {
                m_savedSpeed = speed;
                m_hasSavedSpeed = true;
            }
        }
    }

    m_superSprintEnabled = enabled;

    if (!enabled) {
        if (m_speedAddr) {
            const float restore = m_hasSavedSpeed ? m_savedSpeed : S::NORMAL_SPEED;
            m_mem.Write(m_speedAddr, m_sprintEnabled ? sprintTargetSpeed() : restore);
        }
        m_hasSavedSpeed = false;
    }
}

void Hack::setInvisibility(bool enabled) {
    if (m_invisibilityEnabled == enabled)
        return;
    m_invisibilityEnabled = enabled;

    if (enabled || !m_zHeight1Addr)
        return;

    float live = 0.f;
    const bool sunk = m_mem.Read(m_zHeight1Addr, live) && std::isfinite(live) &&
                      live > S::INVISIBILITY_OFF + 0.05f;
    m_mem.Write(m_zHeight1Addr, S::INVISIBILITY_OFF);

    if (sunk && m_yAddr) {
        float y = 0.f;
        if (m_mem.Read(m_yAddr, y) && std::isfinite(y))
            m_mem.Write(m_yAddr, y + 3.f);
    }
}

void Hack::setWallClimb(bool enabled) {
    setFlag(m_wallClimbEnabled, enabled, [&] {
        if (m_wallClimbAddr)
            m_mem.Write(m_wallClimbAddr, S::WALLCLIMB_NORMAL_SPEED);
    });
}

void Hack::setClipping(bool enabled) {
    setFlag(m_clippingEnabled, enabled, [&] {
        if (m_zHeight2Addr)
            m_mem.Write(m_zHeight2Addr, S::CLIPPING_OFF);
    });
}

void Hack::setFly(bool enabled) {
    setFlag(m_flyEnabled, enabled, [&] {
        if (m_gravityAddr)
            m_mem.Write(m_gravityAddr, S::FLY_NORMAL_SPEED);
    });
}

bool Hack::readPosition(float& x, float& y, float& z) const {
    if (!m_xAddr || !m_yAddr || !m_zAddr)
        return false;
    return m_mem.Read(m_xAddr, x) && m_mem.Read(m_yAddr, y) && m_mem.Read(m_zAddr, z) &&
           std::isfinite(x) && std::isfinite(y) && std::isfinite(z);
}

bool Hack::tryReadCurrentPosition(Config::Position& position) const {
    Config::Position current;
    if (!readPosition(current.x, current.y, current.z))
        return false;
    position = current;
    return true;
}

bool Hack::writePosition(float targetX, float targetY, float targetZ) const {
    Config::Position original;
    if (!tryReadCurrentPosition(original) || !m_mem.Write(m_xAddr, targetX))
        return false;

    const bool yWritten = m_mem.Write(m_yAddr, targetY);
    if (yWritten && m_mem.Write(m_zAddr, targetZ))
        return true;

    const bool yRestored = !yWritten || m_mem.Write(m_yAddr, original.y);
    const bool xRestored = m_mem.Write(m_xAddr, original.x);
    if (!xRestored || !yRestored)
        Log::add("警告： 位置写入失败，未能还原全部坐标。");
    return false;
}

bool Hack::tryTeleportTo(const Config::Position& position) {
    if (!std::isfinite(position.x) || !std::isfinite(position.y) || !std::isfinite(position.z))
        return false;
    refreshAddresses();
    return writePosition(position.x, position.y, position.z);
}

void Hack::savePosition() {
    refreshAddresses();
    Config::Position position;
    if (!tryReadCurrentPosition(position)) {
        Log::add("警告： 暂时无法保存位置，请先进入游戏地图。");
        return;
    }

    m_xSaved = position.x;
    m_ySaved = position.y;
    m_zSaved = position.z;
    m_positionSaved = true;
    Config::setSavedPosition(position.x, position.y, position.z);
    Config::save();
    Log::add("提示： 已保存当前位置。");
}

void Hack::loadPosition() {
    if (!m_positionSaved) {
        Log::add("警告： 尚未保存位置。");
        return;
    }

    if (!tryTeleportTo({ m_xSaved, m_ySaved, m_zSaved })) {
        Log::add("警告： 无法返回保存位置，请确认已进入地图且能获取当前位置。");
        return;
    }
    Log::add("提示： 已返回保存位置。");
}

} // namespace kx
