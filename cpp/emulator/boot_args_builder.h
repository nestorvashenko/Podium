#ifndef PODIUM_BOOT_ARGS_BUILDER_H
#define PODIUM_BOOT_ARGS_BUILDER_H

#include <cstdint>
#include <string>
#include <vector>

namespace podium { namespace emulator {

struct BootVideoInfo {
    uint32_t base_address, display, row_bytes, width, height, depth;
};

struct BootArgsBuilder {
    static const size_t StructSize = 320;
    static std::vector<uint8_t> build(uint32_t virt_base, uint32_t phys_base,
                                      uint32_t mem_size, uint32_t top_of_kernel_data,
                                      uint32_t device_tree_p, uint32_t device_tree_length,
                                      const std::string& command_line = std::string(),
                                      const BootVideoInfo* video = nullptr);
};

} }
#endif
