#ifndef PODIUM_PLATFORM_PORTABLE_AES_H
#define PODIUM_PLATFORM_PORTABLE_AES_H

// Portable AES (128/192/256, ECB/CBC, encrypt/decrypt, whole-block) plus
// HMAC-SHA1.  Used when OpenSSL is unavailable (the Windows build).

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace podium {
namespace platform {

// Encrypt/decrypt one block with raw (padding=0) CBC semantics: `input`
// must be an exact multiple of the block size when calling the CBC
// helpers; `output` will be the same length.
std::vector<uint8_t> aes_cbc_encrypt(const std::vector<uint8_t>& input,
                                     const std::vector<uint8_t>& key,
                                     const std::vector<uint8_t>& iv);
std::vector<uint8_t> aes_cbc_decrypt(const std::vector<uint8_t>& input,
                                     const std::vector<uint8_t>& key,
                                     const std::vector<uint8_t>& iv);
std::vector<uint8_t> aes_ecb_encrypt(const std::vector<uint8_t>& input,
                                     const std::vector<uint8_t>& key);
std::vector<uint8_t> aes_ecb_decrypt(const std::vector<uint8_t>& input,
                                     const std::vector<uint8_t>& key);

// Key size is 16, 24 or 32 bytes.
bool aes_supported_key_size(size_t bytes);

// HMAC-SHA1 (used by encrcdsa).
std::array<uint8_t, 20> hmac_sha1(const std::vector<uint8_t>& key,
                                  const std::vector<uint8_t>& data);
std::string hmac_sha1_hex(const std::vector<uint8_t>& key, const std::vector<uint8_t>& data);

} // namespace platform
} // namespace podium

#endif
