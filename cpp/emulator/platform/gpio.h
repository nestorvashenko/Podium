// was S5L8930XGPIO.swift
#ifndef PODIUM_EMULATOR_PLATFORM_GPIO_H
#define PODIUM_EMULATOR_PLATFORM_GPIO_H

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <utility>
#include <vector>

#include "memory.h"

namespace podium {
namespace emulator {

/// The S5L8930X GPIO block and its interrupt controller (device tree
/// `gpio`, physical 0x3FA00000, interrupt 0x74).
///
/// Ported behaviour:
///  - +0x000 + 4*pin: pin configuration. Bit 0 is the level, bits 3:1 the
///    interrupt mode (0x4/0x6 level high/low, 0x8/0xA rising/falling edge,
///    0xC either edge).
///  - +0x800 / +0x840: interrupt disable/enable, one bit per pin.
///  - +0x880: latched status (write one to clear); +0xC00: pending blocks.
///
/// Only the five externally driven pins (buttons and the touch controller's
/// interrupt) can raise interrupts; all other pins are plain storage.
class S5L8930XGPIO : public MMIODevice {
public:
    static constexpr uint32_t WINDOW_LENGTH = 0x1000;
    static constexpr int PIN_COUNT = 192;
    static constexpr int BLOCK_COUNT = PIN_COUNT / 32;
    static constexpr uint32_t DISABLE_BASE = 0x800;
    static constexpr uint32_t ENABLE_BASE = 0x840;
    static constexpr uint32_t STATUS_BASE = 0x880;
    static constexpr uint32_t PENDING = 0xC00;

    // Swift-style aliases, kept so callers can use either spelling.
    static constexpr uint32_t windowLength = WINDOW_LENGTH;
    static constexpr int pinCount = PIN_COUNT;
    static constexpr int blockCount = BLOCK_COUNT;
    static constexpr uint32_t disableBase = DISABLE_BASE;
    static constexpr uint32_t enableBase = ENABLE_BASE;
    static constexpr uint32_t statusBase = STATUS_BASE;
    static constexpr uint32_t pending = PENDING;

    struct Pin {
        static constexpr int MENU = 0;
        static constexpr int HOLD = 1;
        static constexpr int VOLUME_UP = 2;
        static constexpr int VOLUME_DOWN = 3;
        static constexpr int TOUCH_INTERRUPT = 21;

        static constexpr int menu = MENU;
        static constexpr int hold = HOLD;
        static constexpr int volumeUp = VOLUME_UP;
        static constexpr int volumeDown = VOLUME_DOWN;
        static constexpr int touchInterrupt = TOUCH_INTERRUPT;
    };

    explicit S5L8930XGPIO(std::function<void(bool)> set_interrupt_line);

    /// Drives an input pin, raising its interrupt if its mode says so.
    void set_input_level(bool level, int pin);
    bool level_of_pin(int pin) const;

    uint32_t read_register(uint32_t offset) override;
    void write_register(uint32_t value, uint32_t offset) override;

    /// Called when software changes an undriven pin's level (an output,
    /// such as a chip select).
    std::function<void(int pin, bool level)> on_output_changed;

private:
    void reassert_level_interrupt(int pin);
    uint32_t pending_blocks() const;
    void update_interrupt_line();

    uint32_t register_at(size_t index) const { return index < registers_.size() ? registers_[index] : 0u; }

    std::array<uint32_t, WINDOW_LENGTH / 4> registers_{};
    std::array<uint32_t, BLOCK_COUNT> enabled_{};
    std::array<uint32_t, BLOCK_COUNT> status_{};
    std::map<int, bool> input_levels_;
    std::function<void(bool)> set_interrupt_line_;
};

} // namespace emulator
} // namespace podium

#endif // PODIUM_EMULATOR_PLATFORM_GPIO_H
