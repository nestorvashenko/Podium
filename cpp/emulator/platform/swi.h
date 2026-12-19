// was S5L8930XSWI.swift
#ifndef PODIUM_EMULATOR_PLATFORM_SWI_H
#define PODIUM_EMULATOR_PLATFORM_SWI_H

#include <array>
#include <cstdint>

#include "memory.h"

namespace podium {
namespace emulator {

/// The S5L8930X single-wire interface (`swi`, 0x3F600000), a one-wire link
/// the kernel drives backlight control through. Only the transaction
/// handshake is modeled: the driver writes the data word to +0x18, writes 1
/// to +0x14 to start, then polls bit 0 of +0x14 until the hardware clears
/// it. Here every transaction completes at once, so start/busy never reads
/// back set; all other registers are plain storage.
class S5L8930XSWI : public MMIODevice {
public:
    static constexpr uint32_t WINDOW_LENGTH = 0x1000;
    static constexpr uint32_t CONTROL_REGISTER = 0x14;

    static constexpr uint32_t windowLength = WINDOW_LENGTH;
    static constexpr uint32_t controlRegister = CONTROL_REGISTER;

    uint32_t read_register(uint32_t offset) override;
    void write_register(uint32_t value, uint32_t offset) override;

private:
    static constexpr uint32_t BUSY = 1u << 0;

    std::array<uint32_t, WINDOW_LENGTH / 4> registers_{};
};

} // namespace emulator
} // namespace podium

#endif // PODIUM_EMULATOR_PLATFORM_SWI_H
