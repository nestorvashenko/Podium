// was KernelcacheExtractor.swift
#ifndef PODIUM_FIRMWARE_BOOT_KERNELCACHE_EXTRACTOR_H
#define PODIUM_FIRMWARE_BOOT_KERNELCACHE_EXTRACTOR_H

#include <filesystem>
#include <string>
#include <vector>

namespace podium {
namespace firmware {

/// Produces a ready-to-load kernel Mach-O from a stored IPSW: locate the
/// kernelcache (the path BuildManifest.plist declared at import time),
/// unwrap its IMG3 container, decrypt if necessary, and decompress.
///
/// Decryption only ever succeeds for Podium's one reference firmware; see
/// reference_firmware_keys.h for why that is a deliberate scope boundary.
class KernelcacheExtractor {
public:
    /// Reads BuildManifest.plist from `ipsw` to find the declared
    /// KernelCache path and decide whether the reference keys may be used.
    static std::vector<uint8_t> extract(const std::filesystem::path& ipsw);

    /// Same pipeline with the facts already known by the importer:
    /// `entry_name` is the manifest-declared path inside the IPSW and
    /// `is_compatible` is FirmwareCompatibilityChecker's verdict.
    static std::vector<uint8_t> extract(const std::filesystem::path& ipsw,
                                        const std::string& entry_name,
                                        bool is_compatible);
};

/// Convenience free function with the same behaviour as the one-argument
/// KernelcacheExtractor::extract.
inline std::vector<uint8_t> extract_kernel_macho(const std::filesystem::path& ipsw) {
    return KernelcacheExtractor::extract(ipsw);
}

} // namespace firmware
} // namespace podium

#endif // PODIUM_FIRMWARE_BOOT_KERNELCACHE_EXTRACTOR_H
