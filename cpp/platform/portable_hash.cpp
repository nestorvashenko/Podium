#include "portable_hash.h"
#include "platform_paths.h"

#include <algorithm>
#include <cstring>
#include <fstream>

namespace podium {
namespace platform {

// ============================================================================
// SHA-256 (FIPS 180-4)
// ============================================================================

namespace {

const uint32_t kK[64] = {
    0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u,
    0x923f82a4u, 0xab1c5ed5u, 0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u,
    0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u, 0xe49b69c1u, 0xefbe4786u,
    0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
    0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u,
    0x06ca6351u, 0x14292967u, 0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u,
    0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u, 0xa2bfe8a1u, 0xa81a664bu,
    0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
    0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au,
    0x5b9cca4fu, 0x682e6ff3u, 0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u,
    0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u
};

inline uint32_t rotr(uint32_t value, unsigned bits) {
    return (value >> bits) | (value << (32 - bits));
}

uint32_t read_be32(const uint8_t* p) {
    return (static_cast<uint32_t>(p[0]) << 24) | (static_cast<uint32_t>(p[1]) << 16) |
           (static_cast<uint32_t>(p[2]) << 8) | static_cast<uint32_t>(p[3]);
}

void write_be32(uint8_t* p, uint32_t value) {
    p[0] = static_cast<uint8_t>(value >> 24);
    p[1] = static_cast<uint8_t>(value >> 16);
    p[2] = static_cast<uint8_t>(value >> 8);
    p[3] = static_cast<uint8_t>(value);
}

void write_be64(uint8_t* p, uint64_t value) {
    write_be32(p, static_cast<uint32_t>(value >> 32));
    write_be32(p + 4, static_cast<uint32_t>(value));
}

} // namespace

SHA256::SHA256() {
    state_[0] = 0x6a09e667u; state_[1] = 0xbb67ae85u;
    state_[2] = 0x3c6ef372u; state_[3] = 0xa54ff53au;
    state_[4] = 0x510e527fu; state_[5] = 0x9b05688cu;
    state_[6] = 0x1f83d9abu; state_[7] = 0x5be0cd19u;
    length_ = 0;
    buffer_size_ = 0;
}

void SHA256::process_block(const uint8_t block[64]) {
    uint32_t w[64];
    for (int i = 0; i < 16; ++i) w[i] = read_be32(block + 4 * i);
    for (int i = 16; i < 64; ++i) {
        uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
        uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint32_t a = state_[0], b = state_[1], c = state_[2], d = state_[3];
    uint32_t e = state_[4], f = state_[5], g = state_[6], h = state_[7];
    for (int i = 0; i < 64; ++i) {
        uint32_t s1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25);
        uint32_t ch = (e & f) ^ (~e & g);
        uint32_t temp1 = h + s1 + ch + kK[i] + w[i];
        uint32_t s0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22);
        uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
        uint32_t temp2 = s0 + maj;
        h = g; g = f; f = e; e = d + temp1;
        d = c; c = b; b = a; a = temp1 + temp2;
    }
    state_[0] += a; state_[1] += b; state_[2] += c; state_[3] += d;
    state_[4] += e; state_[5] += f; state_[6] += g; state_[7] += h;
}

void SHA256::update(const void* data, size_t length) {
    auto bytes = static_cast<const uint8_t*>(data);
    length_ += length;
    while (length > 0) {
        size_t space = 64 - buffer_size_;
        size_t taken = std::min(space, length);
        std::memcpy(buffer_ + buffer_size_, bytes, taken);
        buffer_size_ += taken;
        bytes += taken;
        length -= taken;
        if (buffer_size_ == 64) {
            process_block(buffer_);
            buffer_size_ = 0;
        }
    }
}

void SHA256::finalize(uint8_t digest[32]) {
    uint64_t bit_length = length_ * 8;
    // Append 0x80, then zeros until 56 mod 64, then the 64-bit length.
    uint8_t one = 0x80;
    update(&one, 1);
    while (buffer_size_ != 56) {
        uint8_t zero = 0;
        update(&zero, 1);
    }
    uint8_t tail[8];
    write_be64(tail, bit_length);
    update(tail, 8);
    for (int i = 0; i < 8; ++i) write_be32(digest + 4 * i, state_[i]);
}

std::array<uint8_t, 32> SHA256::final_digest() {
    std::array<uint8_t, 32> out{};
    finalize(out.data());
    return out;
}

std::array<uint8_t, 32> sha256(const void* data, size_t length) {
    SHA256 hash;
    hash.update(data, length);
    return hash.final_digest();
}

std::string sha256_hex(const void* data, size_t length) {
    auto digest = sha256(data, length);
    std::string out;
    const char* hex = "0123456789abcdef";
    for (uint8_t byte : digest) {
        out.push_back(hex[byte >> 4]);
        out.push_back(hex[byte & 0x0F]);
    }
    return out;
}

std::string sha256_hex_of_file(const std::string& path) {
    SHA256 hash;
    std::ifstream file(path, std::ios::binary);
    if (!file) throw std::runtime_error("could not open file: " + path);
    uint8_t buffer[4096];
    while (file) {
        file.read(reinterpret_cast<char*>(buffer), sizeof(buffer));
        hash.update(buffer, static_cast<size_t>(file.gcount()));
    }
    auto digest = hash.final_digest();
    const char* hex = "0123456789abcdef";
    std::string out;
    for (uint8_t byte : digest) {
        out.push_back(hex[byte >> 4]);
        out.push_back(hex[byte & 0x0F]);
    }
    return out;
}

// ============================================================================
// SHA-1 (FIPS 180-4)
// ============================================================================

namespace {

uint32_t sha1_rotr(uint32_t value, unsigned bits) {
    return (value >> bits) | (value << (32 - bits));
}

} // namespace

SHA1::SHA1() {
    state_[0] = 0x67452301u;
    state_[1] = 0xEFCDAB89u;
    state_[2] = 0x98BADCFEu;
    state_[3] = 0x10325476u;
    state_[4] = 0xC3D2E1F0u;
    length_ = 0;
    buffer_size_ = 0;
}

void SHA1::process_block(const uint8_t block[64]) {
    uint32_t w[80];
    for (int i = 0; i < 16; ++i) w[i] = read_be32(block + 4 * i);
    for (int i = 16; i < 80; ++i) w[i] = sha1_rotr(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
    uint32_t a = state_[0], b = state_[1], c = state_[2], d = state_[3], e = state_[4];
    for (int i = 0; i < 80; ++i) {
        uint32_t f, k;
        if (i < 20) { f = (b & c) | (~b & d); k = 0x5A827999u; }
        else if (i < 40) { f = b ^ c ^ d; k = 0x6ED9EBA1u; }
        else if (i < 60) { f = (b & c) | (b & d) | (c & d); k = 0x8F1BBCDCu; }
        else { f = b ^ c ^ d; k = 0xCA62C1D6u; }
        uint32_t temp = sha1_rotr(a, 5) + f + e + k + w[i];
        e = d; d = c; c = sha1_rotr(b, 30); b = a; a = temp;
    }
    state_[0] += a; state_[1] += b; state_[2] += c; state_[3] += d; state_[4] += e;
}

void SHA1::update(const void* data, size_t length) {
    auto bytes = static_cast<const uint8_t*>(data);
    length_ += length;
    while (length > 0) {
        size_t space = 64 - buffer_size_;
        size_t taken = std::min(space, length);
        std::memcpy(buffer_ + buffer_size_, bytes, taken);
        buffer_size_ += taken;
        bytes += taken;
        length -= taken;
        if (buffer_size_ == 64) {
            process_block(buffer_);
            buffer_size_ = 0;
        }
    }
}

void SHA1::finalize(uint8_t digest[20]) {
    uint64_t bit_length = length_ * 8;
    uint8_t pad = 0x80;
    update(&pad, 1);
    while (buffer_size_ != 56) {
        uint8_t zero = 0;
        update(&zero, 1);
    }
    uint8_t tail[8];
    write_be64(tail, bit_length);
    update(tail, 8);
    for (int i = 0; i < 5; ++i) write_be32(digest + 4 * i, state_[i]);
}

std::array<uint8_t, 20> sha1(const void* data, size_t length) {
    SHA1 hash;
    hash.update(data, length);
    std::array<uint8_t, 20> out{};
    hash.finalize(out.data());
    return out;
}

std::string sha1_hex(const void* data, size_t length) {
    auto digest = sha1(data, length);
    const char* hex = "0123456789abcdef";
    std::string out;
    for (uint8_t byte : digest) {
        out.push_back(hex[byte >> 4]);
        out.push_back(hex[byte & 0x0F]);
    }
    return out;
}

std::string sha1_hex_of_file(const std::string& path) {
    SHA1 hash;
    std::ifstream file(path, std::ios::binary);
    if (!file) throw std::runtime_error("could not open file: " + path);
    uint8_t buffer[4096];
    while (file) {
        file.read(reinterpret_cast<char*>(buffer), sizeof(buffer));
        hash.update(buffer, static_cast<size_t>(file.gcount()));
    }
    std::array<uint8_t, 20> digest{};
    hash.finalize(digest.data());
    const char* hex = "0123456789abcdef";
    std::string out;
    for (uint8_t byte : digest) {
        out.push_back(hex[byte >> 4]);
        out.push_back(hex[byte & 0x0F]);
    }
    return out;
}

} // namespace platform
} // namespace podium
