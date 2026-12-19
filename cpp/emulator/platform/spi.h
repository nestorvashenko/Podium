// was S5L8930XSPI.swift
#ifndef PODIUM_EMULATOR_PLATFORM_SPI_H
#define PODIUM_EMULATOR_PLATFORM_SPI_H

#include <array>
#include <cstdint>
#include <functional>
#include <string>

#include "cdma.h" // DMAEndpoint
#include "memory.h"

namespace podium {
namespace emulator {

/// A device on an SPI bus: full duplex, one byte in for one byte out,
/// framed by its chip select.
class SPISlave {
public:
    virtual ~SPISlave() {}
    virtual void chip_select_changed(bool selected) = 0;
    virtual uint8_t exchange(uint8_t byte) = 0;
};

/// The S5L8930X's Samsung SPI controller, programmed I/O path.
///
/// +0x00 control (bit 0 enable, bits 2/3 FIFO clears), +0x04 config
/// (bit 5 interrupt, bit 6 DMA, bit 7 receive, bit 8 transmit, bit 21
/// counted transfer), +0x08 status (FIFO levels), +0x10 transmit FIFO,
/// +0x20 receive FIFO, +0x34 receive count, +0x4C transmit count.
class S5L8930XSPI : public MMIODevice, public DMAEndpoint {
public:
    static constexpr uint32_t WINDOW_LENGTH = 0x1000;
    static constexpr int FIFO_DEPTH = 16;

    static constexpr uint32_t CONTROL = 0x00;
    static constexpr uint32_t CONFIG = 0x04;
    static constexpr uint32_t STATUS = 0x08;
    static constexpr uint32_t TRANSMIT_DATA = 0x10;
    static constexpr uint32_t RECEIVE_DATA = 0x20;
    static constexpr uint32_t RECEIVE_COUNT = 0x34;
    static constexpr uint32_t TRANSMIT_COUNT = 0x4C;

    static constexpr uint32_t CONFIG_INTERRUPT = 1u << 5;
    static constexpr uint32_t CONFIG_DMA = 1u << 6;
    static constexpr uint32_t CONFIG_RECEIVE = 1u << 7;
    static constexpr uint32_t CONFIG_TRANSMIT = 1u << 8;
    static constexpr uint32_t CONFIG_COUNTED = 1u << 21;

    // Swift-style aliases.
    static constexpr uint32_t windowLength = WINDOW_LENGTH;
    static constexpr int fifoDepth = FIFO_DEPTH;
    static constexpr uint32_t control = CONTROL;
    static constexpr uint32_t config = CONFIG;
    static constexpr uint32_t status = STATUS;
    static constexpr uint32_t transmitData = TRANSMIT_DATA;
    static constexpr uint32_t receiveData = RECEIVE_DATA;
    static constexpr uint32_t receiveCount = RECEIVE_COUNT;
    static constexpr uint32_t transmitCount = TRANSMIT_COUNT;
    static constexpr uint32_t configInterrupt = CONFIG_INTERRUPT;
    static constexpr uint32_t configDMA = CONFIG_DMA;
    static constexpr uint32_t configReceive = CONFIG_RECEIVE;
    static constexpr uint32_t configTransmit = CONFIG_TRANSMIT;
    static constexpr uint32_t configCounted = CONFIG_COUNTED;

    explicit S5L8930XSPI(std::function<void(bool)> set_interrupt_line);

    uint32_t read_register(uint32_t offset) override;
    void write_register(uint32_t value, uint32_t offset) override;

    // DMAEndpoint: DMA feeds the transmit FIFO and drains the receive FIFO
    // through the same flow control a CPU would use.
    int dma_space() const override { return FIFO_DEPTH - static_cast<int>(transmit_fifo_.size()); }
    void dma_push(uint8_t byte) override;
    int dma_available() const override { return static_cast<int>(receive_fifo_.size()); }
    uint8_t dma_pop() override;

    // Not owned; the platform (or test) keeps the slave alive.
    SPISlave* slave = nullptr;
    /// Diagnostic hook: every byte exchanged, as (sent, received).
    std::function<void(uint8_t, uint8_t)> trace_exchange;
    /// Called when the FIFOs change, so DMA channels can move more bytes.
    std::function<void()> dma_request;
    /// Diagnostic hook: register writes other than the data FIFO.
    std::function<void(const std::string&)> trace_write;

private:
    uint32_t config_value() const { return registers_[CONFIG / 4]; }
    bool enabled() const { return (registers_[CONTROL / 4] & 1u) != 0; }
    bool transferring() const { return enabled() && (config_value() & (CONFIG_TRANSMIT | CONFIG_DMA)) != 0; }
    bool counted() const { return (config_value() & CONFIG_COUNTED) != 0; }
    void run();
    void update_interrupt_line();

    std::array<uint32_t, WINDOW_LENGTH / 4> registers_{};
    std::vector<uint8_t> transmit_fifo_;
    std::vector<uint8_t> receive_fifo_;
    int remaining_ = 0;
    std::function<void(bool)> set_interrupt_line_;
};

} // namespace emulator
} // namespace podium

#endif // PODIUM_EMULATOR_PLATFORM_SPI_H
