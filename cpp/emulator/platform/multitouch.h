// was MultitouchN1.swift
#ifndef PODIUM_EMULATOR_PLATFORM_MULTITOUCH_H
#define PODIUM_EMULATOR_PLATFORM_MULTITOUCH_H

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "spi.h" // SPISlave

namespace podium {
namespace emulator {

/// The touchscreen controller on SPI1 (device tree `multi-touch,n18`,
/// driven by AppleMultitouchN1SPI), modeled at its SPI protocol, with its
/// interrupt ("ATN") on GPIO pin 21 (active low), chip select on GPIO pin 49
/// and reset on GPIO pin 20.
///
/// Replies are pipelined: what the controller clocks out during a frame is
/// what it loaded after the previous one — its answer, or, with nothing to
/// answer, an unsolicited announcement. The driver sends each query twice
/// and reads the second reply.
class MultitouchN1 : public SPISlave {
public:
    static constexpr int CHIP_SELECT_PIN = 49;
    static constexpr int RESET_PIN = 20;
    static constexpr uint8_t INTERFACE_VERSION = 1;
    static constexpr int MAX_PACKET_SIZE = 0x294;
    static constexpr uint8_t FAMILY_ID = 81;
    static constexpr uint8_t SENSOR_ROWS = 15;
    static constexpr uint8_t SENSOR_COLUMNS = 10;
    static constexpr uint16_t SURFACE_WIDTH = 5000;
    static constexpr uint16_t SURFACE_HEIGHT = 7500;

    // Swift-style aliases.
    static constexpr int chipSelectPin = CHIP_SELECT_PIN;
    static constexpr int resetPin = RESET_PIN;
    static constexpr uint8_t interfaceVersion = INTERFACE_VERSION;
    static constexpr int maxPacketSize = MAX_PACKET_SIZE;
    static constexpr uint8_t familyID = FAMILY_ID;
    static constexpr uint8_t sensorRows = SENSOR_ROWS;
    static constexpr uint8_t sensorColumns = SENSOR_COLUMNS;
    static constexpr uint16_t surfaceWidth = SURFACE_WIDTH;
    static constexpr uint16_t surfaceHeight = SURFACE_HEIGHT;

    enum class Phase { Began, Moved, Ended };

    MultitouchN1();

    /// Back to the bootloader, as after a reset.
    void reset();

    void chip_select_changed(bool selected) override;
    uint8_t exchange(uint8_t byte) override;

    /// A finger landing on, moving across or leaving the screen, at `x`,
    /// `y` as fractions of its width and height from the top left. `time`
    /// is the guest's clock in milliseconds.
    void touch(Phase phase, double x, double y, uint32_t time);
    /// The controller's scan: report a sample each frame while a finger is
    /// down; a lift ends with an empty frame (OutOfRange).
    void scan(uint32_t time);

    /// Reports by ID, as the firmware answers them (read-only to callers,
    /// like Swift's `private(set)`).
    const std::map<uint8_t, std::vector<uint8_t>>& reports() const { return reports_; }

    /// Drives the ATN line (true = asserted, i.e. pulled low).
    std::function<void(bool)> set_attention;
    /// Diagnostic hook: one line per transaction.
    std::function<void(const std::string&)> trace_transaction;

    /// Pads `body` to 14 bytes and appends its 16-bit little-endian sum.
    static std::vector<uint8_t> packet(const std::vector<uint8_t>& body);

private:
    enum class Mode { Bootloader, Firmware };
    struct Finger {
        double x = 0;
        double y = 0;
        double velocity_x = 0;
        double velocity_y = 0;
        uint8_t state = 0;
    };

    void emit_frame(uint32_t time);
    static std::vector<uint8_t> finger_record(const Finger& finger);
    void announce_if_idle();
    void respond(const std::vector<uint8_t>& packet);
    void respond_in_bootloader(const std::vector<uint8_t>& packet);
    void respond_in_firmware(const std::vector<uint8_t>& packet);
    void store_report(uint8_t id, const std::vector<uint8_t>& packet, int length);

    static std::map<uint8_t, std::vector<uint8_t>> initial_reports();
    static std::vector<uint8_t> repeated(const std::vector<uint8_t>& word);
    static std::vector<uint8_t> le16(int value);
    static std::vector<uint8_t> le32(uint32_t value);
    static uint32_t hbpp_address(const std::vector<uint8_t>& packet, size_t offset);
    static const std::vector<uint8_t>& status_ok();
    static const std::vector<uint8_t>& status_register_written();
    static const std::vector<uint8_t>& idle_reply();
    static const std::vector<uint8_t>& command_status();

    Mode mode_ = Mode::Bootloader;
    bool selected_ = false;
    std::vector<uint8_t> command_;
    std::vector<uint8_t> reply_;
    size_t reply_index_ = 0;
    std::vector<uint8_t> sent_this_frame_;
    std::map<uint32_t, uint32_t> bootloader_registers_;
    std::map<uint8_t, std::vector<uint8_t>> reports_;

    std::optional<Finger> finger_;
    std::vector<std::vector<uint8_t>> frames_;
    bool announcing_ = false;
    bool answer_pending_ = false;
    std::vector<uint8_t> last_packet_;
    uint8_t frame_number_ = 0;
    uint32_t last_frame_time_ = 0;
};

} // namespace emulator
} // namespace podium

#endif // PODIUM_EMULATOR_PLATFORM_MULTITOUCH_H
