#include "apple_lzss.h"
#include <cassert>
#include <iostream>
#include <string>

using namespace podium::firmware;

static void append_be32(std::vector<uint8_t>& bytes, uint32_t value) {
    bytes.push_back(static_cast<uint8_t>(value >> 24));
    bytes.push_back(static_cast<uint8_t>(value >> 16));
    bytes.push_back(static_cast<uint8_t>(value >> 8));
    bytes.push_back(static_cast<uint8_t>(value));
}

static std::vector<uint8_t> container(const std::vector<uint8_t>& tokens,
                                      const std::vector<uint8_t>& output) {
    std::vector<uint8_t> bytes;
    const char magic[] = "complzss";
    bytes.insert(bytes.end(), magic, magic + 8);
    append_be32(bytes, adler32(output.data(), output.size()));
    append_be32(bytes, static_cast<uint32_t>(output.size()));
    append_be32(bytes, static_cast<uint32_t>(tokens.size()));
    append_be32(bytes, 0);
    bytes.resize(0x180, 0);
    bytes.insert(bytes.end(), tokens.begin(), tokens.end());
    return bytes;
}

int main() {
    const std::vector<uint8_t> hello = {'H', 'i', '!'};
    const std::vector<uint8_t> literal_tokens = {0x07, 'H', 'i', '!'};
    assert(apple_lzss_decompress(container(literal_tokens, hello)) == hello);

    const std::vector<uint8_t> ten_as(10, 'A');
    const std::vector<uint8_t> backref_tokens = {0x01, 'A', 0xEE, 0xF6};
    assert(apple_lzss_decompress(container(backref_tokens, ten_as)) == ten_as);
    assert(adler32(ten_as.data(), ten_as.size()) == 0x0E01028Bu);
    assert(adler32(nullptr, 0) == 1u);

    bool checksum_failed = false;
    std::vector<uint8_t> damaged = container(literal_tokens, hello);
    damaged.back() ^= 0xFF;
    try { apple_lzss_decompress(damaged); }
    catch (const AppleLZSSError& error) {
        checksum_failed = error.kind() == AppleLZSSError::Kind::ChecksumMismatch;
    }
    assert(checksum_failed);

    bool bad_header = false;
    try { apple_lzss_decompress(std::vector<uint8_t>(0x200, 0)); }
    catch (const AppleLZSSError& error) { bad_header = error.kind() == AppleLZSSError::Kind::InvalidHeader; }
    assert(bad_header);

    bool truncated = false;
    std::vector<uint8_t> short_payload = container(literal_tokens, hello);
    short_payload[16] = 0xFF;
    try { apple_lzss_decompress(short_payload); }
    catch (const AppleLZSSError& error) { truncated = error.kind() == AppleLZSSError::Kind::TruncatedInput; }
    assert(truncated);

    std::cout << "Apple LZSS tests passed.\n";
    return 0;
}
