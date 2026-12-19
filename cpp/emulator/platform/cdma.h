// was S5L8930XCDMA.swift (DMAEndpoint, S5L8930XCDMA, AESContexts,
// peripheral DMA)
#ifndef PODIUM_EMULATOR_PLATFORM_CDMA_H
#define PODIUM_EMULATOR_PLATFORM_CDMA_H

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "memory.h"

namespace podium {
namespace emulator {

/// A peripheral FIFO a DMA channel can feed or drain, byte by byte, with
/// flow control.
class DMAEndpoint {
public:
    virtual ~DMAEndpoint() {}
    /// Bytes the endpoint can take now (memory-to-peripheral).
    virtual int dma_space() const = 0;
    virtual void dma_push(uint8_t byte) = 0;
    /// Bytes waiting (peripheral-to-memory).
    virtual int dma_available() const = 0;
    virtual uint8_t dma_pop() = 0;
};

/// The S5L8930X "CDMA" DMA engine: only its memory-to-memory path and its
/// peripheral byte-FIFO path. Both are what IOAESAccelerator and SPI use.
///
/// Global page: +0x0/+0x4 enable-set, +0x8/+0xC disable-set, +0x10/+0x14
/// read back enabled bits. Channel n sits at n << 12: CSR +0x0, DCR +0x4,
/// DAR +0x8, DBR +0xC, MAR +0x10, CAR +0x14, ERR +0x18. AES context k sits
/// at 0x800000 + (k << 12). VIC line for channel n is 0x30 + n.
class S5L8930XCDMA : public MMIODevice {
public:
    static constexpr uint32_t CHANNELS_BASE = 0x07000000;
    static constexpr uint32_t CHANNELS_LENGTH = 0x26000;
    static constexpr uint32_t AES_BASE = 0x07800000;
    static constexpr uint32_t AES_LENGTH = 0x9000;
    static constexpr int FIRST_INTERRUPT_LINE = 0x30;

    static constexpr uint32_t channelsBase = CHANNELS_BASE;
    static constexpr uint32_t channelsLength = CHANNELS_LENGTH;
    static constexpr uint32_t aesBase = AES_BASE;
    static constexpr uint32_t aesLength = AES_LENGTH;
    static constexpr int firstInterruptLine = FIRST_INTERRUPT_LINE;

    /// Stand-in for the device's fused UID key: a real UID key never leaves
    /// the hardware, and everything wrapped with it is unwrapped by this
    /// same engine, so consistency only needs a fixed stand-in.
    inline static const std::vector<uint8_t> STAND_IN_HARDWARE_KEY =
        [] { const std::string s = "Podium stand-in A4 UID key 00001"; return std::vector<uint8_t>(s.begin(), s.end()); }();
    inline static const std::vector<uint8_t>& standInHardwareKey = STAND_IN_HARDWARE_KEY;

    /// The AES filter contexts' own register window.
    class AESContexts : public MMIODevice {
    public:
        uint32_t read_register(uint32_t offset) override;
        void write_register(uint32_t value, uint32_t offset) override;

    private:
        friend class S5L8930XCDMA;
        uint32_t word(int context, uint32_t offset) const {
            const uint32_t at = (static_cast<uint32_t>(context) << 12) | offset;
            return at / 4 < registers_.size() ? registers_[at / 4] : 0u;
        }
        std::array<uint32_t, AES_LENGTH / 4> registers_{};
    };

    S5L8930XCDMA(std::function<MemoryBus&()> memory,
                 std::function<void(int line, bool asserted)> set_interrupt_line);

    /// Registers a peripheral data register (physical, without the
    /// 0x80000000 alias) a channel's DAR can name. Not owned.
    void attach(DMAEndpoint* endpoint, uint32_t data_register);

    uint32_t read_register(uint32_t offset) override;
    void write_register(uint32_t value, uint32_t offset) override;

    /// Moves bytes between running peripheral channels and their endpoints
    /// until nothing can move. Peripherals call this when FIFOs change.
    void pump_peripherals();

    AESContexts aes;

    /// Diagnostic hooks: one line per memory-to-memory transfer, and (when
    /// set) one per register access.
    std::function<void(const std::string&)> log;
    std::function<void(const std::string&)> trace_access;

    /// AES over whole 16-byte blocks, CBC or ECB, no padding. Trailing
    /// bytes are copied through unchanged; on failure the input is returned.
    static std::vector<uint8_t> aes_transform(const std::vector<uint8_t>& input,
                                               const std::vector<uint8_t>& key,
                                               const std::vector<uint8_t>& iv,
                                               bool encrypt, bool cbc);

private:
    struct Segment {
        uint32_t address = 0;
        size_t length = 0;
    };
    struct Chain {
        std::vector<Segment> segments;
        uint32_t end = 0;
        std::string commands;
    };
    struct PeripheralTransfer {
        bool to_peripheral = false;
        DMAEndpoint* endpoint = nullptr;
        std::vector<Segment> segments;
        uint32_t end = 0;
        size_t segment = 0;
        size_t offset = 0;
        size_t moved = 0;
    };

    uint32_t channel_register(int channel, uint32_t offset) const;
    void set_channel_register(int channel, uint32_t offset, uint32_t value);
    void start_if_ready(int channel);
    void finish(int channel);
    Chain walk_chain(uint32_t start);
    std::vector<Segment> segments_of_chain_at(uint32_t start);
    void transfer(int source, int sink);

    static constexpr uint32_t CSR_START = 1u << 0;
    static constexpr uint32_t CSR_ABORT = 1u << 1;
    static constexpr uint32_t CSR_PAUSE = 1u << 2;
    static constexpr uint32_t CSR_PAUSED = 1u << 21;
    static constexpr uint32_t CSR_INTERRUPT_ENABLE = 1u << 3;
    static constexpr uint32_t CSR_MEMORY_TO_MEMORY = 1u << 7;
    static constexpr uint32_t CSR_STATE_MASK = 3u << 16;
    static constexpr uint32_t CSR_STATE_RUNNING = 1u << 16;
    static constexpr uint32_t CSR_ERROR = 1u << 18;
    static constexpr uint32_t CSR_DONE = 1u << 19;
    static constexpr uint32_t CSR_WRITE_ONE_TO_CLEAR = 7u << 18;

    std::function<MemoryBus&()> memory_;
    std::function<void(int, bool)> set_interrupt_line_;
    std::array<uint32_t, CHANNELS_LENGTH / 4> registers_{};
    std::array<uint32_t, 2> enabled_channels_{};
    std::map<uint32_t, DMAEndpoint*> endpoints_;
    std::map<int, PeripheralTransfer> peripheral_transfers_;
    bool pumping_ = false;
};

} // namespace emulator
} // namespace podium

#endif // PODIUM_EMULATOR_PLATFORM_CDMA_H
