// was S5L8930XIOP.swift
#ifndef PODIUM_EMULATOR_PLATFORM_IOP_H
#define PODIUM_EMULATOR_PLATFORM_IOP_H

#include <array>
#include <cstdint>

#include "memory.h"

namespace podium {
namespace emulator {

/// The S5L8930X IOP: a small ARM7 coprocessor the kernel loads firmware
/// onto (device tree `iop`, registers at child 0x06300000, physical
/// 0x86300000). Only the control handshake is modeled; the ARM7 core itself
/// isn't emulated and other registers are plain storage.
///
/// Control at +0x100: writing bit 4 stops the ARM7 (read-back then shows
/// bit 1, "stopped"); writing bit 0 sets it running and clears "stopped".
class S5L8930XIOP : public MMIODevice {
public:
    static constexpr uint32_t WINDOW_LENGTH = 0x1000;
    static constexpr uint32_t CONTROL_REGISTER = 0x100;

    static constexpr uint32_t windowLength = WINDOW_LENGTH;
    static constexpr uint32_t controlRegister = CONTROL_REGISTER;

    uint32_t read_register(uint32_t offset) override;
    void write_register(uint32_t value, uint32_t offset) override;

private:
    static constexpr uint32_t STOP_REQUEST = 1u << 4;
    static constexpr uint32_t RUN_REQUEST = 1u << 0;
    static constexpr uint32_t STOPPED_STATUS = 1u << 1;

    std::array<uint32_t, WINDOW_LENGTH / 4> registers_{};
    bool stopped_ = true;
};

} // namespace emulator
} // namespace podium

#endif // PODIUM_EMULATOR_PLATFORM_IOP_H
