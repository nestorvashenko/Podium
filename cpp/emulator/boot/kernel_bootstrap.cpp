// was KernelBootstrap.swift
#include "kernel_bootstrap.h"

#include "boot_args_builder.h"
#include "device_tree_memory_map.h"
#include "device_tree_patcher.h"
#include "guest_memory_layout.h"
#include "kernelcache_patcher.h"
#include "macho_loader.h"
#include "podium_shared.h"

#include <algorithm>
#include <limits>
#include <stdexcept>
#include <utility>

namespace podium {
namespace emulator {

const uint32_t KernelBootstrap::PramSize;
const uint32_t KernelBootstrap::RamDiskAlignment;
const uint32_t KernelBootstrap::CLCDSecondaryWindow;
const uint32_t KernelBootstrap::DisplayPipe;

namespace {

uint32_t align(uint32_t value, uint32_t alignment) {
    return (value + alignment - 1) & ~(alignment - 1);
}

/// iBoot brings the LCD up for the boot logo and leaves the CLCD controller
/// running; AppleCLCD refuses to load otherwise. The display pipe must also
/// still show layer 1, or every framebuffer reports a 0x0 display.
void leave_display_controller_running(MemoryBus& bus) {
    const uint32_t width = GuestMemoryLayout::FramebufferWidth;
    const uint32_t height = GuestMemoryLayout::FramebufferHeight;
    bus.write_word32((height << 16) | width, KernelBootstrap::CLCDSecondaryWindow + 0x60);
    bus.write_word32(1, KernelBootstrap::CLCDSecondaryWindow + 0x50);
    // Layer 1, as openiBoot's A4 clcd.c programs a window: enabled, 32-bit
    // pixels, the boot framebuffer, its stride, and the window.
    bus.write_word32(1, KernelBootstrap::DisplayPipe + 0x5040);
    bus.write_word32(GuestMemoryLayout::FramebufferPhysicalAddress,
                     KernelBootstrap::DisplayPipe + 0x5044);
    bus.write_word32((GuestMemoryLayout::FramebufferRowBytes & ~uint32_t(0x3F)) | 2,
                     KernelBootstrap::DisplayPipe + 0x5048);
    bus.write_word32(0, KernelBootstrap::DisplayPipe + 0x5050);
    bus.write_word32((width << 16) | height, KernelBootstrap::DisplayPipe + 0x5060);
    bus.write_word32(1 << 9, KernelBootstrap::DisplayPipe + 0x1038);
}

KernelBootstrap::Prepared prepare_impl(const std::vector<uint8_t>& kernel,
                                       const std::vector<uint8_t>& device_tree,
                                       MemoryBus& bus,
                                       SegmentedMemoryBus* segmented,
                                       uint64_t ram_disk_size,
                                       const std::string* boot_arguments,
                                       KernelBootstrap::PeripheralBacking peripheral_backing) {
    KernelBootstrap::Prepared result;
    std::vector<uint8_t> tree = device_tree;
    const bool has_tree = !tree.empty();

    if (has_tree) {
        // Before any layout below: the clock patch grows the tree.
        firmware::DeviceTreePatcher::patch_clock_placeholders(tree);
        firmware::DeviceTreePatcher::patch_nvram_proxy_data(tree);
        firmware::DeviceTreePatcher::patch_clock_frequencies(tree);
        firmware::DeviceTreePatcher::set_lcd_panel_id(tree);
        firmware::DeviceTreePatcher::set_dot_pitch(tree);
        firmware::DeviceTreePatcher::set_display_scale(tree);
        firmware::DeviceTreePatcher::set_vram(tree, GuestMemoryLayout::FramebufferPhysicalAddress,
                                              GuestMemoryLayout::FramebufferSize);

        const std::vector<firmware::DeviceTreeRegion> regions =
            firmware::DeviceTreeMemoryMap::peripheral_regions(
                tree, GuestMemoryLayout::ram_physical_range(),
                std::vector<firmware::DeviceTreeMemoryMap::AddressRange>{
                    GuestMemoryLayout::low_sram_range()});
        if (segmented) {
            const KernelBootstrap::PeripheralBacking backing = peripheral_backing
                ? peripheral_backing
                : [](std::shared_ptr<FlatPhysicalMemory> memory) -> std::shared_ptr<MemoryBus> {
                      return memory;
                  };
            for (size_t i = 0; i < regions.size(); ++i) {
                auto memory = std::make_shared<FlatPhysicalMemory>(
                    static_cast<size_t>(regions[i].size), regions[i].address);
                segmented->add_region(backing(std::move(memory)));
            }
        } else {
            log_message(LogCategory::Emulator,
                        "KernelBootstrap: bus is not segmented; device-tree peripheral "
                        "windows were not registered");
        }
        leave_display_controller_running(bus);
    }

    const bool has_ram_disk = ram_disk_size != 0;
    if (ram_disk_size > std::numeric_limits<uint32_t>::max()) {
        throw std::length_error("KernelBootstrap: RAM disk does not fit in guest physical memory");
    }

    std::vector<uint8_t> macho = kernel;
    firmware::KernelcachePatcher::skip_backlight_search(macho);
    const LoadedKernelImage image = MachOLoader::load(
        macho, bus, &GuestMemoryLayout::physical_from_kernel_virtual);

    // Each component on its own page after the kernel, as iBoot does;
    // top_of_kernel_data covers them all. It goes straight into TTBR0 in
    // the kernel's start code, whose low 14 bits are ignored — hence the
    // 16 KB alignment.
    const uint32_t boot_args_address = align(image.highest_address_used, 0x1000);
    const uint32_t device_tree_address =
        align(boot_args_address + static_cast<uint32_t>(BootArgsBuilder::StructSize), 0x1000);
    // The RAM disk entry grows the tree, so add it before the tree's length
    // is final; its address only depends on where the tree starts, with
    // slack for the entry itself.
    uint32_t ram_disk_address = 0;
    if (has_ram_disk) {
        ram_disk_address = align(device_tree_address + static_cast<uint32_t>(tree.size()) +
                                     0x1000 + KernelBootstrap::PramSize,
                                 KernelBootstrap::RamDiskAlignment);
    }
    if (has_ram_disk && has_tree) {
        firmware::DeviceTreePatcher::add_ram_disk(tree, ram_disk_address,
                                                  static_cast<uint32_t>(ram_disk_size));
        firmware::DeviceTreePatcher::disable_secure_root_check(tree);
        firmware::DeviceTreePatcher::enable_debugging(tree);
        firmware::DeviceTreePatcher::mark_no_effaceable_storage(tree);
    }
    const uint32_t device_tree_length = static_cast<uint32_t>(tree.size());
    const uint32_t pram_address = align(device_tree_address + device_tree_length, 0x1000);
    if (has_tree) {
        firmware::DeviceTreePatcher::patch_pram_region(tree, pram_address,
                                                       KernelBootstrap::PramSize);
    }

    uint32_t static_end = pram_address + KernelBootstrap::PramSize;
    if (has_ram_disk) {
        if (ram_disk_address < static_end) {
            throw std::logic_error("KernelBootstrap: RAM disk overlaps the device tree");
        }
        static_end = ram_disk_address + static_cast<uint32_t>(ram_disk_size);
    }
    const uint32_t top_of_kernel_data = align(static_end, 0x4000);

    // The framebuffer sits at the top of DRAM; like iBoot's display
    // carve-out, it is left out of the memory given to the kernel so the VM
    // system never hands those pages out as ordinary RAM.
    const uint32_t memory_size =
        (GuestMemoryLayout::FramebufferPhysicalAddress - GuestMemoryLayout::RAMPhysicalBase) &
        ~uint32_t(0xF'FFFF);

    // deviceTreeP is a kernel virtual address; everything else is physical.
    // v_display 1 is iBoot's convention for the main LCD.
    const BootVideoInfo video = {
        GuestMemoryLayout::FramebufferPhysicalAddress, /* base_address */
        1,                                             /* display */
        GuestMemoryLayout::FramebufferRowBytes,        /* row_bytes */
        GuestMemoryLayout::FramebufferWidth,           /* width */
        GuestMemoryLayout::FramebufferHeight,          /* height */
        32,                                            /* depth */
    };
    const std::string command_line = boot_arguments
        ? *boot_arguments
        : (has_ram_disk ? KernelBootstrap::ram_disk_boot_arguments() : "");
    const std::vector<uint8_t> boot_args = BootArgsBuilder::build(
        GuestMemoryLayout::KernelVirtualBase, GuestMemoryLayout::RAMPhysicalBase,
        memory_size, top_of_kernel_data,
        has_tree ? GuestMemoryLayout::kernel_virtual_from_physical(device_tree_address) : 0,
        device_tree_length, command_line, &video);

    bus.write_bytes(boot_args.data(), boot_args.size(), boot_args_address);
    if (has_tree) bus.write_bytes(tree.data(), tree.size(), device_tree_address);

    result.initial_registers = image.initial_registers;
    result.initial_registers[0] = boot_args_address;
    result.boot_args_address = boot_args_address;
    result.device_tree_address = has_tree ? device_tree_address : 0;
    result.device_tree_length = device_tree_length;
    result.memory_size_given_to_kernel = memory_size;
    result.pram_address = pram_address;
    result.pram_size = KernelBootstrap::PramSize;
    result.ram_disk_address = has_ram_disk ? ram_disk_address : 0;
    result.has_device_tree = has_tree;
    result.has_ram_disk = has_ram_disk;
    return result;
}

} // namespace

KernelBootstrap::Prepared KernelBootstrap::prepare(
    const std::vector<uint8_t>& kernel, const std::vector<uint8_t>& device_tree,
    SegmentedMemoryBus& bus, uint64_t ram_disk_size, const std::string* boot_arguments,
    PeripheralBacking peripheral_backing) {
    return prepare_impl(kernel, device_tree, bus, &bus, ram_disk_size, boot_arguments,
                        std::move(peripheral_backing));
}

KernelBootstrap::Prepared KernelBootstrap::prepare(const std::vector<uint8_t>& kernel,
                                                   const std::vector<uint8_t>& device_tree,
                                                   MemoryBus& bus, uint64_t ram_disk_size) {
    return prepare_impl(kernel, device_tree, bus, nullptr, ram_disk_size, nullptr,
                        PeripheralBacking());
}

} // namespace emulator
} // namespace podium
