// was GuestFramebuffer.swift
//
// Reads the guest's actual framebuffer out of physical memory: the same
// region EmulatorCore points boot_args.Video at.  No conversion is applied:
// bytes are copied out exactly as the guest wrote them, whatever pixel
// format that turns out to be.
#ifndef PODIUM_EMULATOR_GUEST_FRAMEBUFFER_H
#define PODIUM_EMULATOR_GUEST_FRAMEBUFFER_H

#include "memory.h"
#include "display/framebuffer_source.h"

#include <cstdint>

namespace podium::emulator {

class GuestFramebuffer : public FramebufferSource {
public:
    GuestFramebuffer(MemoryBus& memory, uint32_t base_address,
                     int pixel_width, int pixel_height);

    int pixel_width() const override { return pixel_width_; }
    int pixel_height() const override { return pixel_height_; }

    /// Copies pixel_width * pixel_height * 4 bytes into `destination`,
    /// unless the physical range is not backed (then nothing is written).
    void copy_current_frame(uint8_t* destination, size_t byte_count) const override;

private:
    MemoryBus& memory_;
    uint32_t base_address_;
    int pixel_width_;
    int pixel_height_;
};

} // namespace podium::emulator

#endif // PODIUM_EMULATOR_GUEST_FRAMEBUFFER_H
