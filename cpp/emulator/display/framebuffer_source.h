#ifndef PODIUM_EMULATOR_FRAMEBUFFER_SOURCE_H
#define PODIUM_EMULATOR_FRAMEBUFFER_SOURCE_H

#include <cstddef>
#include <cstdint>
#include <vector>

namespace podium {
namespace emulator {

// A source of tightly packed BGRA8 pixels.  C++ replacement for the Swift
// FramebufferSource protocol and its GuestFramebuffer/DisplayScanout
// implementations.
class FramebufferSource {
public:
    virtual ~FramebufferSource() {}
    virtual int pixel_width() const = 0;
    virtual int pixel_height() const = 0;
    virtual void copy_current_frame(uint8_t* destination, size_t byte_count) const = 0;

    std::vector<uint8_t> current_frame() const {
        std::vector<uint8_t> pixels(static_cast<size_t>(pixel_width()) * pixel_height() * 4);
        copy_current_frame(pixels.data(), pixels.size());
        return pixels;
    }
};

} // namespace emulator
} // namespace podium

#endif
