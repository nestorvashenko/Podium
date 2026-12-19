// was UIKitArtwork.swift
#include "uikit_artwork.h"

#include "root_filesystem_builder.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace podium {
namespace firmware {

UIKitArtworkError::UIKitArtworkError(Kind kind, const std::string& detail)
    : FriendlyError("Podium couldn't update the guest's UIKit artwork.", detail), kind_(kind) {}

namespace {

uint64_t word(const std::vector<uint8_t>& bytes, size_t offset) {
    return uint64_t(bytes.at(offset)) | (uint64_t(bytes.at(offset + 1)) << 8) |
           (uint64_t(bytes.at(offset + 2)) << 16) | (uint64_t(bytes.at(offset + 3)) << 24);
}

uint64_t half(const std::vector<uint8_t>& bytes, size_t offset) {
    return uint64_t(bytes.at(offset)) | (uint64_t(bytes.at(offset + 1)) << 8);
}

void put(std::vector<uint8_t>& bytes, uint64_t value, size_t offset, size_t size) {
    for (size_t byte = 0; byte < size; ++byte)
        bytes[offset + byte] = static_cast<uint8_t>(value >> (8 * byte));
}

}  // namespace

void UIKitArtwork::tile(const std::string& name, const std::string& path,
                        size_t width, size_t height, RootFilesystemBuilder& builder) {
    std::vector<uint8_t> bytes = builder.contents_of(path);
    if (bytes.size() < 8) throw UIKitArtworkError(UIKitArtworkError::Kind::Malformed, path);
    const uint64_t count = word(bytes, 0);
    const uint64_t descriptors = word(bytes, 4);
    if (count == 0 || count > bytes.size() ||
        8 + 4 * count > bytes.size() ||
        descriptors > bytes.size() || 12 * count > bytes.size() - descriptors)
        throw UIKitArtworkError(UIKitArtworkError::Kind::Malformed, path);

    std::vector<uint8_t> wanted(name.begin(), name.end());
    wanted.push_back(0);
    for (uint64_t index = 0; index < count; ++index) {
        const uint64_t name_offset = word(bytes, 8 + 4 * static_cast<size_t>(index));
        if (name_offset > bytes.size() || wanted.size() > bytes.size() - name_offset ||
            !std::equal(wanted.begin(), wanted.end(), bytes.begin() + name_offset))
            continue;
        const size_t descriptor = static_cast<size_t>(descriptors + 12 * index);
        const uint64_t tile_width = half(bytes, descriptor + 4);
        const uint64_t tile_height = half(bytes, descriptor + 6);
        const uint64_t pixels = word(bytes, descriptor + 8);
        if (tile_width == 0 || tile_height == 0 ||
            width % tile_width != 0 || height % tile_height != 0 ||
            width > 0xFFFF || height > 0xFFFF ||
            pixels > bytes.size() || tile_width * tile_height * 4 > bytes.size() - pixels)
            throw UIKitArtworkError(UIKitArtworkError::Kind::Malformed, name);

        std::vector<uint8_t> tiled(width * height * 4, 0);
        for (size_t y = 0; y < height; ++y) {
            for (size_t x = 0; x < width; ++x) {
                const size_t from = static_cast<size_t>(
                    pixels + ((y % tile_height) * tile_width + x % tile_width) * 4);
                const size_t to = (y * width + x) * 4;
                for (size_t byte = 0; byte < 4; ++byte) tiled[to + byte] = bytes[from + byte];
            }
        }
        while (bytes.size() % 16 != 0) bytes.push_back(0);
        const uint64_t moved = bytes.size();
        bytes.insert(bytes.end(), tiled.begin(), tiled.end());
        put(bytes, width, descriptor + 4, 2);
        put(bytes, height, descriptor + 6, 2);
        put(bytes, moved, descriptor + 8, 4);
        builder.replace_contents(path, bytes);
        return;
    }
    throw UIKitArtworkError(UIKitArtworkError::Kind::MissingImage, name);
}

}  // namespace firmware
}  // namespace podium
