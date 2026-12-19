// was S5L8930XSWI.swift
#include "swi.h"

namespace podium {
namespace emulator {

uint32_t S5L8930XSWI::read_register(uint32_t offset) {
    return offset / 4 < registers_.size() ? registers_[offset / 4] : 0u;
}

void S5L8930XSWI::write_register(uint32_t value, uint32_t offset) {
    if (offset / 4 >= registers_.size()) return;
    registers_[offset / 4] = offset == CONTROL_REGISTER ? value & ~BUSY : value;
}

} // namespace emulator
} // namespace podium
