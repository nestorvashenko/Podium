#ifndef PODIUM_GUEST_MEMORY_LAYOUT_H
#define PODIUM_GUEST_MEMORY_LAYOUT_H

#include <cstdint>
#include <utility>

namespace podium { namespace emulator {

struct GuestMemoryLayout {
    static const uint32_t LowSRAMBase = 0;
    static const uint32_t LowSRAMSize = 0x00100000u;
    static const uint32_t RAMPhysicalBase = 0x40000000u;
    static const uint32_t RAMSize = 0x40000000u;
    static const uint32_t KernelVirtualBase = 0x80000000u;
    static const uint32_t FramebufferWidth = 640;
    static const uint32_t FramebufferHeight = 960;
    static const uint32_t FramebufferRowBytes = FramebufferWidth * 4;
    static const uint32_t FramebufferSize = FramebufferRowBytes * FramebufferHeight;
    static const uint32_t FramebufferPhysicalAddress = RAMPhysicalBase + RAMSize - FramebufferSize;

    static std::pair<uint32_t, uint32_t> low_sram_range();
    static std::pair<uint32_t, uint32_t> ram_physical_range();
    static uint32_t physical_from_kernel_virtual(uint32_t address);
    static uint32_t kernel_virtual_from_physical(uint32_t address);
};

} }
#endif
