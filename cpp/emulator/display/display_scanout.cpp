// was DisplayScanout.swift

#include "display_scanout.h"

#include <algorithm>
#include <cstddef>
#include <initializer_list>
#include <optional>

namespace podium::emulator {

DisplayScanout::DisplayScanout(MemoryBus& memory, S5L8930XDART& dart,
                               const FramebufferSource& boot_framebuffer)
    : memory_(memory), dart_(dart), boot_framebuffer_(boot_framebuffer),
      pixel_width_(boot_framebuffer.pixel_width()),
      pixel_height_(boot_framebuffer.pixel_height()) {}

DisplayScanout::Layer DisplayScanout::layer(int index) const {
    Layer result;
    if (index < 0 || static_cast<size_t>(index) >= layer_offsets.size()) return result;
    uint32_t base = pipe_base() + layer_offsets[static_cast<size_t>(index)];
    auto word = [&](uint32_t offset) -> uint32_t {
        try {
            return memory_.read_word32(base + offset);
        } catch (...) {
            return 0; // Swift's `(try? ...) ?? 0`
        }
    };
    uint32_t size = word(0x20);
    result.control = word(0);
    result.address = word(4);
    result.stride = static_cast<int>(word(8) & ~0x3Fu);
    result.width = static_cast<int>(size >> 16);
    result.height = static_cast<int>(size & 0xFFFFu);
    return result;
}

std::vector<DisplayScanout::Layer> DisplayScanout::active_layers() const {
    std::vector<Layer> result;
    for (size_t i = 0; i < layer_offsets.size(); ++i) {
        Layer candidate = layer(static_cast<int>(i));
        if (candidate.enabled()) result.push_back(candidate);
    }
    return result;
}

bool DisplayScanout::is_lit() const {
    try {
        return (memory_.read_word32(clcd_control()) & 1u) != 0;
    } catch (...) {
        return true; // Swift's `(try? ...) ?? 1`
    }
}

void DisplayScanout::copy_current_frame(uint8_t* destination,
                                        size_t byte_count) const {
    size_t frame_bytes = static_cast<size_t>(pixel_width_) *
                         static_cast<size_t>(pixel_height_) * 4u;
    if (byte_count < frame_bytes) return;
    uint32_t* output = reinterpret_cast<uint32_t*>(destination);

    if (!is_lit()) {
        for (size_t i = 0; i < static_cast<size_t>(pixel_width_) * pixel_height_; ++i) {
            output[i] = 0xFF000000u;
        }
        return;
    }
    std::vector<Layer> layers = active_layers();
    if (layers.empty()) {
        boot_framebuffer_.copy_current_frame(destination, byte_count);
        return;
    }
    for (size_t i = 0; i < static_cast<size_t>(pixel_width_) * pixel_height_; ++i) {
        output[i] = 0xFF000000u;
    }
    for (size_t i = 0; i < layers.size(); ++i) {
        draw(layers[i], output, i > 0);
    }
}

void DisplayScanout::draw(const Layer& layer, uint32_t* output, bool blend) const {
    int width = std::min(layer.width, pixel_width_);
    int height = std::min(layer.height, pixel_height_);
    if (width <= 0 || height <= 0) return;
    int bytes_per_pixel = layer.bytes_per_pixel();
    // Swift's stride is an Int from a masked word; reinterpreting its low
    // 32 bits keeps the same wrapping device-address arithmetic.
    uint32_t stride = layer.stride > 0
        ? static_cast<uint32_t>(layer.stride)
        : static_cast<uint32_t>(layer.width * bytes_per_pixel);
    size_t row_bytes = static_cast<size_t>(width) * bytes_per_pixel;
    bool translated = dart_.has_segments(clcd_stream());

    for (int y = 0; y < height; ++y) {
        uint32_t row_address = layer.address
            + static_cast<uint32_t>(static_cast<uint64_t>(y) * stride); // &+
        uint32_t* row_output = output + static_cast<size_t>(y) * pixel_width_;
        size_t filled = 0;
        while (filled < row_bytes) {
            uint32_t device_address = row_address + static_cast<uint32_t>(filled); // &+
            size_t run = std::min(row_bytes - filled,
                                  static_cast<size_t>(0x1000u - (device_address & 0xFFFu)));
            size_t pixels = run / static_cast<size_t>(bytes_per_pixel);
            uint32_t* target = row_output + filled / static_cast<size_t>(bytes_per_pixel);
            const uint8_t* source = host_address(device_address, translated);
            if (source != nullptr) {
                if (bytes_per_pixel == 2) {
                    const uint16_t* from = reinterpret_cast<const uint16_t*>(source);
                    for (size_t x = 0; x < pixels; ++x) {
                        target[x] = bgra_from_rgb565(from[x]);
                    }
                } else if (blend) {
                    const uint32_t* from = reinterpret_cast<const uint32_t*>(source);
                    for (size_t x = 0; x < pixels; ++x) target[x] = over(from[x], target[x]);
                } else {
                    const uint32_t* from = reinterpret_cast<const uint32_t*>(source);
                    for (size_t x = 0; x < pixels; ++x) target[x] = from[x] | 0xFF000000u;
                }
            } else if (!blend) {
                for (size_t x = 0; x < pixels; ++x) target[x] = 0xFF000000u;
            }
            filled += run;
        }
    }
}

const uint8_t* DisplayScanout::host_address(uint32_t address, bool translated) const {
    uint32_t physical = address;
    if (translated) {
        // Swift's optional binding requires a successful translation; it
        // does not fall back to treating the device address as physical.
        std::optional<uint32_t> mapped = dart_.translate(address, clcd_stream(), memory_);
        if (!mapped) return nullptr;
        physical = *mapped;
    }
    // Unlike Swift's fastPathRegion (which returns the region's base
    // pointer), this C++ MemoryBus returns a pointer already offset to
    // `physical`; do not add (physical - region_base_address) again.
    MemoryBus::FastPathRegion region = memory_.fast_path_region(physical);
    return region.pointer;
}

uint32_t DisplayScanout::bgra_from_rgb565(uint16_t pixel) {
    uint32_t r = static_cast<uint32_t>(pixel >> 11) * 255u / 31u;
    uint32_t g = static_cast<uint32_t>((pixel >> 5) & 0x3Fu) * 255u / 63u;
    uint32_t b = static_cast<uint32_t>(pixel & 0x1Fu) * 255u / 31u;
    return 0xFF000000u | (r << 16) | (g << 8) | b;
}

uint32_t DisplayScanout::over(uint32_t source, uint32_t destination) {
    uint32_t alpha = source >> 24;
    if (alpha == 0xFFu) return source;
    if (alpha == 0) return destination;
    uint32_t result = 0xFF000000u;
    for (uint32_t shift : {0u, 8u, 16u}) {
        uint32_t s = (source >> shift) & 0xFFu;
        uint32_t d = (destination >> shift) & 0xFFu;
        result |= std::min<uint32_t>(255u, s + d * (255u - alpha) / 255u) << shift;
    }
    return result;
}

} // namespace podium::emulator
