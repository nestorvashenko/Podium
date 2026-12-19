#ifndef PODIUM_FIRMWARE_DECRYPTION_H
#define PODIUM_FIRMWARE_DECRYPTION_H

#include <cstdint>
#include <stdexcept>
#include <vector>

namespace podium { namespace firmware {

class FirmwareDecryptionError : public std::runtime_error {
public:
    enum class Kind { InvalidKeyOrIVLength, CryptoFailed };
    FirmwareDecryptionError(Kind kind, int status = 0);
    Kind kind() const { return kind_; }
    int status() const { return status_; }
private:
    Kind kind_;
    int status_;
};

std::vector<uint8_t> aes256_cbc_decrypt(const std::vector<uint8_t>& ciphertext,
                                        const std::vector<uint8_t>& key,
                                        const std::vector<uint8_t>& iv);

} }
#endif
