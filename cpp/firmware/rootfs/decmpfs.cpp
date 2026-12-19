// was Decmpfs.swift
#include "decmpfs.h"

#include <zlib.h>

#include <algorithm>
#include <cstring>
#include <limits>

namespace podium {
namespace firmware {
namespace decmpfs {

namespace {

constexpr uint32_t magic = 0x636D7066;  // "fpmc" on disk
constexpr size_t block_size = 64 * 1024;

/// One zlib stream (with its 2-byte header skipped), or bytes marked by a
/// leading 0xFF.  Trailing bytes after the DEFLATE stream are ignored.
std::vector<uint8_t> inflate(const std::vector<uint8_t>& bytes, size_t expected) {
    if (bytes.empty()) return {};
    if (bytes.front() == 0xFF) {
        const size_t take = std::min(expected, bytes.size() - 1);
        return std::vector<uint8_t>(bytes.begin() + 1, bytes.begin() + 1 + static_cast<std::ptrdiff_t>(take));
    }
    if (bytes.size() <= 2 || expected == 0) return {};
    if (bytes.size() - 2 > std::numeric_limits<uInt>::max() ||
        expected > std::numeric_limits<uInt>::max()) {
        throw HFSPlusError::corrupt("decmpfs block is too large");
    }
    std::vector<uint8_t> out(expected);
    z_stream stream;
    std::memset(&stream, 0, sizeof(stream));
    if (inflateInit2(&stream, -MAX_WBITS) != Z_OK) {
        throw HFSPlusError::corrupt("cannot initialize zlib for decmpfs");
    }
    stream.next_in = const_cast<Bytef*>(bytes.data() + 2);
    stream.avail_in = static_cast<uInt>(bytes.size() - 2);
    stream.next_out = out.data();
    stream.avail_out = static_cast<uInt>(expected);
    const int status = inflate(&stream, Z_FINISH);
    const uLong produced = stream.total_out;
    inflateEnd(&stream);
    if (status != Z_STREAM_END || produced != expected) {
        throw HFSPlusError::corrupt("zlib block inflated to " + std::to_string(produced) +
                                    " of " + std::to_string(expected) + " bytes");
    }
    return out;
}

}  // namespace

std::vector<uint8_t> decompress(const std::vector<uint8_t>& attribute,
                                const std::function<std::vector<uint8_t>()>& resource_fork) {
    if (attribute.size() < 16 || le32(attribute, 0) != magic) {
        throw HFSPlusError::corrupt("bad decmpfs header");
    }
    const uint32_t type = le32(attribute, 4);
    const uint64_t size64 = static_cast<uint64_t>(le32(attribute, 8)) |
                            (static_cast<uint64_t>(le32(attribute, 12)) << 32);
    if (size64 > std::numeric_limits<size_t>::max()) {
        throw HFSPlusError::corrupt("decmpfs size out of range");
    }
    const size_t size = static_cast<size_t>(size64);

    switch (type) {
        case 1: {  // inline, uncompressed
            const size_t available = attribute.size() - 16;
            const size_t take = std::min(size, available);
            return std::vector<uint8_t>(attribute.begin() + 16,
                                        attribute.begin() + 16 + static_cast<std::ptrdiff_t>(take));
        }
        case 3: {  // one zlib stream in the attribute
            return inflate(std::vector<uint8_t>(attribute.begin() + 16, attribute.end()), size);
        }
        case 4: {  // a block table in the resource fork
            const std::vector<uint8_t> fork = resource_fork();
            if (fork.size() < 0x108) {
                throw HFSPlusError::corrupt("short decmpfs resource fork");
            }
            const uint64_t data_start = static_cast<uint64_t>(be32(fork, 0)) + 4;
            if (data_start + 4 > fork.size()) {
                throw HFSPlusError::corrupt("short decmpfs block table");
            }
            const uint32_t blocks = le32(fork, static_cast<size_t>(data_start));
            if (data_start + 4 + static_cast<uint64_t>(blocks) * 8 > fork.size()) {
                throw HFSPlusError::corrupt("truncated decmpfs block table");
            }
            std::vector<uint8_t> out;
            out.reserve(size);
            for (uint32_t block = 0; block < blocks; ++block) {
                const size_t entry = static_cast<size_t>(data_start + 4 + static_cast<uint64_t>(block) * 8);
                const uint64_t offset = data_start + le32(fork, entry);
                const uint64_t length = le32(fork, entry + 4);
                if (offset > fork.size() || length > fork.size() - offset) {
                    throw HFSPlusError::corrupt("decmpfs block past the resource fork's end");
                }
                const size_t expected = std::min(block_size, size - std::min(size, out.size()));
                std::vector<uint8_t> compressed(
                    fork.begin() + static_cast<std::ptrdiff_t>(offset),
                    fork.begin() + static_cast<std::ptrdiff_t>(offset + length));
                const std::vector<uint8_t> plain = inflate(compressed, expected);
                out.insert(out.end(), plain.begin(), plain.end());
            }
            if (out.size() != size) {
                throw HFSPlusError::corrupt("decmpfs file decompressed to " +
                                            std::to_string(out.size()) + " of " +
                                            std::to_string(size) + " bytes");
            }
            return out;
        }
        default:
            throw HFSPlusError::unsupported("decmpfs compression type " + std::to_string(type));
    }
}

}  // namespace decmpfs
}  // namespace firmware
}  // namespace podium
