// was GuestAccommodations.swift
#include "guest_accommodations.h"

#include <mutex>
#include <unordered_map>
#include <unordered_set>

namespace podium {
namespace emulator {

const uint32_t GuestAccommodations::FcntlSyscall;
const uint32_t GuestAccommodations::SetProtectionClass;
const uint32_t GuestAccommodations::NotHandled;

namespace {

// One set of filters per CPU instance, so re-installing never wraps our own
// filter (which would recurse forever).
std::mutex g_filters_mutex;
std::unordered_map<uintptr_t, ARMv7CPU::SVCFilter> g_previous_filters;
std::unordered_set<uintptr_t> g_installed;

} // namespace

uint32_t GuestAccommodations::svc_filter(ARMv7CPU* cpu) {
    if (!cpu) return NotHandled;
    if (is_fcntl_set_protection_class(cpu->registers[12], cpu->registers[1])) {
        // Nothing on the RAM disk is encrypted, so setting a protection
        // class is a successful no-op here.
        return 0;
    }

    ARMv7CPU::SVCFilter previous = nullptr;
    {
        std::lock_guard<std::mutex> lock(g_filters_mutex);
        std::unordered_map<uintptr_t, ARMv7CPU::SVCFilter>::const_iterator found =
            g_previous_filters.find(reinterpret_cast<uintptr_t>(cpu));
        if (found != g_previous_filters.end()) previous = found->second;
    }
    return previous ? previous(cpu) : NotHandled;
}

void GuestAccommodations::install(ARMv7CPU& cpu) {
    const uintptr_t key = reinterpret_cast<uintptr_t>(&cpu);
    std::lock_guard<std::mutex> lock(g_filters_mutex);
    if (g_installed.find(key) != g_installed.end()) return;
    g_previous_filters[key] = cpu.userSupervisorCallFilter;
    g_installed.insert(key);
    cpu.userSupervisorCallFilter = &svc_filter;
}

} // namespace emulator
} // namespace podium
