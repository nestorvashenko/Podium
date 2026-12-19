// was S5L8930XWatchdog.swift

#include "watchdog.h"

namespace podium::emulator {

uint32_t S5L8930XWatchdog::read_register(uint32_t offset) {
    size_t index = offset / 4;
    return index < registers_.size() ? registers_[index] : 0;
}

void S5L8930XWatchdog::write_register(uint32_t value, uint32_t offset) {
    size_t index = offset / 4;
    if (index >= registers_.size()) return;
    // Bit 1 of control is the interrupt acknowledge, always read as zero.
    registers_[index] = (offset == 0xC) ? (value & ~2u) : value;

    bool reset_enabled = (registers_[3] & 4u) != 0;
    if (reset_enabled && registers_[0] >= registers_[1]) {
        if (on_reset) on_reset();
    }
}

} // namespace podium::emulator
