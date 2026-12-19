#ifndef PODIUM_FIRMWARE_ROOTFS_UIKIT_ARTWORK_H
#define PODIUM_FIRMWARE_ROOTFS_UIKIT_ARTWORK_H

// was UIKitArtwork.swift
//
// UIKit's `.artwork` files: a little-endian image count and descriptor table
// offset, NUL-terminated names and 12-byte descriptors (flags, width, height,
// pixel offset). UIKit maps the file and uses those offsets directly, so an
// image can be moved to the end without touching the others.

#include "podium_shared.h"

#include <cstddef>
#include <cstdint>
#include <string>

namespace podium {
namespace firmware {

class RootFilesystemBuilder;

class UIKitArtworkError : public FriendlyError {
public:
    enum class Kind { Malformed, MissingImage };
    UIKitArtworkError(Kind kind, const std::string& detail);
    Kind kind() const { return kind_; }

private:
    Kind kind_;
};

class UIKitArtwork {
public:
    /// Replaces `name` with itself repeated out to width x height pixels
    /// (which must be whole multiples of the tile size).
    static void tile(const std::string& name, const std::string& path,
                     size_t width, size_t height, RootFilesystemBuilder& builder);
};

}  // namespace firmware
}  // namespace podium

#endif  // PODIUM_FIRMWARE_ROOTFS_UIKIT_ARTWORK_H
