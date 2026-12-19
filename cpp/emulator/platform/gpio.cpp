// was S5L8930XGPIO.swift
#include "gpio.h"

namespace podium {
namespace emulator {

S5L8930XGPIO::S5L8930XGPIO(std::function<void(bool)> set_interrupt_line)
    : set_interrupt_line_(std::move(set_interrupt_line)) {
    // Buttons pull their pins low while pressed; the touch controller's
    // interrupt line idles high.
    for (int pin : {Pin::MENU, Pin::HOLD, Pin::VOLUME_UP, Pin::VOLUME_DOWN, Pin::TOUCH_INTERRUPT}) {
        input_levels_[pin] = true;
    }
}

void S5L8930XGPIO::set_input_level(bool level, int pin) {
    auto it = input_levels_.find(pin);
    // Swift's nil previous level never equals a Bool, so a first drive of
    // an undriven pin always takes the mode/trigger path.
    bool has_previous = it != input_levels_.end();
    bool previous = has_previous ? it->second : false;
    input_levels_[pin] = level;
    if (has_previous && previous == level) return;

    uint32_t mode = register_at(static_cast<size_t>(pin)) & 0xE;
    bool triggered = false;
    switch (mode) {
        case 0xC: triggered = true; break;
        case 0x8: triggered = level; break;
        case 0xA: triggered = !level; break;
        case 0x4: triggered = level; break;
        case 0x6: triggered = !level; break;
        default: break;
    }
    if (triggered && pin >= 0 && pin < PIN_COUNT) {
        status_[static_cast<size_t>(pin / 32)] |= 1u << static_cast<uint32_t>(pin % 32);
    }
    update_interrupt_line();
}

bool S5L8930XGPIO::level_of_pin(int pin) const {
    auto it = input_levels_.find(pin);
    if (it != input_levels_.end()) return it->second;
    return (register_at(static_cast<size_t>(pin)) & 1u) != 0;
}

uint32_t S5L8930XGPIO::read_register(uint32_t offset) {
    if (offset < static_cast<uint32_t>(PIN_COUNT * 4)) {
        const int pin = static_cast<int>(offset / 4);
        auto it = input_levels_.find(pin);
        if (it != input_levels_.end()) {
            return (register_at(static_cast<size_t>(pin)) & ~1u) | (it->second ? 1u : 0u);
        }
        return register_at(static_cast<size_t>(pin));
    }
    if (offset >= DISABLE_BASE && offset < DISABLE_BASE + static_cast<uint32_t>(BLOCK_COUNT * 4)) {
        return enabled_[(offset - DISABLE_BASE) / 4];
    }
    if (offset >= ENABLE_BASE && offset < ENABLE_BASE + static_cast<uint32_t>(BLOCK_COUNT * 4)) {
        return enabled_[(offset - ENABLE_BASE) / 4];
    }
    if (offset >= STATUS_BASE && offset < STATUS_BASE + static_cast<uint32_t>(BLOCK_COUNT * 4)) {
        return status_[(offset - STATUS_BASE) / 4];
    }
    if (offset == PENDING) return pending_blocks();
    return register_at(offset / 4);
}

void S5L8930XGPIO::write_register(uint32_t value, uint32_t offset) {
    if (offset < static_cast<uint32_t>(PIN_COUNT * 4)) {
        const int pin = static_cast<int>(offset / 4);
        const uint32_t previous = register_at(static_cast<size_t>(pin));
        if (pin >= 0 && pin < PIN_COUNT) {
            registers_[static_cast<size_t>(pin)] = value;
        }
        reassert_level_interrupt(pin);
        auto it = input_levels_.find(pin);
        if (it == input_levels_.end() && ((previous ^ value) & 1u) != 0 && on_output_changed) {
            on_output_changed(pin, (value & 1u) != 0);
        }
    } else if (offset >= DISABLE_BASE && offset < DISABLE_BASE + static_cast<uint32_t>(BLOCK_COUNT * 4)) {
        enabled_[(offset - DISABLE_BASE) / 4] &= ~value;
    } else if (offset >= ENABLE_BASE && offset < ENABLE_BASE + static_cast<uint32_t>(BLOCK_COUNT * 4)) {
        enabled_[(offset - ENABLE_BASE) / 4] |= value;
    } else if (offset >= STATUS_BASE && offset < STATUS_BASE + static_cast<uint32_t>(BLOCK_COUNT * 4)) {
        const size_t block = (offset - STATUS_BASE) / 4;
        status_[block] &= ~value;
        for (int bit = 0; bit < 32; ++bit) {
            if (value & (1u << static_cast<uint32_t>(bit))) {
                reassert_level_interrupt(static_cast<int>(block * 32) + bit);
            }
        }
    } else if (offset == PENDING) {
        // Read-only.
    } else if (offset / 4 < registers_.size()) {
        registers_[offset / 4] = value;
    }
    update_interrupt_line();
}

void S5L8930XGPIO::reassert_level_interrupt(int pin) {
    auto it = input_levels_.find(pin);
    if (it == input_levels_.end()) return;
    const uint32_t mode = register_at(static_cast<size_t>(pin)) & 0xE;
    if ((mode == 0x4 && it->second) || (mode == 0x6 && !it->second)) {
        if (pin >= 0 && pin < PIN_COUNT) {
            status_[static_cast<size_t>(pin / 32)] |= 1u << static_cast<uint32_t>(pin % 32);
        }
    }
}

uint32_t S5L8930XGPIO::pending_blocks() const {
    uint32_t bits = 0;
    for (int block = 0; block < BLOCK_COUNT; ++block) {
        if ((status_[static_cast<size_t>(block)] & enabled_[static_cast<size_t>(block)]) != 0) {
            bits |= 1u << static_cast<uint32_t>(block);
        }
    }
    return bits;
}

void S5L8930XGPIO::update_interrupt_line() {
    if (set_interrupt_line_) set_interrupt_line_(pending_blocks() != 0);
}

} // namespace emulator
} // namespace podium
