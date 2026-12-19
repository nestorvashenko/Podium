#include "boot_args_builder.h"
#include "guest_memory_layout.h"
#include <cassert>
#include <iostream>

using namespace podium::emulator;

static uint16_t u16(const std::vector<uint8_t>& bytes, size_t offset) {
    return static_cast<uint16_t>(bytes[offset] | (static_cast<uint16_t>(bytes[offset + 1]) << 8));
}
static uint32_t u32(const std::vector<uint8_t>& bytes, size_t offset) {
    return static_cast<uint32_t>(bytes[offset]) | (static_cast<uint32_t>(bytes[offset + 1]) << 8) |
           (static_cast<uint32_t>(bytes[offset + 2]) << 16) | (static_cast<uint32_t>(bytes[offset + 3]) << 24);
}

int main() {
    const std::vector<uint8_t> args = BootArgsBuilder::build(
        0x80000000u, 0x80000000u, 0x10000000u, 0x81000140u, 0x82000000u, 0x1234u, "hi");
    assert(args.size() == 320);
    assert(u16(args, 0) == 1 && u16(args, 2) == 3);
    assert(u32(args, 4) == 0x80000000u && u32(args, 8) == 0x80000000u);
    assert(u32(args, 12) == 0x10000000u && u32(args, 16) == 0x81000140u);
    for (size_t i = 20; i < 44; ++i) assert(args[i] == 0);
    assert(u32(args, 44) == 0 && u32(args, 48) == 0x82000000u && u32(args, 52) == 0x1234u);
    assert(args[56] == 'h' && args[57] == 'i' && args[58] == 0);
    assert(u32(args, 312) == 0 && u32(args, 316) == 0x10000000u);

    BootVideoInfo video = {1, 2, 3, 4, 5, 32};
    const std::vector<uint8_t> with_video = BootArgsBuilder::build(0, 0, 0, 0, 0, 0, "", &video);
    assert(u32(with_video, 20) == 1 && u32(with_video, 24) == 2 && u32(with_video, 40) == 32);

    const std::pair<uint32_t, uint32_t> dram = GuestMemoryLayout::ram_physical_range();
    assert(dram.first == 0x40000000u && dram.second == 0x80000000u);
    assert(GuestMemoryLayout::physical_from_kernel_virtual(0x80001000u) == 0x40001000u);
    assert(GuestMemoryLayout::kernel_virtual_from_physical(0x40001000u) == 0x80001000u);
    assert(GuestMemoryLayout::FramebufferPhysicalAddress == 0x7FDA8000u);

    std::cout << "Boot argument tests passed.\n";
    return 0;
}
