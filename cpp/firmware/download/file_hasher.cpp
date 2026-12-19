#include "file_hasher.h"

// was FileHasher.swift

#include "podium_shared.h"

#if PODIUM_HAVE_OPENSSL
#include <openssl/evp.h>
#endif

#include "platform/portable_hash.h"

#include <fstream>

namespace podium {
namespace firmware {

#if PODIUM_HAVE_OPENSSL
namespace {

class DigestContext {
public:
    explicit DigestContext(const EVP_MD* algorithm) : context_(EVP_MD_CTX_new()) {
        if (!context_ || EVP_DigestInit_ex(context_, algorithm, nullptr) != 1)
            throw std::runtime_error("could not initialize digest");
    }
    ~DigestContext() { EVP_MD_CTX_free(context_); }
    DigestContext(const DigestContext&) = delete;
    DigestContext& operator=(const DigestContext&) = delete;
    void update(const uint8_t* data, size_t length) {
        if (length && EVP_DigestUpdate(context_, data, length) != 1)
            throw std::runtime_error("could not update digest");
    }
    std::string finish() {
        std::array<uint8_t, EVP_MAX_MD_SIZE> digest{};
        unsigned int length = 0;
        if (EVP_DigestFinal_ex(context_, digest.data(), &length) != 1)
            throw std::runtime_error("could not finalize digest");
        return hex_encoded_string(digest.data(), length);
    }
private:
    EVP_MD_CTX* context_;
};

std::string hash_file(const std::filesystem::path& path, const EVP_MD* algorithm) {
    std::ifstream input(path, std::ios::binary);
    if (!input)
        throw FriendlyError("Podium couldn't read this file.",
                            "could not open file for hashing: " + path.string());
    DigestContext digest(algorithm);
    std::array<uint8_t, 4 * 1024 * 1024> chunk{};
    while (input) {
        input.read(reinterpret_cast<char*>(chunk.data()), static_cast<std::streamsize>(chunk.size()));
        digest.update(chunk.data(), static_cast<size_t>(input.gcount()));
    }
    return digest.finish();
}

} // namespace

std::string sha256_hex(const uint8_t* data, size_t length) {
    DigestContext digest(EVP_sha256());
    digest.update(data, length);
    return digest.finish();
}

std::string sha1_hex(const uint8_t* data, size_t length) {
    DigestContext digest(EVP_sha1());
    digest.update(data, length);
    return digest.finish();
}

std::string sha256_file(const std::filesystem::path& path) { return hash_file(path, EVP_sha256()); }
std::string sha1_file(const std::filesystem::path& path) { return hash_file(path, EVP_sha1()); }
#else

std::string sha256_hex(const uint8_t* data, size_t length) {
    return platform::sha256_hex(data, length);
}

std::string sha1_hex(const uint8_t* data, size_t length) {
    return platform::sha1_hex(data, length);
}

std::string sha256_file(const std::filesystem::path& path) {
    return platform::sha256_hex_of_file(path.string());
}

std::string sha1_file(const std::filesystem::path& path) {
    return platform::sha1_hex_of_file(path.string());
}
#endif

} // namespace firmware
} // namespace podium
