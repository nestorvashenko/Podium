// was S5L8930XDART.swift
//
// The S5L8930X DART (device tree `dart2`, the display IOMMU): segment table
// maintenance and translation of device addresses back to physical ones for
// scanout.  Four stream IDs have 64 segment table entries each (one per 4 MB
// of device address space); each STE points to a page of 1024 PTEs, whose
// low bit marks a valid 4 KB page.  STEs are not memory-mapped: the kernel
// writes +0x08 and then performs a TLB operation at +0x00 with
// (sid << 8) | (segment << 22) | 5 (write) or | 4 (read back into +0x08).
#ifndef PODIUM_EMULATOR_DART_H
#define PODIUM_EMULATOR_DART_H

#include "memory.h"

#include <array>
#include <cstdint>
#include <optional>

namespace podium::emulator {

class S5L8930XDART : public MMIODevice {
private:
    static constexpr uint32_t kWindowLength = 0x2000u;
    static constexpr int kStreamCount = 4;
    static constexpr int kSegmentCount = 64;

public:
    static constexpr uint32_t window_length() { return kWindowLength; }
    static constexpr int stream_count() { return kStreamCount; }
    static constexpr int segment_count() { return kSegmentCount; }

    static constexpr uint32_t windowLength = kWindowLength;
    static constexpr int streamCount = kStreamCount;
    static constexpr int segmentCount = kSegmentCount;

    uint32_t read_register(uint32_t offset) override;
    void write_register(uint32_t value, uint32_t offset) override;

    /// Whether the kernel has set up any segment for `stream` yet.  Until it
    /// does, the stream's device addresses are physical ones.
    bool has_segments(int stream) const;

    /// Physical address `device_address` maps to for `stream`, or nullopt
    /// when the segment or page is not valid.
    std::optional<uint32_t> translate(uint32_t device_address, int stream,
                                      MemoryBus& memory) const;

    const std::array<uint32_t, static_cast<size_t>(kStreamCount) * kSegmentCount>&
    segment_table() const { return segment_table_; }

private:
    std::array<uint32_t, kWindowLength / 4> registers_{};
    std::array<uint32_t, static_cast<size_t>(kStreamCount) * kSegmentCount>
        segment_table_{};
};

} // namespace podium::emulator

#endif // PODIUM_EMULATOR_DART_H
