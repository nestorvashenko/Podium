#include "guest_memory_layout.h"

namespace podium { namespace emulator {

const uint32_t GuestMemoryLayout::LowSRAMBase;
const uint32_t GuestMemoryLayout::LowSRAMSize;
const uint32_t GuestMemoryLayout::RAMPhysicalBase;
const uint32_t GuestMemoryLayout::RAMSize;
const uint32_t GuestMemoryLayout::KernelVirtualBase;
const uint32_t GuestMemoryLayout::FramebufferWidth;
const uint32_t GuestMemoryLayout::FramebufferHeight;
const uint32_t GuestMemoryLayout::FramebufferRowBytes;
const uint32_t GuestMemoryLayout::FramebufferSize;
const uint32_t GuestMemoryLayout::FramebufferPhysicalAddress;

std::pair<uint32_t, uint32_t> GuestMemoryLayout::low_sram_range() {
    return std::make_pair(LowSRAMBase, LowSRAMBase + LowSRAMSize);
}

std::pair<uint32_t, uint32_t> GuestMemoryLayout::ram_physical_range() {
    // Upper bound uses the exclusive 2^32 endpoint, wrapped in 32 bits.
    return std::make_pair(RAMPhysicalBase, RAMPhysicalBase + RAMSize);
}

uint32_t GuestMemoryLayout::physical_from_kernel_virtual(uint32_t address) {
    return address - KernelVirtualBase + RAMPhysicalBase;
}

uint32_t GuestMemoryLayout::kernel_virtual_from_physical(uint32_t address) {
    return address - RAMPhysicalBase + KernelVirtualBase;
}

} }
