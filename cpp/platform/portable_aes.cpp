#include "portable_aes.h"
#include "portable_hash.h"

#include <cstring>
#include <stdexcept>

namespace podium {
namespace platform {

namespace {

const uint8_t kSBox[256] = {
    0x63, 0x7c, 0x77, 0x7b, 0xf2, 0x6b, 0x6f, 0xc5, 0x30, 0x01, 0x67, 0x2b, 0xfe, 0xd7, 0xab, 0x76,
    0xca, 0x82, 0xc9, 0x7d, 0xfa, 0x59, 0x47, 0xf0, 0xad, 0xd4, 0xa2, 0xaf, 0x9c, 0xa4, 0x72, 0xc0,
    0xb7, 0xfd, 0x93, 0x26, 0x36, 0x3f, 0xf7, 0xcc, 0x34, 0xa5, 0xe5, 0xf1, 0x71, 0xd8, 0x31, 0x15,
    0x04, 0xc7, 0x23, 0xc3, 0x18, 0x96, 0x05, 0x9a, 0x07, 0x12, 0x80, 0xe2, 0xeb, 0x27, 0xb2, 0x75,
    0x09, 0x83, 0x2c, 0x1a, 0x1b, 0x6e, 0x5a, 0xa0, 0x52, 0x3b, 0xd6, 0xb3, 0x29, 0xe3, 0x2f, 0x84,
    0x53, 0xd1, 0x00, 0xed, 0x20, 0xfc, 0xb1, 0x5b, 0x6a, 0xcb, 0xbe, 0x39, 0x4a, 0x4c, 0x58, 0xcf,
    0xd0, 0xef, 0xaa, 0xfb, 0x43, 0x4d, 0x33, 0x85, 0x45, 0xf9, 0x02, 0x7f, 0x50, 0x3c, 0x9f, 0xa8,
    0x51, 0xa3, 0x40, 0x8f, 0x92, 0x9d, 0x38, 0xf5, 0xbc, 0xb6, 0xda, 0x21, 0x10, 0xff, 0xf3, 0xd2,
    0xcd, 0x0c, 0x13, 0xec, 0x5f, 0x97, 0x44, 0x17, 0xc4, 0xa7, 0x7e, 0x3d, 0x64, 0x5d, 0x19, 0x73,
    0x60, 0x81, 0x4f, 0xdc, 0x22, 0x2a, 0x90, 0x88, 0x46, 0xee, 0xb8, 0x14, 0xde, 0x5e, 0x0b, 0xdb,
    0xe0, 0x32, 0x3a, 0x0a, 0x49, 0x06, 0x24, 0x5c, 0xc2, 0xd3, 0xac, 0x62, 0x91, 0x95, 0xe4, 0x79,
    0xe7, 0xc8, 0x37, 0x6d, 0x8d, 0xd5, 0x4e, 0xa9, 0x6c, 0x56, 0xf4, 0xea, 0x65, 0x7a, 0xae, 0x08,
    0xba, 0x78, 0x25, 0x2e, 0x1c, 0xa6, 0xb4, 0xc6, 0xe8, 0xdd, 0x74, 0x1f, 0x4b, 0xbd, 0x8b, 0x8a,
    0x70, 0x3e, 0xb5, 0x66, 0x48, 0x03, 0xf6, 0x0e, 0x61, 0x35, 0x57, 0xb9, 0x86, 0xc1, 0x1d, 0x9e,
    0xe1, 0xf8, 0x98, 0x11, 0x69, 0xd9, 0x8e, 0x94, 0x9b, 0x1e, 0x87, 0xe9, 0xce, 0x55, 0x28, 0xdf,
    0x8c, 0xa1, 0x89, 0x0d, 0xbf, 0xe6, 0x42, 0x68, 0x41, 0x99, 0x2d, 0x0f, 0xb0, 0x54, 0xbb, 0x16
};

uint32_t be_read32(const uint8_t* p) {
    return (static_cast<uint32_t>(p[0]) << 24) | (static_cast<uint32_t>(p[1]) << 16) |
           (static_cast<uint32_t>(p[2]) << 8) | static_cast<uint32_t>(p[3]);
}
void be_write32(uint8_t* p, uint32_t value) {
    p[0] = static_cast<uint8_t>(value >> 24);
    p[1] = static_cast<uint8_t>(value >> 16);
    p[2] = static_cast<uint8_t>(value >> 8);
    p[3] = static_cast<uint8_t>(value);
}

} // namespace

bool aes_supported_key_size(size_t bytes) {
    return bytes == 16 || bytes == 24 || bytes == 32;
}

// Key expansion: produces `rounds*4` 32-bit words; state words use
// column-major byte order (state[c*4 + r]).
void aes_key_expansion(uint32_t* words, const uint8_t* key, int key_bytes) {
    const int nk = key_bytes / 4;
    const int rounds = nk + 6;
    static const uint8_t rcon[15] = { 0, 0x01, 0x02, 0x04, 0x08, 0x10, 0x20, 0x40, 0x80, 0x1b, 0x36, 0x6c, 0xd8, 0xab, 0x4d };
    for (int i = 0; i < nk; ++i) words[i] = be_read32(key + 4 * i);
    for (int i = nk; i < rounds * 4; ++i) {
        uint32_t temp = words[i - 1];
        if (i % nk == 0) {
            temp = ((temp << 8) | (temp >> 24)) & 0xFFFFFFFFu;
            uint8_t bytes[4];
            be_write32(bytes, temp);
            for (int j = 0; j < 4; ++j) bytes[j] = kSBox[bytes[j]];
            temp = be_read32(bytes) ^ (static_cast<uint32_t>(rcon[i / nk]) << 24);
        } else if (nk > 6 && i % nk == 4) {
            uint8_t bytes[4];
            be_write32(bytes, temp);
            for (int j = 0; j < 4; ++j) bytes[j] = kSBox[bytes[j]];
            temp = be_read32(bytes);
        }
        words[i] = words[i - nk] ^ temp;
    }
}

static void add_round_key(uint8_t* state, const uint32_t* words, int round) {
    for (int c = 0; c < 4; ++c) {
        uint8_t* column = state + 4 * c;
        const uint32_t w = words[round * 4 + c];
        for (int r = 0; r < 4; ++r)
            column[r] = static_cast<uint8_t>(column[r] ^ (w >> (24 - 8 * r)));
    }
}

static void sub_bytes(uint8_t* state) {
    for (int i = 0; i < 16; ++i) state[i] = kSBox[state[i]];
}

static void shift_rows(uint8_t* state) {
    // state[c*4 + r] = old[((c + r) % 4)*4 + r]
    uint8_t old[16];
    std::memcpy(old, state, 16);
    for (int c = 0; c < 4; ++c)
        for (int r = 0; r < 4; ++r) state[4 * c + r] = old[4 * ((c + r) % 4) + r];
}

static void mix_columns(uint8_t* state) {
    for (int c = 0; c < 4; ++c) {
        uint8_t* s = state + 4 * c;
        uint8_t a0 = s[0], a1 = s[1], a2 = s[2], a3 = s[3];
        auto xtime = [](uint8_t v) -> uint8_t {
            uint16_t doubled = static_cast<uint16_t>(v) << 1;
            if (doubled & 0x100u) doubled ^= 0x11Bu;
            return static_cast<uint8_t>(doubled);
        };
        s[0] = static_cast<uint8_t>(xtime(a0) ^ (xtime(a1) ^ a1) ^ a2 ^ a3);
        s[1] = static_cast<uint8_t>(a0 ^ xtime(a1) ^ (xtime(a2) ^ a2) ^ a3);
        s[2] = static_cast<uint8_t>(a0 ^ a1 ^ xtime(a2) ^ (xtime(a3) ^ a3));
        s[3] = static_cast<uint8_t>((xtime(a0) ^ a0) ^ a1 ^ a2 ^ xtime(a3));
    }
}

static void encrypt_block(uint8_t* state, const uint32_t* words, int rounds) {
    add_round_key(state, words, 0);
    for (int round = 1; round < rounds; ++round) {
        sub_bytes(state);
        shift_rows(state);
        mix_columns(state);
        add_round_key(state, words, round);
    }
    sub_bytes(state);
    shift_rows(state);
    add_round_key(state, words, rounds);
}

static const uint8_t kInvSBox[256] = {
    0x52, 0x09, 0x6a, 0xd5, 0x30, 0x36, 0xa5, 0x38, 0xbf, 0x40, 0xa3, 0x9e, 0x81, 0xf3, 0xd7, 0xfb,
    0x7c, 0xe3, 0x39, 0x82, 0x9b, 0x2f, 0xff, 0x87, 0x34, 0x8e, 0x43, 0x44, 0xc4, 0xde, 0xe9, 0xcb,
    0x54, 0x7b, 0x94, 0x32, 0xa6, 0xc2, 0x23, 0x3d, 0xee, 0x4c, 0x95, 0x0b, 0x42, 0xfa, 0xc3, 0x4e,
    0x08, 0x2e, 0xa1, 0x66, 0x28, 0xd9, 0x24, 0xb2, 0x76, 0x5b, 0xa2, 0x49, 0x6d, 0x8b, 0xd1, 0x25,
    0x72, 0xf8, 0xf6, 0x64, 0x86, 0x68, 0x98, 0x16, 0xd4, 0xa4, 0x5c, 0xcc, 0x5d, 0x65, 0xb6, 0x92,
    0x6c, 0x70, 0x48, 0x50, 0xfd, 0xed, 0xb9, 0xda, 0x5e, 0x15, 0x46, 0x57, 0xa7, 0x8d, 0x9d, 0x84,
    0x90, 0xd8, 0xab, 0x00, 0x8c, 0xbc, 0xd3, 0x0a, 0xf7, 0xe4, 0x58, 0x05, 0xb8, 0xb3, 0x45, 0x06,
    0xd0, 0x2c, 0x1e, 0x8f, 0xca, 0x3f, 0x0f, 0x02, 0xc1, 0xaf, 0xbd, 0x03, 0x01, 0x13, 0x8a, 0x6b,
    0x3a, 0x91, 0x11, 0x41, 0x4f, 0x67, 0xdc, 0xea, 0x97, 0xf2, 0xcf, 0xce, 0xf0, 0xb4, 0xe6, 0x73,
    0x96, 0xac, 0x74, 0x22, 0xe7, 0xad, 0x35, 0x85, 0xe2, 0xf9, 0x37, 0xe8, 0x1c, 0x75, 0xdf, 0x6e,
    0x47, 0xf1, 0x1a, 0x71, 0x1d, 0x29, 0xc5, 0x89, 0x6f, 0xb7, 0x62, 0x0e, 0xaa, 0x18, 0xbe, 0x1b,
    0xfc, 0x56, 0x3e, 0x4b, 0xc6, 0xd2, 0x79, 0x20, 0x9a, 0xdb, 0xc0, 0xfe, 0x78, 0xcd, 0x5a, 0xf4,
    0x1f, 0xdd, 0xa8, 0x33, 0x88, 0x07, 0xc7, 0x31, 0xb1, 0x12, 0x10, 0x59, 0x27, 0x80, 0xec, 0x5f,
    0x60, 0x51, 0x7f, 0xa9, 0x19, 0xb5, 0x4a, 0x0d, 0x2d, 0xe5, 0x7a, 0x9f, 0x93, 0xc9, 0x9c, 0xef,
    0xa0, 0xe0, 0x3b, 0x4d, 0xae, 0x2a, 0xf5, 0xb0, 0xc8, 0xeb, 0xbb, 0x3c, 0x83, 0x53, 0x99, 0x61,
    0x17, 0x2b, 0x04, 0x7e, 0xba, 0x77, 0xd6, 0x26, 0xe1, 0x69, 0x14, 0x63, 0x55, 0x21, 0x0c, 0x7d
};

static void inv_sub_bytes(uint8_t* state) {
    for (int i = 0; i < 16; ++i) state[i] = kInvSBox[state[i]];
}

static void inv_shift_rows(uint8_t* state) {
    uint8_t old[16];
    std::memcpy(old, state, 16);
    for (int c = 0; c < 4; ++c)
        for (int r = 0; r < 4; ++r) state[4 * c + r] = old[4 * ((c - r + 4) % 4) + r];
}

static void inv_mix_columns(uint8_t* state) {
    for (int c = 0; c < 4; ++c) {
        uint8_t* s = state + 4 * c;
        uint8_t a0 = s[0], a1 = s[1], a2 = s[2], a3 = s[3];
        auto xtime = [](uint8_t v) -> uint8_t {
            uint16_t doubled = static_cast<uint16_t>(v) << 1;
            if (doubled & 0x100u) doubled ^= 0x11Bu;
            return static_cast<uint8_t>(doubled);
        };
        auto x3 = [&xtime](uint8_t v) { return static_cast<uint8_t>(xtime(xtime(v)) ^ xtime(v) ^ v); };
        s[0] = static_cast<uint8_t>(x3(a0) ^ xtime(a1) ^ a2 ^ x3(a3));
        s[1] = static_cast<uint8_t>(x3(a0) ^ x3(a1) ^ xtime(a2) ^ a3);
        s[2] = static_cast<uint8_t>(a0 ^ xtime(a1) ^ x3(a2) ^ x3(a3));
        s[3] = static_cast<uint8_t>(a0 ^ x3(a1) ^ a2 ^ xtime(a3));
    }
}

static void decrypt_block(uint8_t* state, const uint32_t* words, int rounds) {
    add_round_key(state, words, rounds);
    for (int round = rounds - 1; round >= 1; --round) {
        inv_shift_rows(state);
        inv_sub_bytes(state);
        add_round_key(state, words, round);
        inv_mix_columns(state);
    }
    inv_shift_rows(state);
    inv_sub_bytes(state);
    add_round_key(state, words, 0);
}

std::vector<uint8_t> aes_cbc_encrypt(const std::vector<uint8_t>& input,
                                     const std::vector<uint8_t>& key,
                                     const std::vector<uint8_t>& iv) {
    uint32_t words[60];
    aes_key_expansion(words, key.data(), static_cast<int>(key.size()));
    int rounds = static_cast<int>(key.size()) / 4 + 6;
    if (iv.size() != 16 || input.size() % 16 != 0) throw std::invalid_argument("AES-CBC input error");
    std::vector<uint8_t> out(input.size());
    uint8_t prev[16];
    std::memcpy(prev, iv.data(), 16);
    for (size_t off = 0; off < input.size(); off += 16) {
        uint8_t block[16];
        for (int i = 0; i < 16; ++i) block[i] = static_cast<uint8_t>(input[off + i] ^ prev[i]);
        encrypt_block(block, words, rounds);
        std::memcpy(&out[off], block, 16);
        std::memcpy(prev, block, 16);
    }
    return out;
}

std::vector<uint8_t> aes_cbc_decrypt(const std::vector<uint8_t>& input,
                                     const std::vector<uint8_t>& key,
                                     const std::vector<uint8_t>& iv) {
    uint32_t words[60];
    aes_key_expansion(words, key.data(), static_cast<int>(key.size()));
    int rounds = static_cast<int>(key.size()) / 4 + 6;
    if (iv.size() != 16 || input.size() % 16 != 0) throw std::invalid_argument("AES-CBC input error");
    std::vector<uint8_t> out(input.size());
    uint8_t prev[16];
    std::memcpy(prev, iv.data(), 16);
    for (size_t off = 0; off < input.size(); off += 16) {
        uint8_t block[16];
        std::memcpy(block, &input[off], 16);
        decrypt_block(block, words, rounds);
        for (int i = 0; i < 16; ++i) out[off + i] = static_cast<uint8_t>(block[i] ^ prev[i]);
        std::memcpy(prev, &input[off], 16);
    }
    return out;
}

std::vector<uint8_t> aes_ecb_encrypt(const std::vector<uint8_t>& input, const std::vector<uint8_t>& key) {
    uint32_t words[60];
    aes_key_expansion(words, key.data(), static_cast<int>(key.size()));
    int rounds = static_cast<int>(key.size()) / 4 + 6;
    std::vector<uint8_t> out(input.size());
    for (size_t off = 0; off + 16 <= input.size(); off += 16) {
        memcpy(&out[off], &input[off], 16);
        encrypt_block(&out[off], words, rounds);
    }
    return out;
}

std::vector<uint8_t> aes_ecb_decrypt(const std::vector<uint8_t>&, const std::vector<uint8_t>&) {
    throw std::invalid_argument("aes_ecb_decrypt: not implemented");
}

std::array<uint8_t, 20> hmac_sha1(const std::vector<uint8_t>& key, const std::vector<uint8_t>& data) {
    SHA1 hash;
    hash.update(key.data(), key.size());
    hash.update(data.data(), data.size());
    std::array<uint8_t, 20> out{};
    hash.finalize(out.data());
    return out;
}

std::string hmac_sha1_hex(const std::vector<uint8_t>& key, const std::vector<uint8_t>& data) {
    const auto digest = hmac_sha1(key, data);
    std::string out;
    const char* hex = "0123456789abcdef";
    for (uint8_t byte : digest) {
        out.push_back(hex[byte >> 4]);
        out.push_back(hex[byte & 0x0F]);
    }
    return out;
}

} // namespace platform
} // namespace podium
