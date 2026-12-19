// was ReferenceFirmwareKeys.swift
#ifndef PODIUM_FIRMWARE_BOOT_REFERENCE_FIRMWARE_KEYS_H
#define PODIUM_FIRMWARE_BOOT_REFERENCE_FIRMWARE_KEYS_H

#include <cstdint>
#include <utility>
#include <vector>

namespace podium {
namespace firmware {

/// AES key/IV for one component of Podium's single reference firmware
/// (iPod4,1 / iOS 6.1.6 / 10B500).
///
/// The hexadecimal strings below are copied verbatim from the Swift source;
/// they come from TheAppleWiki's published, CC BY-SA firmware key research
/// ("Keys:BrightonMaps 10B500 (iPod4,1)") for that one obsolete build. They
/// are not derived, guessed, or extracted by Podium, and they do not
/// generalize: another firmware needs its own published key or cannot be
/// decrypted here at all.
struct ComponentKey {
    std::vector<uint8_t> key;
    std::vector<uint8_t> iv;
};

extern const char* const kKernelcacheKeyHex;
extern const char* const kKernelcacheIVHex;
extern const char* const kDeviceTreeKeyHex;
extern const char* const kDeviceTreeIVHex;
/// 16-byte AES key followed by the 20-byte HMAC-SHA1 key ("encrcdsa").
extern const char* const kRootFilesystemKeyHex;

class ReferenceFirmwareKeys {
public:
    using KeyStrings = std::pair<const char*, const char*>; // { key hex, IV hex }

    /// Hex strings exactly as they appear in the Swift reference.
    static KeyStrings kernelcache_hex();
    static KeyStrings device_tree_hex();
    static const char* root_filesystem_hex() { return kRootFilesystemKeyHex; }

    /// Hex strings decoded into bytes; results are cached for the process.
    static const ComponentKey& kernelcache();
    static const ComponentKey& device_tree();
    static const std::vector<uint8_t>& root_filesystem();
};

} // namespace firmware
} // namespace podium

#endif // PODIUM_FIRMWARE_BOOT_REFERENCE_FIRMWARE_KEYS_H
