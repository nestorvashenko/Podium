// was DisplayScanout.swift
//
// What the A4's display pipe is actually showing: the layers programmed by
// AppleCLCD/AppleDisplayPipe, fetched through the display DART the way the
// hardware does, and composited into one BGRA8 frame.  Until a layer is
// enabled this falls back to the boot framebuffer; until the DART is set up,
// layer addresses are physical.  While the CLCD is disabled the screen is
// dark, whatever the layers still hold.
#ifndef PODIUM_EMULATOR_DISPLAY_SCANOUT_H
#define PODIUM_EMULATOR_DISPLAY_SCANOUT_H

#include "memory.h"
#include "display/framebuffer_source.h"
#include "platform/dart.h"

#include <array>
#include <cstdint>
#include <vector>

namespace podium::emulator {

class DisplayScanout : public FramebufferSource {
private:
    static constexpr uint32_t kPipeBase = 0x89000000u;
    static constexpr uint32_t kClcdControl = 0x89200050u;
    static constexpr int kClcdStream = 0;

public:
    static constexpr uint32_t pipe_base() { return kPipeBase; }
    static constexpr uint32_t clcd_control() { return kClcdControl; }
    static constexpr int clcd_stream() { return kClcdStream; }

    static constexpr uint32_t pipeBase = kPipeBase;
    static constexpr uint32_t clcdControl = kClcdControl;
    static constexpr int clcdStream = kClcdStream;

    /// Per-layer register offsets from pipe_base.
    static constexpr std::array<uint32_t, 2> layer_offsets{0x4040u, 0x5040u};

    struct Layer {
        uint32_t control = 0;
        uint32_t address = 0;
        int stride = 0;
        int width = 0;
        int height = 0;

        bool enabled() const {
            return (control & 1u) != 0 && address != 0 && width > 0 && height > 0;
        }
        int bytes_per_pixel() const { return ((control >> 8) & 0xFu) == 4 ? 2 : 4; }

        bool operator==(const Layer& other) const {
            return control == other.control && address == other.address
                && stride == other.stride && width == other.width
                && height == other.height;
        }
        bool operator!=(const Layer& other) const { return !(*this == other); }
    };

    DisplayScanout(MemoryBus& memory, S5L8930XDART& dart,
                   const FramebufferSource& boot_framebuffer);

    int pixel_width() const override { return pixel_width_; }
    int pixel_height() const override { return pixel_height_; }
    void copy_current_frame(uint8_t* destination, size_t byte_count) const override;

    Layer layer(int index) const;
    std::vector<Layer> active_layers() const;

    /// The panel is on: the CLCD is enabled.
    bool is_lit() const;

private:
    void draw(const Layer& layer, uint32_t* output, bool blend) const;
    const uint8_t* host_address(uint32_t address, bool translated) const;

    static uint32_t bgra_from_rgb565(uint16_t pixel);
    static uint32_t over(uint32_t source, uint32_t destination);

    MemoryBus& memory_;
    S5L8930XDART& dart_;
    const FramebufferSource& boot_framebuffer_;
    int pixel_width_;
    int pixel_height_;
};

} // namespace podium::emulator

#endif // PODIUM_EMULATOR_DISPLAY_SCANOUT_H
