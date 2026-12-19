#ifndef PODIUM_FIRMWARE_ROOTFS_BINARY_PLIST_H
#define PODIUM_FIRMWARE_ROOTFS_BINARY_PLIST_H

// The plist reader in cpp/platform/plist.h has no writer; the root filesystem
// recipe needs to rewrite existing plists and create new binary ones (Swift
// used PropertyListSerialization.data(fromPropertyList:format: .binary)).

#include "plist.h"

#include <cstdint>
#include <vector>

namespace podium {
namespace firmware {

/// Serializes a PlistValue tree as a bplist00 stream.  Null values are
/// written as the binary null object; integers use at most 8 bytes, strings
/// are ASCII when possible and UTF-16BE otherwise.  Keys of a dictionary are
/// written in lexical order, as Apple's serializer does.
std::vector<uint8_t> write_binary_plist(const platform::PlistValue& value);

}  // namespace firmware
}  // namespace podium

#endif  // PODIUM_FIRMWARE_ROOTFS_BINARY_PLIST_H
