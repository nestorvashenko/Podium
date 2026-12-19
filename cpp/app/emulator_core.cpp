#include "emulator_core.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <mutex>

#include "app/boot_pipeline.h"
#include "emulator/session/emulation_session.h"
#include "platform/platform_paths.h"
#include "shared/podium_shared.h"

namespace podium {
namespace app {

namespace {

double now_seconds() {
    using namespace std::chrono;
    return duration<double>(steady_clock::now().time_since_epoch()).count();
}

std::string timestamp() {
    using namespace std::chrono;
    auto now = system_clock::now();
    std::time_t time = system_clock::to_time_t(now);
    char buffer[32] = {};
    std::tm local{};
#if defined(_WIN32)
    localtime_s(&local, &time);
#else
    localtime_r(&time, &local);
#endif
    std::strftime(buffer, sizeof(buffer), "%H:%M:%S", &local);
    return buffer;
}

} // namespace

EmulatorCore::EmulatorCore() {
    status_.kind = EmulatorStatusKind::Ready;
}

EmulatorCore::~EmulatorCore() {
    std::shared_ptr<emulator::EmulationSession> session;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        session = session_;
        session_.reset();
    }
    if (session) session->stop();
}

bool EmulatorCore::power_on(const std::filesystem::path& ipsw, std::string* error) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (session_ || boot_stage_.kind != BootStageKind::None) {
            if (error) *error = "The emulator is already powered on.";
            return false;
        }
        if (!std::filesystem::exists(ipsw)) {
            if (error) *error = "Firmware file not found: " + ipsw.string();
            return false;
        }
        boot_context_ = BootContext{ipsw, ipsw.filename().string()};
        status_.kind = EmulatorStatusKind::Booting;
        boot_stage_.kind = BootStageKind::LoadingKernel;
        boot_stage_.fraction = 0;
    }
    append_log("Powering on " + ipsw.filename().string() + ".");

    PreparedBoot prepared;
    std::string boot_error;
    bool ok = prepare_boot(ipsw, [this](const BootProgress& progress) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (boot_stage_.kind != BootStageKind::PreparingFilesystem) {
            boot_stage_.kind = BootStageKind::PreparingFilesystem;
        }
        boot_stage_.phase_label = progress.phase;
        boot_stage_.fraction = progress.fraction;
    }, &prepared, &boot_error);
    if (!ok) {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            status_.kind = EmulatorStatusKind::Error;
            status_.detail = boot_error;
            boot_stage_.kind = BootStageKind::None;
        }
        append_log("Power-on failed: " + boot_error);
        if (error) *error = boot_error;
        return false;
    }

    std::shared_ptr<emulator::EmulationSession> session;
    try {
        session.reset(new emulator::EmulationSession(prepared.kernel, prepared.device_tree,
                                                     prepared.root_filesystem,
                                                     prepared.persistent_storage));
    } catch (const std::exception& exception) {
        boot_error = exception.what();
    }
    if (!session) {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            status_.kind = EmulatorStatusKind::Error;
            status_.detail = boot_error;
            boot_stage_.kind = BootStageKind::None;
        }
        append_log("Could not start the emulated machine: " + boot_error);
        if (error) *error = boot_error;
        return false;
    }

    session->set_on_finish([this](emulator::EmulationSession::State state, const std::string& detail) {
        session_finished(static_cast<int>(state), detail);
    });
    {
        std::lock_guard<std::mutex> lock(mutex_);
        session_ = session;
        finish_pending_ = false;
        boot_stage_.kind = BootStageKind::Booting;
        boot_stage_.fraction = 0;
        rate_samples_.clear();
        rate_samples_.push_back({now_seconds(), 0});
        boot_deadline_ = now_seconds() + 300;
    }
    session_->start();
    append_log("Kernel loaded; iOS is starting.");
    return true;
}

void EmulatorCore::power_off() {
    std::shared_ptr<emulator::EmulationSession> session;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        session = session_;
        session_.reset();
    }
    if (!session) return;
    auto result = session->stop();
    if (!result.storage_flushed) {
        std::lock_guard<std::mutex> lock(mutex_);
        session_ = session;
        storage_flush_error_ = result.detail;
        status_.kind = EmulatorStatusKind::Error;
        status_.detail = "Couldn't safely power off: " + result.detail;
        return;
    }
    session.reset();
    {
        std::lock_guard<std::mutex> lock(mutex_);
        storage_flush_error_.clear();
        boot_stage_.kind = BootStageKind::None;
        status_.kind = EmulatorStatusKind::Stopped;
        status_.detail.clear();
        rate_samples_.clear();
    }
    append_log("Powered off.");
}

void EmulatorCore::retry_storage_flush() {
    bool failed = false;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        failed = !storage_flush_error_.empty();
    }
    if (failed) power_off();
}

void EmulatorCore::send_input(const emulator::InputEvent& event) {
    std::shared_ptr<emulator::EmulationSession> session;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        // A shared_ptr keeps the session alive across the call even if
        // another thread powers off at the same moment.
        session = session_;
    }
    if (session) session->send(event);
}

bool EmulatorCore::is_powered_on() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return session_ != nullptr && storage_flush_error_.empty();
}

EmulatorCore::Snapshot EmulatorCore::snapshot() const {
    std::lock_guard<std::mutex> lock(mutex_);
    Snapshot snapshot;
    snapshot.status = status_;
    snapshot.boot_stage = boot_stage_;
    snapshot.instructions_per_second = instructions_per_second_;
    snapshot.jit_available = jit_available_;
    snapshot.log = log_;
    snapshot.storage_flush_failed = !storage_flush_error_.empty();
    snapshot.active_firmware_name = boot_context_.display_name;
    return snapshot;
}

bool EmulatorCore::copy_frame(uint8_t* destination, size_t byte_count) const {
    std::shared_ptr<emulator::EmulationSession> session;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        session = session_;
    }
    if (!session) return false;
    const auto& display = session->display();
    if (byte_count < static_cast<size_t>(display.pixel_width()) * display.pixel_height() * 4) return false;
    display.copy_current_frame(destination, byte_count);
    return true;
}

bool EmulatorCore::lock_screen_is_up() const {
    std::shared_ptr<emulator::EmulationSession> session;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        session = session_;
    }
    if (!session) return false;
    const auto& display = session->display();
    auto pixels = display.current_frame();
    if (pixels.empty()) return false;
    size_t bright = 0, sampled = 0;
    for (size_t index = 0; index < pixels.size() / 4; index += 37) {
        const uint8_t* pixel = pixels.data() + index * 4;
        unsigned sum = pixel[0] + pixel[1] + pixel[2];
        ++sampled;
        if (sum > 3 * 48) ++bright;
    }
    return sampled > 0 && static_cast<double>(bright) / sampled > 0.4;
}

void EmulatorCore::poll() {
    process_finish();
    emulator::EmulationSession::Snapshot machine;
    bool have_machine = false;
    std::shared_ptr<emulator::EmulationSession> session;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        session = session_;
    }
    if (session) {
        machine = session->snapshot();
        have_machine = true;
    }

    if (have_machine) {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            jit_available_ = machine.jit_available;
            double now = now_seconds();
            rate_samples_.push_back({now, machine.retired_instructions});
            rate_samples_.erase(std::remove_if(rate_samples_.begin(), rate_samples_.end(),
                [now](const std::pair<double, uint64_t>& sample) { return now - sample.first > 6; }),
                rate_samples_.end());
            if (rate_samples_.size() >= 2) {
                const auto& first = rate_samples_.front();
                const auto& last = rate_samples_.back();
                if (last.first > first.first) {
                    instructions_per_second_ = static_cast<double>(last.second - first.second) /
                                               (last.first - first.first);
                }
            }
        }
        if (lock_screen_is_up()) {
            std::lock_guard<std::mutex> lock(mutex_);
            if (boot_stage_.kind == BootStageKind::Booting) {
                boot_stage_.kind = BootStageKind::Running;
                boot_stage_.fraction = 1;
                status_.kind = EmulatorStatusKind::Running;
                append_log("Lock screen is up after " + std::to_string(machine.retired_instructions) +
                           " instructions.");
            }
        } else {
            std::lock_guard<std::mutex> lock(mutex_);
            if (boot_stage_.kind == BootStageKind::Booting) {
                const double expected = 5.5e9;
                double done = static_cast<double>(machine.retired_instructions);
                boot_stage_.fraction = std::min(done / expected, 0.99);
                if (instructions_per_second_ > 0) {
                    boot_stage_.seconds_remaining = std::max(expected - done, 0.0) / instructions_per_second_;
                    boot_stage_.seconds_remaining_known = true;
                }
            }
        }
    }
}

void EmulatorCore::session_finished(int state_code, const std::string& detail) {
    // Called on the emulation thread: only record what happened.  Tearing
    // down the session and touching UI state happens in poll() on the
    // frontend thread, after the guest thread has left run().
    std::lock_guard<std::mutex> lock(mutex_);
    finish_pending_ = true;
    finish_state_ = state_code;
    finish_detail_ = detail;
}

void EmulatorCore::process_finish() {
    if (!finish_pending_) return;
    finish_pending_ = false;
    auto state = static_cast<emulator::EmulationSession::State>(finish_state_);
    std::string detail = finish_detail_;
    std::string flush_error;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        flush_error = storage_flush_error_;
    }
    if (!flush_error.empty()) {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            status_.kind = EmulatorStatusKind::Error;
            status_.detail = "Guest stopped, but persistent storage couldn't be flushed: " + flush_error;
            boot_stage_.kind = BootStageKind::None;
        }
        append_log("Storage flush failed: " + flush_error);
        return;
    }
    std::shared_ptr<emulator::EmulationSession> session;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        session = session_;
        session_.reset();
        boot_stage_.kind = BootStageKind::None;
        status_.detail.clear();
        switch (state) {
            case emulator::EmulationSession::State::Panicked:
                status_.kind = EmulatorStatusKind::Error;
                status_.detail = "iOS panicked: " + detail;
                break;
            case emulator::EmulationSession::State::Halted:
                status_.kind = EmulatorStatusKind::Error;
                status_.detail = "Emulation stopped: " + detail;
                break;
            case emulator::EmulationSession::State::ShutDown:
            case emulator::EmulationSession::State::Restarting:
            case emulator::EmulationSession::State::Stopped:
            case emulator::EmulationSession::State::Running:
                status_.kind = EmulatorStatusKind::Stopped;
                break;
        }
    }
    if (!detail.empty()) append_log("Guest stopped: " + detail);
}

void EmulatorCore::append_log(const std::string& message) {
    EmulatorLogEntry entry;
    entry.id = next_log_id_++;
    entry.time = timestamp();
    entry.message = message;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        log_.push_back(entry);
        if (log_.size() > 200) log_.erase(log_.begin(), log_.end() - 200);
    }
    log_message(LogCategory::Emulator, entry.time + " " + message);
    auto path = platform::documents_directory() / "podium.log";
    std::FILE* file = std::fopen(path.string().c_str(), "a");
    if (file) {
        std::fprintf(file, "%s %s\n", entry.time.c_str(), message.c_str());
        std::fclose(file);
    }
}

} // namespace app
} // namespace podium
