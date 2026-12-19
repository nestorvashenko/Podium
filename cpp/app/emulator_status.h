#ifndef PODIUM_APP_EMULATOR_STATUS_H
#define PODIUM_APP_EMULATOR_STATUS_H

#include <cstdint>
#include <string>

namespace podium {
namespace app {

enum class EmulatorStatusKind {
    NotReady,
    Ready,
    Booting,
    Running,
    Paused,
    Stopped,
    Error,
};

struct EmulatorStatus {
    EmulatorStatusKind kind = EmulatorStatusKind::NotReady;
    std::string detail;

    const char* label() const {
        switch (kind) {
            case EmulatorStatusKind::NotReady: return "Not ready";
            case EmulatorStatusKind::Ready: return "Ready";
            case EmulatorStatusKind::Booting: return "Booting";
            case EmulatorStatusKind::Running: return "Running";
            case EmulatorStatusKind::Paused: return "Paused";
            case EmulatorStatusKind::Stopped: return "Stopped";
            case EmulatorStatusKind::Error: return "Error";
        }
        return "Unknown";
    }

    bool is_active() const {
        return kind == EmulatorStatusKind::Booting || kind == EmulatorStatusKind::Running ||
               kind == EmulatorStatusKind::Paused;
    }
};

enum class BootStageKind { None, PreparingFilesystem, LoadingKernel, Booting, Running };

struct BootStage {
    BootStageKind kind = BootStageKind::None;
    double fraction = 0;
    bool seconds_remaining_known = false;
    double seconds_remaining = 0;
    std::string phase_label;
};

struct EmulatorLogEntry {
    uint64_t id = 0;
    std::string time;
    std::string message;
};

} // namespace app
} // namespace podium

#endif
