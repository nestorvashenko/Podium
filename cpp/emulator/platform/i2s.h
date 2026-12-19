// was S5L8930XI2S.swift
#ifndef PODIUM_EMULATOR_PLATFORM_I2S_H
#define PODIUM_EMULATOR_PLATFORM_I2S_H

#include <array>
#include <cstdint>

#include "memory.h"

namespace podium {
namespace emulator {

/// The S5L8930X I2S controller as far as AppleSamsungI2S needs it with no
/// audio ever playing: registers keep what's written, except control bit 1
/// (channel-idle status), which always reads 1. The driver spins waiting for
/// that bit when stopping a channel; as plain storage it never came up and
/// starved the rest of the guest.
class S5L8930XI2S : public MMIODevice {
public:
    static constexpr uint32_t WINDOW_LENGTH = 0xC00;
    static constexpr uint32_t CONTROL_CHANNEL_IDLE = 1u << 1;

    static constexpr uint32_t windowLength = WINDOW_LENGTH;
    static constexpr uint32_t controlChannelIdle = CONTROL_CHANNEL_IDLE;

    uint32_t read_register(uint32_t offset) override;
    void write_register(uint32_t value, uint32_t offset) override;

private:
    std::array<uint32_t, WINDOW_LENGTH / 4> registers_{};
};

} // namespace emulator
} // namespace podium

#endif // PODIUM_EMULATOR_PLATFORM_I2S_H
