#include "firmware_decryption.h"

#if PODIUM_HAVE_OPENSSL
#include <openssl/evp.h>
#endif

#include "platform/portable_aes.h"

namespace podium { namespace firmware {

FirmwareDecryptionError::FirmwareDecryptionError(Kind kind, int status)
    : std::runtime_error(kind == Kind::InvalidKeyOrIVLength
                          ? "AES-256-CBC requires a 32-byte key and 16-byte IV."
                          : "AES-256-CBC decryption failed."),
      kind_(kind), status_(status) {}

std::vector<uint8_t> aes256_cbc_decrypt(const std::vector<uint8_t>& ciphertext,
                                        const std::vector<uint8_t>& key,
                                        const std::vector<uint8_t>& iv) {
    if (key.size() != 32 || iv.size() != 16)
        throw FirmwareDecryptionError(FirmwareDecryptionError::Kind::InvalidKeyOrIVLength);
    if (ciphertext.empty()) return std::vector<uint8_t>();
    if (ciphertext.size() % 16 != 0)
        throw FirmwareDecryptionError(FirmwareDecryptionError::Kind::CryptoFailed);

#if PODIUM_HAVE_OPENSSL
    // Zero-padding semantics: OpenSSL with EVP_CIPHER_CTX_set_padding(0).
    std::vector<uint8_t> output;
    EVP_CIPHER_CTX* ctx = EVP_CIPHER_CTX_new();
    bool ok = ctx != nullptr &&
              EVP_DecryptInit_ex(ctx, EVP_aes_256_cbc(), nullptr, key.data(), iv.data()) == 1 &&
              EVP_CIPHER_CTX_set_padding(ctx, 0) == 1;
    if (ok) {
        std::vector<uint8_t> buffer(ciphertext.size() + EVP_MAX_BLOCK_LENGTH);
        int produced = 0, final_produced = 0;
        ok = EVP_DecryptUpdate(ctx, buffer.data(), &produced, ciphertext.data(),
                               static_cast<int>(ciphertext.size())) == 1;
        if (ok)
            ok = EVP_DecryptFinal_ex(ctx, buffer.data() + produced, &final_produced) == 1;
        output = std::vector<uint8_t>(buffer.begin(), buffer.begin() + produced + final_produced);
    }
    EVP_CIPHER_CTX_free(ctx);
    if (!ok) throw FirmwareDecryptionError(FirmwareDecryptionError::Kind::CryptoFailed, -1);
    return output;
#else
    // Raw CBC, whole blocks only — matches EVP with padding disabled.
    return platform::aes_cbc_decrypt(ciphertext, key, iv);
#endif
}

} }
