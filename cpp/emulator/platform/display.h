// was S5L8930XDisplay.swift, S5L8930XDSIM.swift
//
// The LCD's display pipe (clcd reg index 0, 0x89000000, interrupt 0x2a),
// the CLCD block itself (clcd reg index 1, 0x89200000, interrupt 0x29), and
// the Samsung MIPI DSI master (mipi-dsim, 0x89500000) that drives the panel.
// All are MMIO devices: the pipe handles interrupt status and the command
// FIFO the kernel uses for layer swaps, the CLCD reports vsync/panel state,
// and the DSIM synthesizes the status bits and immediate read replies that
// let Apple's drivers get through their power-up sequences.
#ifndef PODIUM_EMULATOR_DISPLAY_H
#define PODIUM_EMULATOR_DISPLAY_H

#include "memory.h"

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace podium::emulator {

//=============================================================================
// S5L8930XDisplayPipe  (was S5L8930XDisplayPipe.swift)
//=============================================================================

class S5L8930XDisplayPipe : public MMIODevice {
private:
    static constexpr uint32_t kWindowLength = 0x7000u;
    static constexpr uint32_t kInterruptEnable = 0x1028u;
    static constexpr uint32_t kInterruptStatus = 0x102Cu;
    static constexpr uint32_t kCommandFIFO = 0x103Cu;
    static constexpr uint32_t kCompletedCommandID = 0x1048u;
    static constexpr uint32_t kVblank = 1u << 0;
    static constexpr uint32_t kCommandDone = 1u << 8;

public:
    static constexpr uint32_t window_length() { return kWindowLength; }
    static constexpr uint32_t interrupt_enable() { return kInterruptEnable; }
    static constexpr uint32_t interrupt_status() { return kInterruptStatus; }
    static constexpr uint32_t command_fifo() { return kCommandFIFO; }
    static constexpr uint32_t completed_command_id() { return kCompletedCommandID; }
    static constexpr uint32_t vblank() { return kVblank; }
    static constexpr uint32_t command_done() { return kCommandDone; }

    static constexpr uint32_t windowLength = kWindowLength;
    static constexpr uint32_t interruptEnable = kInterruptEnable;
    static constexpr uint32_t interruptStatus = kInterruptStatus;
    static constexpr uint32_t commandFIFO = kCommandFIFO;
    static constexpr uint32_t completedCommandID = kCompletedCommandID;
    static constexpr uint32_t vblankBit = kVblank;
    static constexpr uint32_t commandDone = kCommandDone;

    using SetInterruptLine = std::function<void(bool)>;
    explicit S5L8930XDisplayPipe(SetInterruptLine set_interrupt_line)
        : set_interrupt_line_(std::move(set_interrupt_line)) {}

    uint32_t read_register(uint32_t offset) override;
    void write_register(uint32_t value, uint32_t offset) override;

    /// End of a frame: commands written since the last one take effect.
    void frame_ended();

    /// Frames the guest has put on screen so far.
    int swap_count() const { return swap_count_; }

    /// Diagnostic hook: one line per register write.
    std::function<void(const std::string&)> trace_write;

private:
    struct Command {
        uint32_t id = 0;
        int remaining = 0;
        std::vector<uint32_t> words;
    };
    struct PendingCommand {
        uint32_t id = 0;
        std::vector<uint32_t> words;
    };

    void store(uint32_t value, uint32_t offset);
    void receive_command_word(uint32_t word);
    void apply(const std::vector<uint32_t>& words);
    void update_interrupt_line();

    SetInterruptLine set_interrupt_line_;
    std::array<uint32_t, kWindowLength / 4> registers_{};
    std::optional<Command> command_;
    std::vector<PendingCommand> pending_commands_;
    int swap_count_ = 0;
};

using DisplayPipe = S5L8930XDisplayPipe;

//=============================================================================
// S5L8930XCLCD  (was S5L8930XCLCD.swift)
//=============================================================================

class S5L8930XCLCD : public MMIODevice {
private:
    static constexpr uint32_t kWindowLength = 0x1000u;
    static constexpr uint32_t kInterruptStatus = 0x68u;
    static constexpr uint32_t kVsync = 1u << 2;
    static constexpr uint32_t kReset = 0x00u;
    static constexpr uint32_t kSoftReset = 1u << 8;
    static constexpr uint32_t kControl = 0x50u;
    static constexpr uint32_t kEnabled = 1u << 0;
    static constexpr uint32_t kStopped = 1u << 1;

public:
    static constexpr uint32_t window_length() { return kWindowLength; }
    static constexpr uint32_t interrupt_status() { return kInterruptStatus; }
    static constexpr uint32_t vsync() { return kVsync; }
    static constexpr uint32_t reset() { return kReset; }
    static constexpr uint32_t soft_reset() { return kSoftReset; }
    static constexpr uint32_t control() { return kControl; }
    static constexpr uint32_t enabled() { return kEnabled; }
    static constexpr uint32_t stopped() { return kStopped; }

    static constexpr uint32_t windowLength = kWindowLength;
    static constexpr uint32_t interruptStatus = kInterruptStatus;
    static constexpr uint32_t vsyncBit = kVsync;
    static constexpr uint32_t resetRegister = kReset;
    static constexpr uint32_t softReset = kSoftReset;
    static constexpr uint32_t controlRegister = kControl;
    static constexpr uint32_t enabledBit = kEnabled;
    static constexpr uint32_t stoppedBit = kStopped;

    using SetInterruptLine = std::function<void(bool)>;
    explicit S5L8930XCLCD(SetInterruptLine set_interrupt_line)
        : set_interrupt_line_(std::move(set_interrupt_line)) {}

    uint32_t read_register(uint32_t offset) override;
    void write_register(uint32_t value, uint32_t offset) override;

    /// The end of a frame.
    void frame_ended();

private:
    void update_interrupt_line();

    SetInterruptLine set_interrupt_line_;
    std::array<uint32_t, kWindowLength / 4> registers_{};
};

using CLCD = S5L8930XCLCD;

//=============================================================================
// S5L8930XDSIM  (was S5L8930XDSIM.swift)
//=============================================================================

class S5L8930XDSIM : public MMIODevice {
private:
    static constexpr uint32_t kWindowLength = 0x1000u;

    static constexpr uint32_t kStatus = 0x00u;
    static constexpr uint32_t kClockControl = 0x08u;
    static constexpr uint32_t kEscapeMode = 0x14u;
    static constexpr uint32_t kInterruptSource = 0x2Cu;
    static constexpr uint32_t kPacketHeader = 0x34u;
    static constexpr uint32_t kReadFIFO = 0x3Cu;
    static constexpr uint32_t kFifoControl = 0x44u;

    static constexpr uint32_t kPllStable = 1u << 31;
    static constexpr uint32_t kResetDone = 1u << 20;
    static constexpr uint32_t kHighSpeedClockReady = 1u << 10;
    static constexpr uint32_t kClockLaneULPS = 1u << 9;
    static constexpr uint32_t kClockLaneStop = 1u << 8;
    static constexpr uint32_t kDataLanesULPS = 0xFu << 4;
    static constexpr uint32_t kDataLanesStop = 0xFu;
    static constexpr uint32_t kReadDataDone = 1u << 18;
    static constexpr uint32_t kReadFIFOEmpty = 1u << 24;

public:
    static constexpr uint32_t window_length() { return kWindowLength; }

    static constexpr uint32_t status() { return kStatus; }
    static constexpr uint32_t clock_control() { return kClockControl; }
    static constexpr uint32_t escape_mode() { return kEscapeMode; }
    static constexpr uint32_t interrupt_source() { return kInterruptSource; }
    static constexpr uint32_t packet_header() { return kPacketHeader; }
    static constexpr uint32_t read_fifo() { return kReadFIFO; }
    static constexpr uint32_t fifo_control() { return kFifoControl; }

    static constexpr uint32_t pll_stable() { return kPllStable; }
    static constexpr uint32_t reset_done() { return kResetDone; }
    static constexpr uint32_t high_speed_clock_ready() { return kHighSpeedClockReady; }
    static constexpr uint32_t clock_lane_ulps() { return kClockLaneULPS; }
    static constexpr uint32_t clock_lane_stop() { return kClockLaneStop; }
    static constexpr uint32_t data_lanes_ulps() { return kDataLanesULPS; }
    static constexpr uint32_t data_lanes_stop() { return kDataLanesStop; }
    static constexpr uint32_t read_data_done() { return kReadDataDone; }
    static constexpr uint32_t read_fifo_empty() { return kReadFIFOEmpty; }

    static constexpr uint32_t windowLength = kWindowLength;
    static constexpr uint32_t statusRegister = kStatus;
    static constexpr uint32_t clockControl = kClockControl;
    static constexpr uint32_t escapeMode = kEscapeMode;
    static constexpr uint32_t interruptSource = kInterruptSource;
    static constexpr uint32_t packetHeader = kPacketHeader;
    static constexpr uint32_t readFIFO = kReadFIFO;
    static constexpr uint32_t fifoControl = kFifoControl;
    static constexpr uint32_t pllStable = kPllStable;
    static constexpr uint32_t resetDone = kResetDone;
    static constexpr uint32_t highSpeedClockReady = kHighSpeedClockReady;
    static constexpr uint32_t clockLaneULPS = kClockLaneULPS;
    static constexpr uint32_t clockLaneStop = kClockLaneStop;
    static constexpr uint32_t dataLanesULPS = kDataLanesULPS;
    static constexpr uint32_t dataLanesStop = kDataLanesStop;
    static constexpr uint32_t readDataDone = kReadDataDone;
    static constexpr uint32_t readFIFOEmpty = kReadFIFOEmpty;

    using Panel = std::function<std::vector<uint32_t>(uint8_t data_type,
                                                     uint8_t data0,
                                                     uint8_t data1)>;

    S5L8930XDSIM();

    uint32_t read_register(uint32_t offset) override;
    void write_register(uint32_t value, uint32_t offset) override;

    /// Answers a read request packet: its data type and two parameter bytes
    /// map to the response words the panel sends back.
    Panel panel;

    /// Diagnostic hook: one line per packet sent.
    std::function<void(const std::string&)> trace_packet;

    /// Generic reads with 0, 1 or 2 parameters, and the DCS read.
    static bool is_read_request(uint8_t data_type) {
        return data_type == 0x04 || data_type == 0x14
            || data_type == 0x24 || data_type == 0x06;
    }

    /// A panel that answers every read with a one-byte zero.
    static std::vector<uint32_t> silent_panel(uint8_t data_type,
                                              uint8_t data0, uint8_t data1);

private:
    uint32_t computed_status() const;
    void send(uint32_t header);

    std::array<uint32_t, kWindowLength / 4> registers_{};
    std::vector<uint32_t> read_response_;
};

using DSIM = S5L8930XDSIM;

} // namespace podium::emulator

#endif // PODIUM_EMULATOR_DISPLAY_H
