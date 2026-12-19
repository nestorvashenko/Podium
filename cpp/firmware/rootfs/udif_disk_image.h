#ifndef PODIUM_FIRMWARE_ROOTFS_UDIF_DISK_IMAGE_H
#define PODIUM_FIRMWARE_ROOTFS_UDIF_DISK_IMAGE_H

// was UDIFDiskImage.swift
//
// Reads one HFS partition of a UDIF (.dmg) image, and decrypts the
// `encrcdsa` v2 container iOS wraps those images in.  Apple's
// Compression.framework and CommonCrypto are replaced with zlib and
// OpenSSL EVP/HMAC.

#include "hfsplus_volume.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace podium {
namespace firmware {

/// was `enum DiskImageError`
class DiskImageError : public FriendlyError {
public:
    enum class Kind { NotUDIF, NoHFSPartition, UnsupportedChunk, Corrupt };

    DiskImageError(Kind kind, const std::string& detail);
    Kind kind() const { return kind_; }

private:
    Kind kind_;
};

/// A block of sectors in an image's `mish` chunk table.
struct UDIFChunk {
    uint32_t type = 0;
    uint64_t first_sector = 0;
    uint64_t sector_count = 0;
    uint64_t data_offset = 0;
    uint64_t data_length = 0;
};

/// Reads one partition of a UDIF disk image as a flat run of bytes.
class UDIFDiskImage : public VolumeByteSource {
public:
    static constexpr uint64_t sector_size = 512;
    static constexpr uint32_t zlib_chunk = 0x80000005;
    static constexpr uint32_t raw_chunk = 0x00000001;
    static constexpr uint32_t comment_chunk = 0x7FFFFFFE;
    static constexpr uint32_t terminator_chunk = 0xFFFFFFFF;

    static bool is_zero_chunk(uint32_t type) { return type == 0x00000000 || type == 0x00000002; }

    explicit UDIFDiskImage(const std::filesystem::path& path,
                           const std::string& partition_name_containing = "Apple_HFS");

    std::vector<uint8_t> readBytes(size_t count, uint64_t offset) override;

    const std::vector<UDIFChunk>& chunks() const { return chunks_; }
    const std::string& partition_name() const { return partition_name_; }
    uint64_t length() const { return length_; }

private:
    std::vector<uint8_t> read_at(uint64_t offset, size_t count) const;
    int chunk_index_containing(uint64_t sector) const;
    std::vector<uint8_t> decoded(size_t index);

    mutable std::ifstream file_;
    std::vector<UDIFChunk> chunks_;
    std::string partition_name_;
    uint64_t length_ = 0;
    /// Most recently used decoded chunks at the back (was `cache`).
    std::vector<std::pair<size_t, std::vector<uint8_t>>> cache_;
};

/// Errors from EncryptedDiskImageDecryptor.
class EncryptedDiskImageError : public FriendlyError {
public:
    enum class Kind { NotEncrypted, BadKey, CryptoFailed };

    EncryptedDiskImageError(Kind kind, const std::string& detail);
    Kind kind() const { return kind_; }

private:
    Kind kind_;
};

/// Decrypts an `encrcdsa` (version 2) image as a stream.  The 36-byte key
/// is a 16-byte AES-128 key followed by a 20-byte HMAC-SHA1 key; each
/// block's IV is the first 16 bytes of HMAC-SHA1(hmacKey, blockNumber BE).
class EncryptedDiskImageDecryptor {
public:
    using Output = std::function<void(const std::vector<uint8_t>&)>;

    explicit EncryptedDiskImageDecryptor(const std::vector<uint8_t>& key, Output output);

    void feed(const uint8_t* bytes, size_t count);
    void feed(const std::vector<uint8_t>& bytes) { feed(bytes.data(), bytes.size()); }

    bool is_complete() const { return header_parsed_ && remaining_ == 0; }

private:
    void decrypt_block(const uint8_t* cipher, uint8_t* plain);
    std::vector<uint8_t> mac_for(const uint8_t* data, size_t length) const;

    std::vector<uint8_t> aes_key_;
    std::vector<uint8_t> hmac_key_;
    Output output_;
    std::vector<uint8_t> pending_;
    uint64_t consumed_ = 0;
    bool header_parsed_ = false;
    size_t block_size_ = 0;
    uint64_t data_offset_ = 0;
    uint64_t remaining_ = 0;
    uint32_t block_number_ = 0;
};

}  // namespace firmware
}  // namespace podium

#endif  // PODIUM_FIRMWARE_ROOTFS_UDIF_DISK_IMAGE_H
