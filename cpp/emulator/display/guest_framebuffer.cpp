// was GuestFramebuffer.swift

#include "guest_framebuffer.h"

namespace podium::emulator {

GuestFramebuffer::GuestFramebuffer(MemoryBus& memory, uint32_t base_address,
                                   int pixel_width, int pixel_height)
    : memory_(memory), base_address_(base_address),
      pixel_width_(pixel_width), pixel_height_(pixel_height) {}

void GuestFramebuffer::copy_current_frame(uint8_t* destination,
                                          size_t byte_count) const {
    size_t frame_bytes = static_cast<size_t>(pixel_width_) *
                         static_cast<size_t>(pixel_height_) * 4u;
    if (byte_count < frame_bytes) return;
    try {
        memory_.read_bytes(destination, frame_bytes, base_address_);
    } catch (...) {
        // Swift's `try?`: a fault leaves the destination untouched rather
        // than crashing the renderer.  "Show nothing new" instead of a
        // fabricated frame.
    }
}

} // namespace podium::emulator
