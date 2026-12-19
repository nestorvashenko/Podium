// was GuestAccommodations.swift
#ifndef PODIUM_EMULATOR_BOOT_GUEST_ACCOMMODATIONS_H
#define PODIUM_EMULATOR_BOOT_GUEST_ACCOMMODATIONS_H

#include "arm7_cpu.h"

#include <cstdint>

namespace podium {
namespace emulator {

/// Where the emulated iPod can't be what iOS expects of its storage, the
/// few system calls that would fail because of it are answered here.
class GuestAccommodations {
public:
    static const uint32_t FcntlSyscall = 92;
    static const uint32_t SetProtectionClass = 64; // F_SETPROTECTIONCLASS

    /// Swift's filter returned `nil` for calls it didn't claim, leaving the
    /// normal SVC path to run them. ARMv7CPU::SVCFilter can only return a
    /// uint32_t, so unhandled calls produce this sentinel; the CPU's SVC
    /// dispatch must check it instead of treating it as a syscall result.
    static const uint32_t NotHandled = 0xFFFFFFFFu;

    static bool is_fcntl_set_protection_class(uint32_t syscall_number, uint32_t command) {
        return syscall_number == FcntlSyscall && command == SetProtectionClass;
    }

    /// The raw filter, usable directly as an ARMv7CPU::SVCFilter.
    static uint32_t svc_filter(ARMv7CPU* cpu);

    /// Installs the filter on `cpu`, chaining any filter already installed.
    static void install(ARMv7CPU& cpu);
};

inline void install_guest_accommodations(ARMv7CPU& cpu) { GuestAccommodations::install(cpu); }

} // namespace emulator
} // namespace podium

#endif // PODIUM_EMULATOR_BOOT_GUEST_ACCOMMODATIONS_H
