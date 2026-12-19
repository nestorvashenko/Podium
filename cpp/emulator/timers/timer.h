// was S5L8930XTimer.swift
//
// The S5L8930X (A4) system timer, inside the `pmgr` block at +0x2000.
// The 64-bit free-running counter ticks at the device tree's 24 MHz
// timebase frequency; +0x08 is a one-shot countdown and +0x10 is control
// (bit 0 interrupt enable, bit 1 expired, write-one-to-clear).
// Its interrupt is VIC line 6, routed as FIQ by the kernel.
#ifndef PODIUM_EMULATOR_TIMER_H
#define PODIUM_EMULATOR_TIMER_H

#include "memory.h"

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <utility>

namespace podium::emulator {

class S5L8930XTimer : public MMIODevice {
private:
    static constexpr uint32_t kWindowOffsetInPMGR = 0x2000u;
    static constexpr uint32_t kWindowLength = 0x20u;
    static constexpr int kInterruptLine = 6;

public:
    static constexpr uint32_t window_offset_in_pmgr() { return kWindowOffsetInPMGR; }
    static constexpr uint32_t window_length() { return kWindowLength; }
    static constexpr int interrupt_line() { return kInterruptLine; }

    static constexpr uint32_t windowOffsetInPMGR = kWindowOffsetInPMGR;
    static constexpr uint32_t windowLength = kWindowLength;
    static constexpr int interruptLine = kInterruptLine;

    using CurrentTick = std::function<uint64_t()>;
    using DeadlineChanged = std::function<void()>;
    using SetInterruptLine = std::function<void(bool)>;

    S5L8930XTimer(CurrentTick current_tick,
                  DeadlineChanged deadline_changed,
                  SetInterruptLine set_interrupt_line)
        : current_tick_(std::move(current_tick)),
          deadline_changed_(std::move(deadline_changed)),
          set_interrupt_line_(std::move(set_interrupt_line)) {}

    uint32_t read_register(uint32_t offset) override;
    void write_register(uint32_t value, uint32_t offset) override;

    /// Called by the platform once time reaches the event deadline.
    void advance_to_tick(uint64_t now);

    std::optional<uint64_t> event_deadline_tick() const { return event_deadline_tick_; }

private:
    void update_interrupt_line();

    CurrentTick current_tick_;
    DeadlineChanged deadline_changed_;
    SetInterruptLine set_interrupt_line_;
    std::optional<uint64_t> event_deadline_tick_;
    bool interrupt_enabled_ = false;
    bool expired_ = false;
    std::array<uint32_t, kWindowLength / 4> unmodeled_{};
};

} // namespace podium::emulator

#endif // PODIUM_EMULATOR_TIMER_H
