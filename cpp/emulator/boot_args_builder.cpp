#include "boot_args_builder.h"

#include <algorithm>

namespace podium { namespace emulator {
namespace {
void write_u16(std::vector<uint8_t>& data, size_t offset, uint16_t value) {
    data[offset] = static_cast<uint8_t>(value);
    data[offset + 1] = static_cast<uint8_t>(value >> 8);
}
void write_u32(std::vector<uint8_t>& data, size_t offset, uint32_t value) {
    for (int i = 0; i < 4; ++i) data[offset + i] = static_cast<uint8_t>(value >> (i * 8));
}
}

std::vector<uint8_t> BootArgsBuilder::build(uint32_t virt_base, uint32_t phys_base,
                                           uint32_t mem_size, uint32_t top_of_kernel_data,
                                           uint32_t device_tree_p, uint32_t device_tree_length,
                                           const std::string& command_line,
                                           const BootVideoInfo* video) {
    std::vector<uint8_t> data(StructSize, 0);
    write_u16(data, 0, 1); // kBootArgsRevision
    write_u16(data, 2, 3); // This kernel requires kBootArgsVersion3.
    write_u32(data, 4, virt_base);
    write_u32(data, 8, phys_base);
    write_u32(data, 12, mem_size);
    write_u32(data, 16, top_of_kernel_data);
    if (video) {
        write_u32(data, 20, video->base_address);
        write_u32(data, 24, video->display);
        write_u32(data, 28, video->row_bytes);
        write_u32(data, 32, video->width);
        write_u32(data, 36, video->height);
        write_u32(data, 40, video->depth);
    }
    write_u32(data, 44, 0); // Unknown machine type.
    write_u32(data, 48, device_tree_p);
    write_u32(data, 52, device_tree_length);
    const size_t length = std::min<size_t>(command_line.size(), 255);
    for (size_t i = 0; i < length; ++i) data[56 + i] = static_cast<uint8_t>(command_line[i]);
    write_u32(data, 312, 0); // bootFlags
    write_u32(data, 316, mem_size); // memSizeActual
    return data;
}

} }
