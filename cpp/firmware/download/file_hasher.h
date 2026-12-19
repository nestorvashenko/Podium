#ifndef PODIUM_FIRMWARE_DOWNLOAD_FILE_HASHER_H
#define PODIUM_FIRMWARE_DOWNLOAD_FILE_HASHER_H

// was FileHasher.swift

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace podium {
namespace firmware {

// SHA-256 / SHA-1 via OpenSSL EVP (CryptoKit in the Swift original).

std::string sha256_hex(const uint8_t* data, size_t length);
std::string sha1_hex(const uint8_t* data, size_t length);
inline std::string sha256_hex(const std::vector<uint8_t>& data) {
    return sha256_hex(data.data(), data.size());
}
inline std::string sha1_hex(const std::vector<uint8_t>& data) {
    return sha1_hex(data.data(), data.size());
}

/// Streams a file through SHA-256 in 4 MiB chunks; IPSWs are hundreds of MB.
/// Throws FriendlyError when the file cannot be opened.
std::string sha256_file(const std::filesystem::path& path);
std::string sha1_file(const std::filesystem::path& path);

} // namespace firmware
} // namespace podium

#endif // PODIUM_FIRMWARE_DOWNLOAD_FILE_HASHER_H
