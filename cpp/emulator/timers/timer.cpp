// was S5L8930XTimer.swift

#include "timer.h"

#include <algorithm>

namespace podium::emulator {

uint32_t S5L8930XTimer::read_register(uint32_t offset) {
    uint64_t now = current_tick_ ? current_tick_() : 0;
    switch (offset) {
        case 0x00: return static_cast<uint32_t>(now);
        case 0x04: return static_cast<uint32_t>(now >> 32);
        case 0x08: {
            if (!event_deadline_tick_ || *event_deadline_tick_ <= now) return 0;
            // Swift's UInt32(clamping:): saturate rather than truncate.
            return static_cast<uint32_t>(
                std::min<uint64_t>(*event_deadline_tick_ - now, 0xFFFFFFFFull));
        }
        case 0x10: return (interrupt_enabled_ ? 1u : 0u) | (expired_ ? 2u : 0u);
        default: {
            size_t index = offset / 4;
            return index < unmodeled_.size() ? unmodeled_[index] : 0;
        }
    }
}

void S5L8930XTimer::write_register(uint32_t value, uint32_t offset) {
    switch (offset) {
        case 0x00:
        case 0x04:
            break; // the free-running counter is read-only
        case 0x08: {
            uint64_t now = current_tick_ ? current_tick_() : 0;
            event_deadline_tick_ = now + static_cast<uint64_t>(value); // wrapping add
            if (deadline_changed_) deadline_changed_();
            break;
        }
        case 0x10:
            interrupt_enabled_ = (value & 1u) != 0;
            if ((value & 2u) != 0) expired_ = false;
            update_interrupt_line();
            break;
        default: {
            size_t index = offset / 4;
            if (index < unmodeled_.size()) unmodeled_[index] = value;
            break;
        }
    }
}

void S5L8930XTimer::advance_to_tick(uint64_t now) {
    if (!event_deadline_tick_ || now < *event_deadline_tick_) return;
    event_deadline_tick_.reset();
    expired_ = true;
    update_interrupt_line();
    if (deadline_changed_) deadline_changed_();
}

void S5L8930XTimer::update_interrupt_line() {
    if (set_interrupt_line_) set_interrupt_line_(expired_ && interrupt_enabled_);
}

} // namespace podium::emulator
