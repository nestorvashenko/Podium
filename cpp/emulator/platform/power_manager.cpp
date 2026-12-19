// was S5L8930XPowerManager.swift
#include "power_manager.h"

namespace podium {
namespace emulator {

uint32_t S5L8930XPowerManager::read_register(uint32_t offset) {
    return offset / 4 < registers_.size() ? registers_[offset / 4] : 0u;
}

void S5L8930XPowerManager::write_register(uint32_t value, uint32_t offset) {
    uint32_t stored = value;
    if (offset >= POWER_STATE_BEGIN && offset < POWER_STATE_END) {
        stored = (value & ~0xF0u) | ((value & 0xFu) << 4);
    }
    if (offset / 4 < registers_.size()) registers_[offset / 4] = stored;
}

} // namespace emulator
} // namespace podium
