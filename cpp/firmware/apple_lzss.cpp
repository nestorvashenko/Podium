#include "apple_lzss.h"

#include <algorithm>
#include <cstdio>

namespace podium { namespace firmware {
namespace {
const size_t kHeaderSize = 0x180;
const size_t kWindowSize = 4096;
const size_t kMaxMatchLength = 18;
const size_t kMinMatchThreshold = 2;

uint32_t read_be32(const uint8_t* p) {
    return (static_cast<uint32_t>(p[0]) << 24) |
           (static_cast<uint32_t>(p[1]) << 16) |
           (static_cast<uint32_t>(p[2]) << 8) | p[3];
}

std::vector<uint8_t> decode(const uint8_t* compressed, size_t compressed_size,
                            size_t output_size) {
    std::vector<uint8_t> window(kWindowSize + kMaxMatchLength - 1, 0x20);
    size_t window_position = kWindowSize - kMaxMatchLength;
    std::vector<uint8_t> output;
    output.reserve(output_size);
    size_t position = 0;
    uint32_t flags = 0;

    while (output.size() < output_size) {
        flags >>= 1;
        if ((flags & 0x100u) == 0) {
            if (position >= compressed_size) break;
            flags = static_cast<uint32_t>(compressed[position++]) | 0xFF00u;
        }
        if (flags & 1u) {
            if (position >= compressed_size) break;
            const uint8_t value = compressed[position++];
            output.push_back(value);
            window[window_position] = value;
            window_position = (window_position + 1) % kWindowSize;
        } else {
            if (position + 1 >= compressed_size) break;
            const int low = compressed[position++];
            const int high = compressed[position++];
            const size_t offset = static_cast<size_t>(low | ((high & 0xF0) << 4));
            const size_t length = static_cast<size_t>(high & 0x0F) + kMinMatchThreshold;
            for (size_t step = 0; step <= length && output.size() < output_size; ++step) {
                const uint8_t value = window[(offset + step) % kWindowSize];
                output.push_back(value);
                window[window_position] = value;
                window_position = (window_position + 1) % kWindowSize;
            }
        }
    }
    return output;
}
}

AppleLZSSError::AppleLZSSError(Kind kind, uint32_t expected, uint32_t computed)
    : std::runtime_error(kind == Kind::InvalidHeader ? "Missing or malformed complzss header." :
                         kind == Kind::TruncatedInput ? "Compressed data is shorter than declared." :
                         "Apple LZSS Adler-32 checksum mismatch."),
      kind_(kind), expected_(expected), computed_(computed) {}

uint32_t adler32(const uint8_t* bytes, size_t count) {
    const uint32_t modulus = 65521;
    uint32_t a = 1, b = 0;
    for (size_t i = 0; i < count; ++i) {
        a = (a + bytes[i]) % modulus;
        b = (b + a) % modulus;
    }
    return (b << 16) | a;
}

std::vector<uint8_t> apple_lzss_decompress(const std::vector<uint8_t>& input) {
    static const char magic[] = "complzss";
    if (input.size() < kHeaderSize ||
        !std::equal(magic, magic + 8, input.begin()))
        throw AppleLZSSError(AppleLZSSError::Kind::InvalidHeader);

    const uint32_t expected_checksum = read_be32(&input[8]);
    const size_t output_size = read_be32(&input[12]);
    const size_t compressed_size = read_be32(&input[16]);
    if (compressed_size > input.size() - kHeaderSize)
        throw AppleLZSSError(AppleLZSSError::Kind::TruncatedInput);

    std::vector<uint8_t> output = decode(&input[kHeaderSize], compressed_size, output_size);
    const uint32_t computed_checksum = adler32(output.data(), output.size());
    if (computed_checksum != expected_checksum)
        throw AppleLZSSError(AppleLZSSError::Kind::ChecksumMismatch,
                             expected_checksum, computed_checksum);
    return output;
}

} }
