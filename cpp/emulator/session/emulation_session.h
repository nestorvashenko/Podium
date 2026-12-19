#ifndef PODIUM_EMULATOR_EMULATION_SESSION_H
#define PODIUM_EMULATOR_EMULATION_SESSION_H

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "emulator/display/framebuffer_source.h"
#include "emulator/input/input_event.h"

namespace podium {
namespace emulator {

// One powered-on run of the emulated iPod touch: its own RAM, CPU and A4
// hardware, run on a dedicated thread until stopped or the guest halts.
// (was EmulationSession.swift)
class EmulationSession {
public:
    enum class State { Running, Stopped, ShutDown, Restarting, Panicked, Halted };

    struct Snapshot {
        State state = State::Running;
        uint64_t retired_instructions = 0;
        uint64_t virtual_time = 0;
        bool jit_available = false;
    };

    struct StopResult {
        State state = State::Stopped;
        bool storage_flushed = true;
        std::string detail;
    };

    using FinishCallback = std::function<void(State, const std::string&)>;

    EmulationSession(const std::vector<uint8_t>& kernel,
                     const std::vector<uint8_t>& device_tree,
                     const std::filesystem::path& root_filesystem,
                     bool persistent);
    ~EmulationSession();

    EmulationSession(const EmulationSession&) = delete;
    EmulationSession& operator=(const EmulationSession&) = delete;

    void start();
    StopResult stop();
    void send(const InputEvent& event);
    Snapshot snapshot() const;
    const FramebufferSource& display() const;
    bool has_storage_flush_failure() const;
    std::string storage_flush_error() const;

    void set_on_finish(FinishCallback callback);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

const char* state_name(EmulationSession::State state);

} // namespace emulator
} // namespace podium

#endif
