// was S5L8930XWatchdog.swift
//
// The S5L8930X watchdog (device tree `wdt`, pmgr + 0x2020), as driven by
// AppleS5L8930XWatchDogTimer.  The counter does not actually run: only the
// shutdown path (reset enabled, reset count zeroed, counter zeroed) is
// modeled, so a watchdog that fires immediately does so at once.
#ifndef PODIUM_EMULATOR_WATCHDOG_H
#define PODIUM_EMULATOR_WATCHDOG_H

#include "memory.h"

#include <array>
#include <cstdint>
#include <functional>

namespace podium::emulator {

class S5L8930XWatchdog : public MMIODevice {
private:
    static constexpr uint32_t kWindowOffsetInPMGR = 0x2020u;
    static constexpr uint32_t kWindowLength = 0x10u;

public:
    static constexpr uint32_t window_offset_in_pmgr() { return kWindowOffsetInPMGR; }
    static constexpr uint32_t window_length() { return kWindowLength; }

    static constexpr uint32_t windowOffsetInPMGR = kWindowOffsetInPMGR;
    static constexpr uint32_t windowLength = kWindowLength;

    uint32_t read_register(uint32_t offset) override;
    void write_register(uint32_t value, uint32_t offset) override;

    /// Called once the watchdog resets the system.
    std::function<void()> on_reset;

private:
    std::array<uint32_t, kWindowLength / 4> registers_{};
};

} // namespace podium::emulator

#endif // PODIUM_EMULATOR_WATCHDOG_H
