// was CodeDirectory.swift
#include "code_directory.h"

#include <algorithm>

#if PODIUM_HAVE_OPENSSL
#include <openssl/sha.h>
#endif
#include "platform/portable_hash.h"

namespace podium {
namespace firmware {

namespace {

constexpr uint32_t macho_magic = 0xFEEDFACE;
constexpr uint32_t superblob_magic = 0xFADE0CC0;
constexpr uint32_t code_directory_magic = 0xFADE0C02;

// SHA-1 of [start, end) into `digest` — portable or OpenSSL.
void sha1_page(const std::vector<uint8_t>& binary, size_t start, size_t end,
               uint8_t digest[20]) {
#if PODIUM_HAVE_OPENSSL
    SHA1(reinterpret_cast<const unsigned char*>(binary.data() + start), end - start, digest);
#else
    platform::SHA1 hash;
    hash.update(binary.data() + start, end - start);
    hash.finalize(digest);
#endif
}

void require_range(size_t offset, size_t length, size_t size, const char* what) {
    if (offset > size || length > size - offset) {
        throw CodeDirectoryError(CodeDirectoryError::Kind::Unsupported, what);
    }
}

uint32_t read_le32(const std::vector<uint8_t>& bytes, size_t offset) {
    require_range(offset, 4, bytes.size(), "truncated little-endian field");
    return static_cast<uint32_t>(bytes[offset]) |
           (static_cast<uint32_t>(bytes[offset + 1]) << 8) |
           (static_cast<uint32_t>(bytes[offset + 2]) << 16) |
           (static_cast<uint32_t>(bytes[offset + 3]) << 24);
}

uint32_t read_be32(const std::vector<uint8_t>& bytes, size_t offset) {
    require_range(offset, 4, bytes.size(), "truncated big-endian field");
    return (static_cast<uint32_t>(bytes[offset]) << 24) |
           (static_cast<uint32_t>(bytes[offset + 1]) << 16) |
           (static_cast<uint32_t>(bytes[offset + 2]) << 8) |
           static_cast<uint32_t>(bytes[offset + 3]);
}

}  // namespace

CodeDirectoryError::CodeDirectoryError(Kind kind, const std::string& detail)
    : FriendlyError(kind == Kind::Unsigned ? "The Mach-O binary is unsigned." :
                    "Unsupported code signature.",
                    detail),
      kind_(kind) {}

void CodeDirectory::update_page_hashes(std::vector<uint8_t>& binary) {
    const size_t size = binary.size();
    if (size < 28 || read_le32(binary, 0) != macho_magic) {
        throw CodeDirectoryError(CodeDirectoryError::Kind::Unsupported,
                                 "not a thin 32-bit Mach-O");
    }

    size_t signature_offset = 0;
    size_t command = 28;
    const uint32_t command_count = read_le32(binary, 16);
    for (uint32_t i = 0; i < command_count; ++i) {
        require_range(command, 8, size, "truncated load command");
        const uint32_t command_kind = read_le32(binary, command);
        const uint32_t command_size = read_le32(binary, command + 4);
        if (command_kind == load_command_code_signature) {
            require_range(command, 8, size, "truncated code signature command");
            signature_offset = read_le32(binary, command + 8);
            require_range(signature_offset, 8, size, "code signature outside the binary");
        }
        if (command_size < 8) {
            throw CodeDirectoryError(CodeDirectoryError::Kind::Unsupported, "bad load command size");
        }
        command += command_size;
    }
    if (signature_offset == 0 || read_be32(binary, signature_offset) != superblob_magic) {
        throw CodeDirectoryError(CodeDirectoryError::Kind::Unsigned, "no LC_CODE_SIGNATURE superblob");
    }

    const size_t slot_count = read_be32(binary, signature_offset + 8);
    for (size_t index = 0; index < slot_count; ++index) {
        const size_t entry = signature_offset + 12 + index * 8;
        require_range(entry, 8, size, "truncated superblob entry");
        if (read_be32(binary, entry) != 0) continue;  // slot 0: CodeDirectory
        const size_t directory = signature_offset + read_be32(binary, entry + 4);
        require_range(directory, 40, size, "truncated CodeDirectory");
        if (read_be32(binary, directory) != code_directory_magic) {
            throw CodeDirectoryError(CodeDirectoryError::Kind::Unsupported,
                                     "slot 0 isn't a CodeDirectory");
        }
        const size_t hash_offset = read_be32(binary, directory + 16);
        const size_t code_slots = read_be32(binary, directory + 28);
        const size_t code_limit = read_be32(binary, directory + 32);
        const size_t hash_size = binary.at(directory + 36);
        const size_t hash_type = binary.at(directory + 37);
        const size_t page_size = size_t(1) << binary.at(directory + 39);
        if (hash_size != 20 || hash_type != 1) {
            throw CodeDirectoryError(CodeDirectoryError::Kind::Unsupported,
                                     "hash type " + std::to_string(hash_type));
        }
        if (code_limit > size) {
            throw CodeDirectoryError(CodeDirectoryError::Kind::Unsupported,
                                     "code limit outside the binary");
        }

        for (size_t page = 0; page < code_slots; ++page) {
            const size_t start = page * page_size;
            const size_t end = std::min(start + page_size, code_limit);
            if (start > end || end > size) {
                throw CodeDirectoryError(CodeDirectoryError::Kind::Unsupported,
                                         "code page outside the binary");
            }
            unsigned char digest[20];
            sha1_page(binary, start, end, digest);
            const size_t slot = directory + hash_offset + page * 20;
            require_range(slot, 20, size, "code hash slot outside the binary");
            std::copy(digest, digest + 20, binary.begin() + static_cast<std::ptrdiff_t>(slot));
        }
        return;
    }
    throw CodeDirectoryError(CodeDirectoryError::Kind::Unsupported, "no CodeDirectory");
}

}  // namespace firmware
}  // namespace podium
