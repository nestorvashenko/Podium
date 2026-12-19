#include "emulator/session/emulation_session.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <thread>

#include "emulator/arm7_cpu.h"
#include "emulator/boot/guest_accommodations.h"
#include "emulator/boot/kernel_bootstrap.h"
#include "emulator/guest_memory_layout.h"
#include "emulator/jit/jit_engine.h"
#include "emulator/memory.h"
#include "emulator/platform/machine_platform.h"
#include "platform/platform_paths.h"
#include "shared/podium_shared.h"

#if PODIUM_HAVE_DYNAVMIC
#include "emulator/jit/dynarmic_jit_engine.h"
#endif

namespace podium {
namespace emulator {

const char* state_name(EmulationSession::State state) {
    switch (state) {
        case EmulationSession::State::Running: return "running";
        case EmulationSession::State::Stopped: return "stopped";
        case EmulationSession::State::ShutDown: return "shut down";
        case EmulationSession::State::Restarting: return "restarting";
        case EmulationSession::State::Panicked: return "panicked";
        case EmulationSession::State::Halted: return "halted";
    }
    return "unknown";
}

namespace {

constexpr uint32_t kPanicEntry = 0x80017C10;
constexpr uint32_t kPanicContextEntry = 0x80017F28;
constexpr uint32_t kShutdownEntry = 0x801DF6E8;
constexpr uint32_t kSharedRegionEntry = 0x8021DC94;
constexpr uint32_t kHaltFlag = 1u << 3;
constexpr int kInstructionsPerTimebaseTick = 16;
constexpr uint64_t kTimebaseHz = 24'000'000;
constexpr uint64_t kInstructionsPerSecond = kTimebaseHz * kInstructionsPerTimebaseTick;

// Used only to satisfy ARMv7CPU's constructor before the real bus exists.
class NullBus : public MemoryBus {
public:
    size_t length() const override { return 0; }
    uint8_t read_byte(uint32_t) override { return 0; }
    uint16_t read_word16(uint32_t) override { return 0; }
    uint32_t read_word32(uint32_t) override { return 0; }
    void write_byte(uint8_t, uint32_t) override {}
    void write_word16(uint16_t, uint32_t) override {}
    void write_word32(uint32_t, uint32_t) override {}
};

std::string read_c_string(MemoryBus& bus, uint32_t address, size_t limit = 256) {
    std::string result;
    for (size_t i = 0; i < limit; ++i) {
        uint8_t byte = 0;
        try { byte = bus.read_byte(address + static_cast<uint32_t>(i)); }
        catch (...) { break; }
        if (byte == 0) break;
        result.push_back(static_cast<char>(byte));
    }
    return result;
}

} // namespace

struct EmulationSession::Impl : ARMv7CPU::DeviceEventHandler {
    NullBus initial_bus;
    ARMv7CPU cpu{initial_bus};
    std::shared_ptr<FlatPhysicalMemory> ram;
    std::shared_ptr<FlatPhysicalMemory> low_sram;
    std::shared_ptr<SegmentedMemoryBus> bus;
    std::unique_ptr<MachinePlatform> platform;
    KernelBootstrap::Prepared prepared;
    FramebufferSource* display = nullptr;
    bool persistent = false;
    bool ram_disk_mapped = false;

    std::thread thread;
    mutable std::mutex mutex;
    std::condition_variable input_arrived;
    std::vector<InputEvent> pending_input;
    std::atomic<bool> stop_requested{false};
    std::atomic<bool> run_started{false};
    std::atomic<bool> run_finished{false};
    bool guest_reset = false;
    State state = State::Running;
    std::string state_detail;
    std::string storage_flush_error;
    std::atomic<uint64_t> retired{0};
    std::atomic<uint64_t> virtual_time{0};
    uint32_t shared_cache_slide = 0;
    FinishCallback on_finish;
#if PODIUM_HAVE_DYNAVMIC
    std::unique_ptr<JITEngine> jit_engine;
#endif

    Impl(const std::vector<uint8_t>& kernel, const std::vector<uint8_t>& device_tree,
         const std::filesystem::path& root_fs, bool persistent_storage)
        : persistent(persistent_storage) {
        ram = std::make_shared<FlatPhysicalMemory>(GuestMemoryLayout::RAMSize,
                                                   GuestMemoryLayout::RAMPhysicalBase);
        low_sram = std::make_shared<FlatPhysicalMemory>(GuestMemoryLayout::LowSRAMSize,
                                                        GuestMemoryLayout::LowSRAMBase);
        bus = std::make_shared<SegmentedMemoryBus>(
            std::vector<std::shared_ptr<MemoryBus>>{ram, low_sram});
        cpu.setMemory(*bus);

#if PODIUM_HAVE_DYNAVMIC
        jit_engine = std::make_unique<DynarmicJITEngine>(cpu);
        cpu.jit_engine = jit_engine.get();
        // Env override for A/B testing: PODIUM_JIT=0 disables the engine.
        if (const char* env = std::getenv("PODIUM_JIT");
            env && std::strcmp(env, "0") == 0) {
            cpu.jit_engine = nullptr;
        }
#endif

        GuestAccommodations::install(cpu);
        platform = create_machine_platform(cpu, *bus);
        for (const auto& region : platform->regions()) bus->add_region(region);
        display = &platform->display();

        uint64_t image_size = podium::platform::file_size(root_fs);
        prepared = KernelBootstrap::prepare(kernel, device_tree, *bus, image_size);
        if (prepared.has_ram_disk && image_size > 0) {
            ram->map_file(root_fs.string(), prepared.ram_disk_address, persistent);
            ram_disk_mapped = true;
        }

        cpu.reset();
        if (prepared.initial_registers.size() >= 16)
            cpu.loadInitialRegisters(prepared.initial_registers.data());
        cpu.deviceEventHandler = this;
        platform->set_on_reset([this] { guest_reset = true; });
        if (persistent && ram_disk_mapped) {
            podium::log_message(LogCategory::Emulator, "Guest root filesystem mapped read/write.");
        }
    }

    ~Impl() {
        if (thread.joinable()) {
            stop_requested = true;
            input_arrived.notify_all();
            thread.join();
        }
    }

    // ARMv7CPU::DeviceEventHandler
    void deviceEventDueAt(uint64_t when) override {
        platform->advance_to(when / kInstructionsPerTimebaseTick);
        uint64_t deadline = platform->next_event_at() * kInstructionsPerTimebaseTick;
        cpu.nextDeviceEventAt = deadline;
        uint64_t now = cpu.virtualTime();
        if (deadline < now) cpu.nextDeviceEventAt = now;
    }

    bool check_special_address() {
        uint32_t pc = cpu.registers.pc();
        if (pc == kPanicEntry || pc == kPanicContextEntry) {
            uint32_t format_address = pc == kPanicEntry ? cpu.registers[0] : cpu.registers[2];
            std::string message = read_c_string(*bus, format_address);
            finish(State::Panicked, message);
            return false;
        }
        if (pc == kShutdownEntry) {
            bool halt = (cpu.registers[1] & kHaltFlag) != 0;
            finish(halt ? State::ShutDown : State::Restarting, "");
            return false;
        }
        if (pc == kSharedRegionEntry) {
            // The slide is the fourth word of the syscall arguments.  The
            // native QuartzCore acceleration was DBT-only and is not
            // available in the interpreter build; remember it for logs.
            shared_cache_slide = bus->read_word32(cpu.registers[1] + 0xC);
        }
        return true;
    }

    void finish(State new_state, const std::string& detail) {
        {
            std::lock_guard<std::mutex> lock(mutex);
            if (state == State::Running || state == State::Stopped) {
                state = new_state;
                state_detail = detail;
            }
        }
    }

    void apply_input() {
        std::vector<InputEvent> events;
        {
            std::lock_guard<std::mutex> lock(mutex);
            events.swap(pending_input);
        }
        for (const auto& event : events) platform->handle_input(event);
    }

    void run_loop() {
        using clock = std::chrono::steady_clock;
        auto started = clock::now();
        while (!stop_requested) {
            apply_input();
            // The check cadence is a performance knob; 8 is cheap insurance
            // for a machine-state change while the hot loop stays tight.
            constexpr int kBreakpointCheckInterval = 8;
            int since_check = 0;
            while (!stop_requested && since_check < kBreakpointCheckInterval) {
                cpu.runMaxUnits(512);
                if (cpu.lastError.kind != CPUError::Kind::None) {
                    finish(State::Halted, cpu.lastError.description);
                    stop_requested = true;
                    break;
                }
                if (guest_reset) {
                    finish(State::Halted, "the guest reset the machine");
                    stop_requested = true;
                    break;
                }
                ++since_check;
                if (since_check == kBreakpointCheckInterval) {
                    if (!check_special_address()) stop_requested = true;
                }
            }
            if (!stop_requested) cpu.runMaxUnits(512);
            retired = cpu.retiredInstructionCount;
            virtual_time = cpu.virtualTime();

            // Pace virtual time to real time so the guest sees a plausible
            // 24 MHz timebase instead of running as fast as the host allows.
            double elapsed = std::chrono::duration<double>(clock::now() - started).count();
            double expected = elapsed * static_cast<double>(kInstructionsPerSecond);
            double ahead = static_cast<double>(cpu.virtualTime()) - expected;
            if (ahead > 1e6) {
                double seconds = std::min(ahead / static_cast<double>(kInstructionsPerSecond), 0.01);
                std::this_thread::sleep_for(std::chrono::duration<double>(seconds));
            }
        }

        std::unique_lock<std::mutex> lock(mutex);
        if (state == State::Running) state = State::Stopped;
        run_finished = true;
        FinishCallback callback = on_finish;
        State final_state = state;
        std::string detail = state_detail;
        lock.unlock();
        if (callback) callback(final_state, detail);
    }
};

EmulationSession::EmulationSession(const std::vector<uint8_t>& kernel,
                                   const std::vector<uint8_t>& device_tree,
                                   const std::filesystem::path& root_filesystem,
                                   bool persistent)
    : impl_(new Impl(kernel, device_tree, root_filesystem, persistent)) {}

EmulationSession::~EmulationSession() = default;

void EmulationSession::start() {
    bool expected = false;
    if (!impl_->run_started.compare_exchange_strong(expected, true)) return;
    impl_->thread = std::thread([this] { impl_->run_loop(); });
}

EmulationSession::StopResult EmulationSession::stop() {
    impl_->stop_requested = true;
    impl_->input_arrived.notify_all();
    if (impl_->thread.joinable()) impl_->thread.join();

    if (impl_->persistent && impl_->ram_disk_mapped) {
        try { impl_->ram->flush_shared_file_mappings(); }
        catch (const std::exception& error) {
            impl_->storage_flush_error = error.what();
        }
    }
    std::lock_guard<std::mutex> lock(impl_->mutex);
    StopResult result;
    result.state = impl_->state;
    result.storage_flushed = impl_->storage_flush_error.empty();
    result.detail = impl_->storage_flush_error;
    if (!result.storage_flushed) result.state = State::Halted;
    return result;
}

void EmulationSession::send(const InputEvent& event) {
    {
        std::lock_guard<std::mutex> lock(impl_->mutex);
        impl_->pending_input.push_back(event);
    }
    impl_->input_arrived.notify_all();
}

EmulationSession::Snapshot EmulationSession::snapshot() const {
    Snapshot snapshot;
    {
        std::lock_guard<std::mutex> lock(impl_->mutex);
        snapshot.state = impl_->state;
    }
    snapshot.retired_instructions = impl_->retired;
    snapshot.virtual_time = impl_->virtual_time;
#if PODIUM_HAVE_DYNAVMIC
    snapshot.jit_available = impl_->jit_engine != nullptr;
#endif
    return snapshot;
}

const FramebufferSource& EmulationSession::display() const { return *impl_->display; }

bool EmulationSession::has_storage_flush_failure() const {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    return !impl_->storage_flush_error.empty();
}

std::string EmulationSession::storage_flush_error() const {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    return impl_->storage_flush_error;
}

void EmulationSession::set_on_finish(FinishCallback callback) {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    impl_->on_finish = std::move(callback);
}

} // namespace emulator
} // namespace podium
