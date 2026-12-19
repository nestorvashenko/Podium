#include "tui.h"

#include <chrono>
#include <filesystem>
#include <iomanip>
#include <sstream>
#include <thread>

#include "emulator_core.h"
#include "emulator/session/emulation_session.h"

namespace podium {
namespace app {

namespace {

std::string phase_text(const BootStage& stage) {
    switch (stage.kind) {
        case BootStageKind::PreparingFilesystem:
            return "Preparing filesystem: " + stage.phase_label +
                   " (" + std::to_string(static_cast<int>(stage.fraction * 100)) + "%)";
        case BootStageKind::LoadingKernel: return "Loading kernel…";
        case BootStageKind::Booting: return "Booting iOS…";
        case BootStageKind::Running: return "Lock screen up";
        case BootStageKind::None: break;
    }
    return "";
}

} // namespace

int run_tui(EmulatorCore& core, std::ostream& out,
            const std::filesystem::path& ipsw) {
    std::string last_signature;
    out << "Podium terminal UI; Ctrl+C to stop.\n";
    out.flush();
    if (!core.is_powered_on() && !ipsw.empty()) {
        std::string error;
        if (!core.power_on(ipsw, &error)) {
            out << "Power-on failed: " << error << "\n";
            out.flush();
            return 1;
        }
    }
    while (true) {
        auto snapshot = core.snapshot();
        std::ostringstream line;
        line << "\r";
        const EmulatorLogEntry* last_entry = snapshot.log.empty() ? nullptr : &snapshot.log.back();
        if (last_entry) line << "[" << last_entry->time << "] " << last_entry->message;
        line << std::string(60, ' ');
        line << " | " << snapshot.status.label();
        std::string phase = phase_text(snapshot.boot_stage);
        if (!phase.empty()) line << ": " << phase;
        line << std::flush;

        std::string signature = line.str();
        if (signature != last_signature) {
            out << line.str() << "\n";
            out.flush();
            last_signature = signature;
        }
        if (snapshot.status.kind == EmulatorStatusKind::Error) break;
        if (snapshot.status.kind == EmulatorStatusKind::Stopped) break;
        if (snapshot.status.is_active()) {
            core.poll();
            std::this_thread::sleep_for(std::chrono::seconds(1));
        } else {
            std::this_thread::sleep_for(std::chrono::seconds(1));
        }
    }
    return 0;
}

} // namespace app
} // namespace podium
