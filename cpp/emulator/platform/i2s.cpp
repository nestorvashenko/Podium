// was S5L8930XI2S.swift
#include "i2s.h"

namespace podium {
namespace emulator {

uint32_t S5L8930XI2S::read_register(uint32_t offset) {
    uint32_t value = offset / 4 < registers_.size() ? registers_[offset / 4] : 0u;
    return offset == 0 ? value | CONTROL_CHANNEL_IDLE : value;
}

void S5L8930XI2S::write_register(uint32_t value, uint32_t offset) {
    if (offset / 4 < registers_.size()) registers_[offset / 4] = value;
}

} // namespace emulator
} // namespace podium
