#ifndef PODIUM_FIRMWARE_APPLE_LZSS_H
#define PODIUM_FIRMWARE_APPLE_LZSS_H

#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

namespace podium { namespace firmware {

class AppleLZSSError : public std::runtime_error {
public:
    enum class Kind { InvalidHeader, TruncatedInput, ChecksumMismatch };
    explicit AppleLZSSError(Kind kind, uint32_t expected = 0, uint32_t computed = 0);
    Kind kind() const { return kind_; }
    uint32_t expected_checksum() const { return expected_; }
    uint32_t computed_checksum() const { return computed_; }
private:
    Kind kind_;
    uint32_t expected_;
    uint32_t computed_;
};

uint32_t adler32(const uint8_t* bytes, size_t count);
std::vector<uint8_t> apple_lzss_decompress(const std::vector<uint8_t>& input);

} }
#endif
