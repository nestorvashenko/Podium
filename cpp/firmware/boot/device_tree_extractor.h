// was DeviceTreeExtractor.swift
#ifndef PODIUM_FIRMWARE_BOOT_DEVICE_TREE_EXTRACTOR_H
#define PODIUM_FIRMWARE_BOOT_DEVICE_TREE_EXTRACTOR_H

#include <filesystem>
#include <string>
#include <vector>

namespace podium {
namespace firmware {

/// Produces a ready-to-load Apple DeviceTree binary from a stored IPSW:
/// locate the device tree (the path BuildManifest.plist declared at import
/// time), unwrap its IMG3 container, and decrypt if necessary. There is no
/// decompression step, unlike the kernelcache. Like the kernelcache,
/// decryption only ever succeeds for Podium's one reference firmware.
class DeviceTreeExtractor {
public:
    /// Reads BuildManifest.plist from `ipsw` to find the declared
    /// DeviceTree path and decide whether the reference keys may be used.
    static std::vector<uint8_t> extract(const std::filesystem::path& ipsw);

    /// Same pipeline with the facts already known by the importer:
    /// `entry_name` is the manifest-declared path inside the IPSW and
    /// `is_compatible` is FirmwareCompatibilityChecker's verdict.
    static std::vector<uint8_t> extract(const std::filesystem::path& ipsw,
                                        const std::string& entry_name,
                                        bool is_compatible);
};

/// Convenience free function with the same behaviour as the one-argument
/// DeviceTreeExtractor::extract.
inline std::vector<uint8_t> extract_device_tree(const std::filesystem::path& ipsw) {
    return DeviceTreeExtractor::extract(ipsw);
}

} // namespace firmware
} // namespace podium

#endif // PODIUM_FIRMWARE_BOOT_DEVICE_TREE_EXTRACTOR_H
