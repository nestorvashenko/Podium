// was S5L8930XPlatform.swift
#include "machine_platform.h"

#include <algorithm>
#include <limits>
#include <memory>

#include "emulator/arm7_cpu.h"
#include "emulator/display/display_scanout.h"
#include "emulator/display/guest_framebuffer.h"
#include "emulator/guest_memory_layout.h"
#include "emulator/interrupts/pl192.h"
#include "emulator/memory.h"
#include "emulator/timers/timer.h"
#include "emulator/timers/watchdog.h"
#include "platform/cdma.h"
#include "platform/dart.h"
#include "platform/display.h"
#include "platform/gpio.h"
#include "platform/i2c.h"
#include "platform/i2s.h"
#include "platform/iop.h"
#include "platform/multitouch.h"
#include "platform/power_manager.h"
#include "platform/spi.h"
#include "platform/swi.h"

namespace podium {
namespace emulator {

namespace {

constexpr uint32_t kPmgrBase = 0x3F10'0000u;
constexpr uint32_t kVicBase = 0x3F20'0000u;
constexpr uint32_t kIopBase = 0x0630'0000u;
constexpr uint32_t kSwiBase = 0x3F60'0000u;
constexpr uint32_t kI2c0Base = 0x0320'0000u;
constexpr uint32_t kI2c2Base = 0x0340'0000u;
constexpr uint32_t kI2s0Base = 0x0450'0400u;
constexpr uint32_t kDart2Base = 0x09D0'0000u;
constexpr uint32_t kDisplayPipeBase = 0x0900'0000u;
constexpr uint32_t kClcdBase = 0x0920'0000u;
constexpr uint32_t kDsimBase = 0x0950'0000u;
constexpr uint32_t kGpioBase = 0x3FA0'0000u;
constexpr uint32_t kSpi1Base = 0x0210'0000u;
constexpr uint32_t kAliasBit = 0x8000'0000u;

constexpr int kI2c0InterruptLine = 0x13;
constexpr int kI2c2InterruptLine = 0x15;
constexpr int kGpioInterruptLine = 0x74;
constexpr int kSpi1InterruptLine = 0x1E;
constexpr int kDisplayPipeInterruptLine = 0x2A;
constexpr int kClcdInterruptLine = 0x29;

constexpr uint64_t kInstructionsPerTick = 16;
constexpr uint64_t kFrameTicks = 400'000; // 24 MHz / 60 Hz

} // namespace

class PlatformImpl : public MachinePlatform {
public:
    PlatformImpl(ARMv7CPU& cpu_ref, MemoryBus& bus_ref)
        : cpu(cpu_ref),
          bus(bus_ref),
          interrupt_controller([this](bool irq, bool fiq) {
              cpu.irqAsserted = irq;
              cpu.fiqAsserted = fiq;
          }),
          timer([this] { return cpu.virtualTime() / kInstructionsPerTick; },
                [this] { reschedule(); },
                [this](bool asserted) { interrupt_controller.set_line(S5L8930XTimer::interruptLine, asserted); }),
          cdma([this]() -> MemoryBus& { return bus; },
               [this](int line, bool asserted) { interrupt_controller.set_line(line, asserted); }),
          i2c0([this](bool asserted) { interrupt_controller.set_line(kI2c0InterruptLine, asserted); }),
          i2c2([this](bool asserted) { interrupt_controller.set_line(kI2c2InterruptLine, asserted); }),
          display_pipe([this](bool asserted) { interrupt_controller.set_line(kDisplayPipeInterruptLine, asserted); }),
          clcd([this](bool asserted) { interrupt_controller.set_line(kClcdInterruptLine, asserted); }),
          gpio([this](bool asserted) { interrupt_controller.set_line(kGpioInterruptLine, asserted); }),
          spi1([this](bool asserted) { interrupt_controller.set_line(kSpi1InterruptLine, asserted); }),
          boot_framebuffer(bus, GuestMemoryLayout::FramebufferPhysicalAddress,
                           static_cast<int>(GuestMemoryLayout::FramebufferWidth),
                           static_cast<int>(GuestMemoryLayout::FramebufferHeight)),
          scanout(bus, dart, boot_framebuffer) {
        pmu = std::make_shared<D1815PMU>();
        audio_codec = std::make_shared<CS42L59Codec>();
        i2c0.attach(pmu, D1815PMU::address);
        i2c0.attach(audio_codec, CS42L59Codec::address);

        spi1.slave = &touch;
        spi1.dma_request = [this] { cdma.pump_peripherals(); };
        cdma.attach(&spi1, kSpi1Base + S5L8930XSPI::TRANSMIT_DATA);
        cdma.attach(&spi1, kSpi1Base + S5L8930XSPI::RECEIVE_DATA);

        touch.set_attention = [this](bool asserted) {
            gpio.set_input_level(!asserted, S5L8930XGPIO::Pin::TOUCH_INTERRUPT);
        };
        gpio.on_output_changed = [this](int pin, bool level) {
            if (pin == MultitouchN1::chipSelectPin) touch.chip_select_changed(!level);
            if (pin == MultitouchN1::resetPin) touch.reset();
        };
        watchdog.on_reset = [this] {
            if (on_reset) on_reset();
        };
        dsim.panel = S5L8930XDSIM::silent_panel;

        struct Window {
            MMIODevice* device;
            uint32_t base;
            uint32_t length;
        };
        const Window windows[] = {
            { &timer,          kPmgrBase + S5L8930XTimer::windowOffsetInPMGR, S5L8930XTimer::windowLength },
            { &watchdog,       kPmgrBase + S5L8930XWatchdog::windowOffsetInPMGR, S5L8930XWatchdog::windowLength },
            { &power_manager,  kPmgrBase, S5L8930XPowerManager::windowLength },
            { &interrupt_controller, kVicBase, PL192InterruptController::windowLength },
            { &iop,            kIopBase, S5L8930XIOP::windowLength },
            { &swi,            kSwiBase, S5L8930XSWI::windowLength },
            { &cdma,           S5L8930XCDMA::channelsBase, S5L8930XCDMA::channelsLength },
            { &cdma.aes,       S5L8930XCDMA::aesBase, S5L8930XCDMA::aesLength },
            { &i2c0,           kI2c0Base, S5L8930XI2C::windowLength },
            { &i2c2,           kI2c2Base, S5L8930XI2C::windowLength },
            { &i2s0,           kI2s0Base, S5L8930XI2S::windowLength },
            { &dart,           kDart2Base, S5L8930XDART::windowLength },
            { &display_pipe,   kDisplayPipeBase, S5L8930XDisplayPipe::windowLength },
            { &clcd,           kClcdBase, S5L8930XCLCD::windowLength },
            { &dsim,           kDsimBase, S5L8930XDSIM::windowLength },
            { &gpio,           kGpioBase, S5L8930XGPIO::windowLength },
            { &spi1,           kSpi1Base, S5L8930XSPI::windowLength },
        };
        for (const auto& window : windows) {
            regions_.push_back(std::make_shared<MMIORegion>(window.device, window.base, window.length));
            regions_.push_back(std::make_shared<MMIORegion>(window.device,
                                                            window.base | kAliasBit, window.length));
        }
        reschedule();
    }

    const std::vector<std::shared_ptr<MemoryBus>>& regions() const override { return regions_; }

    FramebufferSource& display() override { return scanout; }

    void handle_input(const InputEvent& event) override {
        using Button = emulator::Button;
        if (event.kind() == InputEvent::Kind::Button) {
            int pin = -1;
            switch (event.button()) {
                case Button::Home: pin = S5L8930XGPIO::Pin::MENU; break;
                case Button::Power: pin = S5L8930XGPIO::Pin::HOLD; break;
                case Button::VolumeUp: pin = S5L8930XGPIO::Pin::VOLUME_UP; break;
                case Button::VolumeDown: pin = S5L8930XGPIO::Pin::VOLUME_DOWN; break;
            }
            if (pin >= 0) gpio.set_input_level(!event.pressed(), pin);
            return;
        }
        MultitouchN1::Phase phase = MultitouchN1::Phase::Moved;
        switch (event.phase()) {
            case TouchPhase::Began: phase = MultitouchN1::Phase::Began; break;
            case TouchPhase::Moved: phase = MultitouchN1::Phase::Moved; break;
            case TouchPhase::Ended: phase = MultitouchN1::Phase::Ended; break;
        }
        touch.touch(phase,
                    event.point().x / static_cast<double>(GuestMemoryLayout::FramebufferWidth),
                    event.point().y / static_cast<double>(GuestMemoryLayout::FramebufferHeight),
                    milliseconds());
    }

    void set_on_reset(std::function<void()> callback) override { on_reset = std::move(callback); }

    void advance_to(uint64_t tick) override {
        timer.advance_to_tick(tick);
        if (tick >= next_frame_tick) {
            display_pipe.frame_ended();
            clcd.frame_ended();
            touch.scan(milliseconds());
            next_frame_tick = (tick / kFrameTicks + 1) * kFrameTicks;
        }
        reschedule();
    }

    uint64_t next_event_at() const override {
        uint64_t timer_deadline = timer.event_deadline_tick().value_or(std::numeric_limits<uint64_t>::max());
        return std::min(timer_deadline, next_frame_tick);
    }

private:
    void reschedule() {
        uint64_t deadline = next_event_at();
        if (deadline == std::numeric_limits<uint64_t>::max() ||
            deadline > std::numeric_limits<uint64_t>::max() / kInstructionsPerTick) {
            cpu.nextDeviceEventAt = std::numeric_limits<uint64_t>::max();
        } else {
            cpu.nextDeviceEventAt = deadline * kInstructionsPerTick;
        }
    }

    uint32_t milliseconds() const {
        return static_cast<uint32_t>(cpu.virtualTime() / kInstructionsPerTick / 24'000);
    }

    ARMv7CPU& cpu;
    MemoryBus& bus;
    PL192InterruptController interrupt_controller;
    S5L8930XTimer timer;
    S5L8930XWatchdog watchdog;
    S5L8930XPowerManager power_manager;
    S5L8930XIOP iop;
    S5L8930XSWI swi;
    S5L8930XCDMA cdma;
    S5L8930XI2C i2c0;
    S5L8930XI2C i2c2;
    std::shared_ptr<D1815PMU> pmu;
    std::shared_ptr<CS42L59Codec> audio_codec;
    S5L8930XI2S i2s0;
    S5L8930XDART dart;
    S5L8930XDisplayPipe display_pipe;
    S5L8930XCLCD clcd;
    S5L8930XDSIM dsim;
    S5L8930XGPIO gpio;
    S5L8930XSPI spi1;
    MultitouchN1 touch;
    GuestFramebuffer boot_framebuffer;
    DisplayScanout scanout;
    std::vector<std::shared_ptr<MemoryBus>> regions_;
    uint64_t next_frame_tick = kFrameTicks;
    std::function<void()> on_reset;
};

std::unique_ptr<MachinePlatform> create_machine_platform(ARMv7CPU& cpu, MemoryBus& bus) {
    return std::unique_ptr<MachinePlatform>(new PlatformImpl(cpu, bus));
}

} // namespace emulator
} // namespace podium
