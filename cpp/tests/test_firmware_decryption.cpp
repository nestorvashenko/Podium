#include "firmware_decryption.h"
#include "platform/portable_aes.h"
#include <cassert>
#include <iostream>

#if PODIUM_HAVE_OPENSSL
#include <openssl/evp.h>
#endif

using namespace podium::firmware;

static std::vector<uint8_t> encrypt_aes256_cbc(const std::vector<uint8_t>& plaintext,
                                                const std::vector<uint8_t>& key,
                                                const std::vector<uint8_t>& iv) {
#if PODIUM_HAVE_OPENSSL
    EVP_CIPHER_CTX* ctx = EVP_CIPHER_CTX_new();
    assert(ctx);
    assert(EVP_EncryptInit_ex(ctx, EVP_aes_256_cbc(), nullptr, &key[0], &iv[0]) == 1);
    assert(EVP_CIPHER_CTX_set_padding(ctx, 0) == 1);
    std::vector<uint8_t> ciphertext(plaintext.size() + EVP_MAX_BLOCK_LENGTH);
    int written = 0, final_written = 0;
    assert(EVP_EncryptUpdate(ctx, &ciphertext[0], &written, &plaintext[0],
                             static_cast<int>(plaintext.size())) == 1);
    assert(EVP_EncryptFinal_ex(ctx, &ciphertext[0] + written, &final_written) == 1);
    EVP_CIPHER_CTX_free(ctx);
    ciphertext.resize(static_cast<size_t>(written + final_written));
    return ciphertext;
#else
    return podium::platform::aes_cbc_encrypt(plaintext, key, iv);
#endif
}

int main() {
    std::vector<uint8_t> key(32), iv(16), plaintext(32, 0x2A);
    for (size_t i = 0; i < key.size(); ++i) key[i] = static_cast<uint8_t>(i);
    for (size_t i = 0; i < iv.size(); ++i) iv[i] = static_cast<uint8_t>(255 - i);
    const std::vector<uint8_t> ciphertext = encrypt_aes256_cbc(plaintext, key, iv);
    assert(aes256_cbc_decrypt(ciphertext, key, iv) == plaintext);

    bool bad_key = false;
    try { aes256_cbc_decrypt(ciphertext, std::vector<uint8_t>(16), iv); }
    catch (const FirmwareDecryptionError& error) {
        bad_key = error.kind() == FirmwareDecryptionError::Kind::InvalidKeyOrIVLength;
    }
    assert(bad_key);

    bool bad_iv = false;
    try { aes256_cbc_decrypt(ciphertext, key, std::vector<uint8_t>(8)); }
    catch (const FirmwareDecryptionError& error) {
        bad_iv = error.kind() == FirmwareDecryptionError::Kind::InvalidKeyOrIVLength;
    }
    assert(bad_iv);

    bool crypto_error = false;
    try { aes256_cbc_decrypt(std::vector<uint8_t>(15), key, iv); }
    catch (const FirmwareDecryptionError& error) {
        crypto_error = error.kind() == FirmwareDecryptionError::Kind::CryptoFailed;
    }
    assert(crypto_error);
    assert(aes256_cbc_decrypt(std::vector<uint8_t>(), key, iv).empty());

    std::cout << "Firmware decryption tests passed.\n";
    return 0;
}
