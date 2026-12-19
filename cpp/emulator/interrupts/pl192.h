// was PL192InterruptController.swift
//
// The A4's interrupt controller: four ARM PrimeCell PL192 VICs, each with
// 32 interrupt lines, at 64 KB strides from the device tree's `vic` base
// (0x3F200000, size 0x40000).  Line N belongs to VIC N / 32, bit N % 32.
// Register behaviour follows ARM DDI 0273, including the vectored-priority
// hand-out on VICADDRESS: a read masks equal-or-lower priorities until the
// matching write (end of interrupt) pops them off the in-service stack.
//
// Outputs are OR-ed across the four VICs into the CPU's IRQ and FIQ pins;
// VICADDRESS follows the daisy chain (VIC0 first), as Apple's driver expects.
#ifndef PODIUM_EMULATOR_PL192_H
#define PODIUM_EMULATOR_PL192_H

#include "memory.h"

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <utility>
#include <vector>

namespace podium::emulator {

class PL192InterruptController : public MMIODevice {
private:
    // Raw values: a constexpr member function cannot be called inside the
    // class body before its definition is complete (e.g. in array bounds).
    static constexpr int kVicCount = 4;
    static constexpr uint32_t kVicStride = 0x10000u;
    static constexpr uint32_t kWindowLength = kVicCount * kVicStride;

public:
    static constexpr int vic_count() { return kVicCount; }
    static constexpr uint32_t vic_stride() { return kVicStride; }
    static constexpr uint32_t window_length() { return kWindowLength; }

    // Swift spelling kept as aliases for callers ported from the old code.
    static constexpr int vicCount = kVicCount;
    static constexpr uint32_t vicStride = kVicStride;
    static constexpr uint32_t windowLength = kWindowLength;

    using OutputsChanged = std::function<void(bool irq, bool fiq)>;

    explicit PL192InterruptController(OutputsChanged outputs_changed)
        : outputs_changed_(std::move(outputs_changed)) {}

    /// Assert or deassert hardware interrupt line `line` (0 ..< 128).
    void set_line(int line, bool asserted);

    uint32_t read_register(uint32_t offset) override;
    void write_register(uint32_t value, uint32_t offset) override;

private:
    struct VIC {
        uint32_t hardware_lines = 0;
        uint32_t soft_interrupts = 0;
        uint32_t int_select = 0;
        uint32_t int_enable = 0;
        uint32_t protection = 0;
        uint32_t software_priority_mask = 0xFFFFu;
        uint32_t priority_daisy = 0xFu;
        std::array<uint32_t, 32> vector_address{};
        std::array<uint32_t, 32> vector_priority{};
        /// Priorities pushed by a VICADDRESS read, popped by a write to it.
        std::vector<uint32_t> in_service;
        uint32_t last_handed_out_address = 0;

        VIC() { vector_priority.fill(0xFu); }

        uint32_t raw() const { return hardware_lines | soft_interrupts; }
        uint32_t irq_status() const { return raw() & int_enable & ~int_select; }
        uint32_t fiq_status() const { return raw() & int_enable & int_select; }

        /// Enabled IRQs that are software-unmasked and strictly higher
        /// priority than whatever is currently in service.
        uint32_t deliverable_irqs() const {
            uint32_t ceiling = in_service.empty() ? 16u : in_service.back();
            uint32_t result = 0;
            uint32_t pending = irq_status();
            while (pending != 0) {
                unsigned line = first_set(pending);
                pending &= pending - 1;
                uint32_t priority = vector_priority[line] & 0xFu;
                if (priority < ceiling && (software_priority_mask & (1u << priority)) != 0) {
                    result |= 1u << line;
                }
            }
            return result;
        }

        static unsigned first_set(uint32_t value) {
            unsigned bit = 0;
            while ((value & 1u) == 0) { value >>= 1; ++bit; }
            return bit;
        }
    };

    struct Best {
        int line;
        uint32_t priority;
    };

    uint32_t hand_out_highest_priority_irq(size_t index);
    std::optional<Best> best_deliverable(const VIC& vic) const;
    bool chain_has_deliverable(size_t index) const;
    void update_outputs();

    std::array<VIC, static_cast<size_t>(kVicCount)> vics_;
    OutputsChanged outputs_changed_;
};

} // namespace podium::emulator

#endif // PODIUM_EMULATOR_PL192_H
