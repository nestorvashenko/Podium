#ifndef PODIUM_FIRMWARE_ROOTFS_DECMPFS_H
#define PODIUM_FIRMWARE_ROOTFS_DECMPFS_H

// was Decmpfs.swift
//
// HFS+ transparent compression: an empty data fork and a
// `com.apple.decmpfs` attribute describing the real contents.

#include "hfsplus_volume.h"

#include <cstdint>
#include <functional>
#include <vector>

namespace podium {
namespace firmware {
namespace decmpfs {

constexpr const char* attribute_name = "com.apple.decmpfs";

/// Decompresses a decmpfs attribute.  `resource_fork` is only called for
/// type 4 (one zlib stream per 64 KiB block, stored in the resource fork).
std::vector<uint8_t> decompress(
    const std::vector<uint8_t>& attribute,
    const std::function<std::vector<uint8_t>()>& resource_fork);

}  // namespace decmpfs
}  // namespace firmware
}  // namespace podium

#endif  // PODIUM_FIRMWARE_ROOTFS_DECMPFS_H
