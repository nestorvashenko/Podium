// was KernelBootstrap.swift
#ifndef PODIUM_EMULATOR_BOOT_KERNEL_BOOTSTRAP_H
#define PODIUM_EMULATOR_BOOT_KERNEL_BOOTSTRAP_H

#include "memory.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace podium {
namespace emulator {

/// Does what iBoot does before jumping to the kernel: fills in device-tree
/// properties the kernel can't boot without, backs the SoC's peripheral
/// windows, loads the kernel into DRAM, and lays out boot_args, the device
/// tree and the pram region after it, all per GuestMemoryLayout.
///
/// Callers should register peripherals with real behavior on `bus` *before*
/// calling prepare: the plain-storage backing added here goes after them,
/// and the bus gives each access to the first region that accepts it.
class KernelBootstrap {
public:
    struct Prepared {
        /// All 16 registers the CPU starts with: physical entry point in
        /// pc, and r0 pointing at boot_args (physical — the MMU is off).
        std::vector<uint32_t> initial_registers;
        uint32_t boot_args_address = 0;
        /// 0 when no device tree was supplied (see has_device_tree).
        uint32_t device_tree_address = 0;
        uint32_t device_tree_length = 0;
        uint32_t memory_size_given_to_kernel = 0;
        /// The panic-log region (/pram), physical.
        uint32_t pram_address = 0;
        uint32_t pram_size = 0;
        /// 0 when no RAM disk was requested (see has_ram_disk).
        uint32_t ram_disk_address = 0;
        bool has_device_tree = false;
        bool has_ram_disk = false;

        uint32_t entry_point() const { return initial_registers[15]; }
        uint32_t entryPoint() const { return entry_point(); }
    };

    /// Wraps each plain-storage peripheral region before it is added (a
    /// tracing wrapper, for instance). The default passes it through.
    typedef std::function<std::shared_ptr<MemoryBus>(std::shared_ptr<FlatPhysicalMemory>)>
        PeripheralBacking;

    static const uint32_t PramSize = 0x1000;
    /// 1 MB: a section boundary for the guest and a multiple of any host
    /// page size, so the RAM disk image can be mapped straight from a file.
    static const uint32_t RamDiskAlignment = 0x10'0000;

    /// Boot arguments used with a root RAM disk: see the Swift source for
    /// why AMFI's checks and the FIPS power-on self-test are disabled.
    static const char* ram_disk_boot_arguments() {
        return "rd=md0 amfi_get_out_of_my_way=1 amfi_allow_any_signature=1 "
               "cs_enforcement_disable=1 fips_mode=0 -v";
    }

    /// iBoot leaves the CLCD controller running with this state.
    static const uint32_t CLCDSecondaryWindow = 0x8920'0000;
    static const uint32_t DisplayPipe = 0x8900'0000;

    /// Full behaviour: register plain-storage peripheral windows on `bus`
    /// before loading the kernel. `ram_disk_size == 0` means no RAM disk;
    /// `boot_arguments == nullptr` means use the RAM-disk defaults when a
    /// RAM disk was requested, otherwise an empty command line.
    static Prepared prepare(const std::vector<uint8_t>& kernel,
                            const std::vector<uint8_t>& device_tree,
                            SegmentedMemoryBus& bus,
                            uint64_t ram_disk_size = 0,
                            const std::string* boot_arguments = nullptr,
                            PeripheralBacking peripheral_backing = PeripheralBacking());

    /// Callers with a flat bus (no peripheral windows to add) can use this
    /// overload; boot_args, the device tree, pram and the kernel are still
    /// laid out identically.
    static Prepared prepare(const std::vector<uint8_t>& kernel,
                            const std::vector<uint8_t>& device_tree,
                            MemoryBus& bus,
                            uint64_t ram_disk_size = 0);
};

} // namespace emulator
} // namespace podium

#endif // PODIUM_EMULATOR_BOOT_KERNEL_BOOTSTRAP_H
