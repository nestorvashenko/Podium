// was S5L8930XPowerManager.swift
#ifndef PODIUM_EMULATOR_PLATFORM_POWER_MANAGER_H
#define PODIUM_EMULATOR_PLATFORM_POWER_MANAGER_H

#include <array>
#include <cstdint>

#include "memory.h"

namespace podium {
namespace emulator {

/// The S5L8930X power manager (`pmgr`, main window at 0x3F100000, 24 KB).
/// Device power-state registers at 0x1010 + 4*index for 64 devices: the PMGR
/// driver writes a requested state into bits [3:0] and spins until bits
/// [7:4] match. Here the transition is immediate, so the actual state
/// follows every write. All other registers are plain storage.
///
/// The system timer lives at +0x2000 inside this window; its MMIORegion
/// must be placed ahead of this one on the bus so it keeps its own regs.
class S5L8930XPowerManager : public MMIODevice {
public:
    static constexpr uint32_t WINDOW_LENGTH = 0x6000;
    static constexpr uint32_t POWER_STATE_BEGIN = 0x1010;
    static constexpr uint32_t POWER_STATE_END = 0x1010 + 64 * 4;

    static constexpr uint32_t windowLength = WINDOW_LENGTH;

    uint32_t read_register(uint32_t offset) override;
    void write_register(uint32_t value, uint32_t offset) override;

private:
    std::array<uint32_t, WINDOW_LENGTH / 4> registers_{};
};

} // namespace emulator
} // namespace podium

#endif // PODIUM_EMULATOR_PLATFORM_POWER_MANAGER_H
