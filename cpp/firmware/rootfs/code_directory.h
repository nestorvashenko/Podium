#ifndef PODIUM_FIRMWARE_ROOTFS_CODE_DIRECTORY_H
#define PODIUM_FIRMWARE_ROOTFS_CODE_DIRECTORY_H

// was CodeDirectory.swift
//
// Recomputes the SHA-1 page hashes of an iOS 6 (32-bit) Mach-O code
// signature so a patched binary keeps a valid signature.  CryptoKit's
// Insecure.SHA1 is replaced with OpenSSL SHA1.

#include "podium_shared.h"

#include <cstdint>
#include <string>
#include <vector>

namespace podium {
namespace firmware {

class CodeDirectoryError : public FriendlyError {
public:
    enum class Kind { Unsigned, Unsupported };
    CodeDirectoryError(Kind kind, const std::string& detail);
    Kind kind() const { return kind_; }

private:
    Kind kind_;
};

class CodeDirectory {
public:
    static constexpr uint32_t load_command_code_signature = 0x1D;

    /// Recomputes every code page hash in `binary`'s CodeDirectory.
    static void update_page_hashes(std::vector<uint8_t>& binary);
};

}  // namespace firmware
}  // namespace podium

#endif  // PODIUM_FIRMWARE_ROOTFS_CODE_DIRECTORY_H
