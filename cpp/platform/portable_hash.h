#ifndef PODIUM_PLATFORM_PORTABLE_HASH_H
#define PODIUM_PLATFORM_PORTABLE_HASH_H

// Portable fallbacks for SHA-256/SHA-1/MD5.  Used when OpenSSL is not
// available (notably the Windows build, where libcrypto is not present).

#include <array>
#include <cstdint>
#include <cstddef>
#include <string>
#include <vector>

namespace podium {
namespace platform {

class SHA256 {
public:
    SHA256();
    void update(const void* data, size_t length);
    void finalize(uint8_t digest[32]);
    std::array<uint8_t, 32> final_digest();
private:
    uint32_t state_[8];
    uint64_t length_ = 0;
    uint8_t buffer_[64];
    size_t buffer_size_ = 0;
    void process_block(const uint8_t block[64]);
};

std::array<uint8_t, 32> sha256(const void* data, size_t length);
std::string sha256_hex(const void* data, size_t length);
std::string sha256_hex_of_file(const std::string& path);

class SHA1 {
public:
    SHA1();
    void update(const void* data, size_t length);
    void finalize(uint8_t digest[20]);
private:
    uint32_t state_[5];
    uint64_t length_ = 0;
    uint8_t buffer_[64];
    size_t buffer_size_ = 0;
    void process_block(const uint8_t block[64]);
};

std::array<uint8_t, 20> sha1(const void* data, size_t length);
std::string sha1_hex(const void* data, size_t length);
std::string sha1_hex_of_file(const std::string& path);

} // namespace platform
} // namespace podium

#endif
