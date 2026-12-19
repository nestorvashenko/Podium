// was S5L8930XIOP.swift
#include "iop.h"

namespace podium {
namespace emulator {

uint32_t S5L8930XIOP::read_register(uint32_t offset) {
    uint32_t value = offset / 4 < registers_.size() ? registers_[offset / 4] : 0u;
    if (offset != CONTROL_REGISTER) return value;
    return (value & ~STOPPED_STATUS) | (stopped_ ? STOPPED_STATUS : 0u);
}

void S5L8930XIOP::write_register(uint32_t value, uint32_t offset) {
    if (offset / 4 >= registers_.size()) return;
    registers_[offset / 4] = value;
    if (offset != CONTROL_REGISTER) return;
    if (value & STOP_REQUEST) stopped_ = true;
    else if (value & RUN_REQUEST) stopped_ = false;
}

} // namespace emulator
} // namespace podium
