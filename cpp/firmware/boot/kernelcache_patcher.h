// was KernelcachePatcher.swift (Podium/Emulator/Boot)
#ifndef PODIUM_FIRMWARE_BOOT_KERNELCACHE_PATCHER_H
#define PODIUM_FIRMWARE_BOOT_KERNELCACHE_PATCHER_H

#include <cstdint>
#include <string>
#include <vector>

namespace podium {
namespace firmware {

/// Same-length edits to the kernelcache's own data, made in the copy loaded
/// into guest RAM. They patch the prelinked kexts' Info.plist XML in
/// __PRELINK_INFO, which the kernel parses at boot, so nothing else in the
/// image moves.
class KernelcachePatcher {
public:
    /// Personality prefix and the key that AppleCLCD uses to find its
    /// backlight. Both replacements keep the exact byte length.
    static const std::string& backlight_personality();
    static const std::string& backlight_matching_key();
    static const std::string& no_backlight_search_key();

    /// Renames BacklightMatching -> NoBacklightSearch in the one AppleCLCD
    /// personality. No-op when the pattern isn't present (other firmwares).
    static void skip_backlight_search(std::vector<uint8_t>& macho);

    /// Swift-style alias for the same edit.
    static void skipBacklightSearch(std::vector<uint8_t>& macho) { skip_backlight_search(macho); }
};

} // namespace firmware
} // namespace podium

#endif // PODIUM_FIRMWARE_BOOT_KERNELCACHE_PATCHER_H
