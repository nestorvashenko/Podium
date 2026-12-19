#ifndef PODIUM_APP_EMULATOR_CORE_H
#define PODIUM_APP_EMULATOR_CORE_H

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "emulator_status.h"
#include "emulator/input/input_event.h"

namespace podium {
namespace emulator {
class EmulationSession;
class FramebufferSource;
} // namespace emulator

namespace firmware {
class FirmwareLibrary;
struct ImportedFirmware;
} // namespace firmware

namespace app {

// UI-independent replacement for EmulatorCore.swift.  The SDL2 frontend
// only ever talks to this class through value snapshots; all guest work
// happens on the session's emulation thread.
class EmulatorCore {
public:
    struct Snapshot {
        EmulatorStatus status;
        BootStage boot_stage;
        double instructions_per_second = 0;
        bool jit_available = false;
        int framebuffer_width = 640;
        int framebuffer_height = 960;
        std::vector<EmulatorLogEntry> log;
        std::string active_firmware_name;
        bool storage_flush_failed = false;
    };

    EmulatorCore();
    ~EmulatorCore();

    EmulatorCore(const EmulatorCore&) = delete;
    EmulatorCore& operator=(const EmulatorCore&) = delete;

    void set_firmware_library(firmware::FirmwareLibrary* library) { library_ = library; }

    // Extracts the kernel/device tree, prepares the guest volume (on first
    // run) and starts the machine.  Returns false and fills `error` on
    // failure; success only means boot has started, not that iOS is up.
    bool power_on(const std::filesystem::path& ipsw, std::string* error = nullptr);
    void power_off();
    void retry_storage_flush();
    void send_input(const emulator::InputEvent& event);

    Snapshot snapshot() const;
    bool is_powered_on() const;

    // Copies the current guest frame (BGRA8) into `destination`.
    bool copy_frame(uint8_t* destination, size_t byte_count) const;

    // Periodic maintenance: refreshes IPS and boot progress.  The frontend
    // should call this a few times a second.
    void poll();

private:
    struct BootContext {
        std::filesystem::path ipsw;
        std::string display_name;
    };

    void append_log(const std::string& message);
    void session_finished(int state_code, const std::string& detail);
    void process_finish();
    bool lock_screen_is_up() const;

    mutable std::mutex mutex_;
    std::shared_ptr<emulator::EmulationSession> session_;
    bool finish_pending_ = false;
    int finish_state_ = 0;
    std::string finish_detail_;
    BootContext boot_context_;
    std::vector<EmulatorLogEntry> log_;
    uint64_t next_log_id_ = 1;
    EmulatorStatus status_;
    BootStage boot_stage_;
    double instructions_per_second_ = 0;
    bool jit_available_ = false;
    std::vector<std::pair<double, uint64_t>> rate_samples_;
    double boot_deadline_ = 0;
    firmware::FirmwareLibrary* library_ = nullptr;
    std::string storage_flush_error_;
};

} // namespace app
} // namespace podium

#endif
