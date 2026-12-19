#ifndef PODIUM_PLATFORM_ZIP_READER_H
#define PODIUM_PLATFORM_ZIP_READER_H

#include <cstdint>
#include <filesystem>
#include <functional>
#include <stdexcept>
#include <string>
#include <vector>

namespace podium {
namespace platform {

class ZipError : public std::runtime_error {
public:
    explicit ZipError(const std::string& message) : std::runtime_error(message) {}
};

struct ZipEntry {
    std::string name;
    uint16_t compression_method = 0;
    uint16_t general_purpose_flags = 0;
    uint64_t compressed_size = 0;
    uint64_t uncompressed_size = 0;
    uint64_t local_header_offset = 0;
    uint32_t crc32 = 0;
    uint16_t unix_mode = 0;

    bool is_directory() const {
        return (!name.empty() && name.back() == '/') || (unix_mode & 0170000) == 0040000;
    }
};

// Reads the central directory of a ZIP/IPSW once, then decompresses entries
// on demand.  Deflate uses zlib's raw stream; stored entries are copied.
class ZipArchiveReader {
public:
    using Progress = std::function<void(double)>;

    explicit ZipArchiveReader(const std::filesystem::path& path);

    const std::vector<ZipEntry>& entries() const { return entries_; }
    const ZipEntry* entry_named(const std::string& name) const;
    std::vector<uint8_t> read(const ZipEntry& entry, Progress progress = {}) const;
    void stream_to_file(const ZipEntry& entry, const std::filesystem::path& destination,
                        Progress progress = {}) const;

private:
    void read_payload(const ZipEntry& entry, Progress progress,
                      const std::function<void(const uint8_t*, size_t)>& sink) const;

    std::filesystem::path path_;
    uint64_t file_length_ = 0;
    std::vector<ZipEntry> entries_;
};

} // namespace platform
} // namespace podium

#endif
