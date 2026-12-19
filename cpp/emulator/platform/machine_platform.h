#ifndef PODIUM_EMULATOR_MACHINE_PLATFORM_H
#define PODIUM_EMULATOR_MACHINE_PLATFORM_H

#include <functional>
#include <memory>
#include <vector>

#include "emulator/display/framebuffer_source.h"
#include "emulator/input/input_event.h"
#include "emulator/memory.h"

namespace podium {
namespace emulator {

class ARMv7CPU;

// The A4 (S5L8930X) machine as seen by the session.  The concrete devices
// live behind this interface so the session only depends on their behaviour.
// (was S5L8930XPlatform.swift)
class MachinePlatform {
public:
    virtual ~MachinePlatform() {}

    // MMIO windows to add to the bus before the generic peripheral regions.
    virtual const std::vector<std::shared_ptr<MemoryBus>>& regions() const = 0;

    virtual FramebufferSource& display() = 0;
    virtual void handle_input(const InputEvent& event) = 0;
    virtual void set_on_reset(std::function<void()> callback) = 0;
    virtual void advance_to(uint64_t virtual_time) = 0;
    virtual uint64_t next_event_at() const = 0;
};

std::unique_ptr<MachinePlatform> create_machine_platform(ARMv7CPU& cpu, MemoryBus& bus);

} // namespace emulator
} // namespace podium

#endif
