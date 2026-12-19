// was S5L8930XI2C.swift (I2CDevice, S5L8930XI2C, I2CRegisterFile,
// D1815PMU, CS42L59Codec)
#ifndef PODIUM_EMULATOR_PLATFORM_I2C_H
#define PODIUM_EMULATOR_PLATFORM_I2C_H

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include "memory.h"

namespace podium {
namespace emulator {

/// A device on an I2C bus, addressed by its 7-bit address. Every transfer
/// the A4's controller makes starts with one register-address byte.
class I2CDevice {
public:
    virtual ~I2CDevice() {}
    /// `count` bytes starting at `reg`, or std::nullopt to NAK.
    virtual std::optional<std::vector<uint8_t>> read(uint8_t reg, int count) = 0;
    /// Returns false to NAK.
    virtual bool write(uint8_t reg, const std::vector<uint8_t>& bytes) = 0;
};

/// One S5L8930X I2C controller (device tree `i2c0`, `i2c2`). Transfers
/// complete the moment they're started.
///
/// Register layout: +0x00 target address (7-bit), +0x10 register address,
/// +0x18 byte count, +0x20 data FIFO, +0x24 command (bit 2 start, bit 0
/// write), +0x0C status (bit 4 done, bit 5 NAK), +0x08/+0x14 config.
class S5L8930XI2C : public MMIODevice {
public:
    static constexpr uint32_t WINDOW_LENGTH = 0x1000;
    static constexpr uint32_t STATUS_DONE = 1u << 4;
    static constexpr uint32_t STATUS_NOT_ACKNOWLEDGED = 1u << 5;

    static constexpr uint32_t windowLength = WINDOW_LENGTH;
    static constexpr uint32_t statusDone = STATUS_DONE;
    static constexpr uint32_t statusNotAcknowledged = STATUS_NOT_ACKNOWLEDGED;

    explicit S5L8930XI2C(std::function<void(bool)> set_interrupt_line);

    void attach(const std::shared_ptr<I2CDevice>& device, uint8_t address);
    /// Non-owning overload for devices whose lifetime is managed elsewhere.
    void attach(I2CDevice* device, uint8_t address);
    void detach(uint8_t address);

    uint32_t read_register(uint32_t offset) override;
    void write_register(uint32_t value, uint32_t offset) override;

    /// Diagnostic hook: one line per transfer.
    std::function<void(const std::string&)> log;

private:
    void run_transfer(bool write);

    std::function<void(bool)> set_interrupt_line_;
    std::unordered_map<uint8_t, std::shared_ptr<I2CDevice>> devices_;
    std::array<uint32_t, WINDOW_LENGTH / 4> registers_{};
    std::vector<uint8_t> transmit_;
    std::vector<uint8_t> receive_;
    size_t receive_index_ = 0;
    uint32_t status_ = 0;
};

/// A plain I2C register file: reads return what was last written (or the
/// initial contents), and multi-byte transfers walk consecutive registers
/// with 8-bit wraparound.
class I2CRegisterFile : public I2CDevice {
public:
    explicit I2CRegisterFile(const std::vector<uint8_t>& initial_contents = {});

    std::optional<std::vector<uint8_t>> read(uint8_t reg, int count) override;
    bool write(uint8_t reg, const std::vector<uint8_t>& bytes) override;

    std::array<uint8_t, 256> registers{};
};

/// The Dialog D1815 PMU (device tree `i2c0/pmu`, address 0x74). Register
/// file only: no events, ADC or charger behavior.
class D1815PMU : public I2CRegisterFile {
public:
    static constexpr uint8_t ADDRESS = 0x74;
    static constexpr uint8_t address = ADDRESS;
};

/// The Cirrus CS42L59 audio codec's control port (device tree `i2c0/audio0`,
/// address 0x4A). Bit 7 of the register address asks for auto-increment and
/// isn't part of it. Register 0x38 reports "powered down" (bit 3) as soon as
/// both power-down bits of register 6 are set.
class CS42L59Codec : public I2CRegisterFile {
public:
    static constexpr uint8_t ADDRESS = 0x4A;
    static constexpr uint8_t address = ADDRESS;

    std::optional<std::vector<uint8_t>> read(uint8_t reg, int count) override;
    bool write(uint8_t reg, const std::vector<uint8_t>& bytes) override;

private:
    static constexpr uint8_t POWER_CONTROL = 0x06;
    static constexpr uint8_t POWER_DOWN = 0b11;
    static constexpr uint8_t STATUS = 0x38;
    static constexpr uint8_t POWERED_DOWN = 1u << 3;
};

} // namespace emulator
} // namespace podium

#endif // PODIUM_EMULATOR_PLATFORM_I2C_H
