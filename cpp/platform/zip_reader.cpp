#include "zip_reader.h"

#include <zlib.h>

#include <algorithm>
#include <cstring>
#include <fstream>

namespace podium {
namespace platform {

namespace {

uint16_t le16(const uint8_t* p) { return static_cast<uint16_t>(p[0] | (p[1] << 8)); }
uint32_t le32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}
uint64_t le64(const uint8_t* p) {
    uint64_t low = le32(p), high = le32(p + 4);
    return low | (high << 32);
}

} // namespace

ZipArchiveReader::ZipArchiveReader(const std::filesystem::path& path) : path_(path) {
    std::ifstream file(path_, std::ios::binary);
    if (!file) throw ZipError("could not open ZIP archive: " + path.string());
    file.seekg(0, std::ios::end);
    std::streamoff length = file.tellg();
    if (length < 22) throw ZipError("not a ZIP archive (too short)");
    file_length_ = static_cast<uint64_t>(length);

    // Locate the end-of-central-directory record in the last 64 KiB.
    size_t search_length = static_cast<size_t>(std::min<uint64_t>(file_length_, 65557));
    std::vector<uint8_t> tail(search_length);
    file.seekg(static_cast<std::streamoff>(file_length_ - search_length));
    file.read(reinterpret_cast<char*>(tail.data()), search_length);
    size_t eocd = std::string::npos;
    for (size_t i = tail.size(); i >= 4; --i) {
        if (le32(tail.data() + i - 4) == 0x06054b50) { eocd = i - 4; break; }
    }
    if (eocd == std::string::npos) throw ZipError("ZIP end-of-central-directory not found");
    if (eocd + 22 > tail.size()) throw ZipError("truncated ZIP central directory");

    uint16_t disk = le16(tail.data() + eocd + 4);
    uint16_t central_disk = le16(tail.data() + eocd + 6);
    uint16_t entries_on_disk = le16(tail.data() + eocd + 8);
    uint16_t total_entries = le16(tail.data() + eocd + 10);
    uint64_t central_size = le32(tail.data() + eocd + 12);
    uint64_t central_offset = le32(tail.data() + eocd + 16);

    // ZIP64 locator, when present.
    if (central_offset == 0xFFFFFFFF || central_size == 0xFFFFFFFF || total_entries == 0xFFFF) {
        if (eocd < 20 || le32(tail.data() + eocd - 20) != 0x07064b50)
            throw ZipError("ZIP64 archives are not supported");
        uint64_t zip64_eocd_offset = le64(tail.data() + eocd - 12);
        std::vector<uint8_t> zip64_eocd(56);
        file.seekg(static_cast<std::streamoff>(zip64_eocd_offset));
        file.read(reinterpret_cast<char*>(zip64_eocd.data()), 56);
        if (le32(zip64_eocd.data()) != 0x06064b50) throw ZipError("invalid ZIP64 end record");
        total_entries = static_cast<uint16_t>(std::min<uint64_t>(le64(zip64_eocd.data() + 32), 0xFFFF));
        central_size = le64(zip64_eocd.data() + 40);
        central_offset = le64(zip64_eocd.data() + 48);
    }
    (void)disk; (void)central_disk; (void)entries_on_disk;

    if (central_offset + central_size > file_length_)
        throw ZipError("ZIP central directory is out of bounds");
    std::vector<uint8_t> central(static_cast<size_t>(central_size));
    file.seekg(static_cast<std::streamoff>(central_offset));
    file.read(reinterpret_cast<char*>(central.data()), central_size);

    size_t pos = 0;
    entries_.reserve(total_entries);
    while (pos + 46 <= central.size() && le32(central.data() + pos) == 0x02014b50) {
        ZipEntry entry;
        entry.general_purpose_flags = le16(central.data() + pos + 8);
        entry.compression_method = le16(central.data() + pos + 10);
        entry.crc32 = le32(central.data() + pos + 16);
        entry.compressed_size = le32(central.data() + pos + 20);
        entry.uncompressed_size = le32(central.data() + pos + 24);
        uint16_t name_length = le16(central.data() + pos + 28);
        uint16_t extra_length = le16(central.data() + pos + 30);
        uint16_t comment_length = le16(central.data() + pos + 32);
        entry.unix_mode = le16(central.data() + pos + 38);
        entry.local_header_offset = le32(central.data() + pos + 42);
        if (pos + 46 + name_length > central.size()) throw ZipError("truncated ZIP entry name");
        entry.name.assign(reinterpret_cast<const char*>(central.data() + pos + 46), name_length);

        // ZIP64 extra field (header id 0x0001) supplies sizes/offsets.
        if ((entry.compressed_size == 0xFFFFFFFF || entry.uncompressed_size == 0xFFFFFFFF ||
             entry.local_header_offset == 0xFFFFFFFF) && extra_length > 0) {
            size_t extra = pos + 46 + name_length;
            size_t extra_end = extra + extra_length;
            while (extra + 4 <= extra_end) {
                uint16_t id = le16(central.data() + extra);
                uint16_t size = le16(central.data() + extra + 2);
                extra += 4;
                if (extra + size > extra_end) break;
                if (id == 1) {
                    size_t field = extra;
                    if (entry.uncompressed_size == 0xFFFFFFFF && field + 8 <= extra + size) {
                        entry.uncompressed_size = le64(central.data() + field); field += 8;
                    }
                    if (entry.compressed_size == 0xFFFFFFFF && field + 8 <= extra + size) {
                        entry.compressed_size = le64(central.data() + field); field += 8;
                    }
                    if (entry.local_header_offset == 0xFFFFFFFF && field + 8 <= extra + size)
                        entry.local_header_offset = le64(central.data() + field);
                    break;
                }
                extra += size;
            }
        }
        entries_.push_back(std::move(entry));
        pos += 46 + name_length + extra_length + comment_length;
    }
}

const ZipEntry* ZipArchiveReader::entry_named(const std::string& name) const {
    for (const auto& entry : entries_) if (entry.name == name) return &entry;
    return nullptr;
}

void ZipArchiveReader::read_payload(const ZipEntry& entry, Progress progress,
                                    const std::function<void(const uint8_t*, size_t)>& sink) const {
    if (entry.compression_method != 0 && entry.compression_method != 8)
        throw ZipError("unsupported ZIP compression method " + std::to_string(entry.compression_method));
    if (entry.local_header_offset + 30 > file_length_) throw ZipError("ZIP local header out of bounds");

    std::ifstream file(path_, std::ios::binary);
    if (!file) throw ZipError("could not open ZIP archive");
    std::vector<uint8_t> header(30);
    file.seekg(static_cast<std::streamoff>(entry.local_header_offset));
    file.read(reinterpret_cast<char*>(header.data()), 30);
    if (le32(header.data()) != 0x04034b50) throw ZipError("invalid ZIP local file header");

    size_t name_length = le16(header.data() + 26);
    size_t extra_length = le16(header.data() + 28);
    uint64_t payload_offset = entry.local_header_offset + 30 + name_length + extra_length;
    if (payload_offset + entry.compressed_size > file_length_)
        throw ZipError("ZIP entry payload out of bounds");
    file.seekg(static_cast<std::streamoff>(payload_offset));

    const size_t chunk_size = 1 << 20;
    std::vector<uint8_t> input(chunk_size);
    std::vector<uint8_t> output(4 << 20);

    z_stream stream;
    std::memset(&stream, 0, sizeof(stream));
    bool deflate = entry.compression_method == 8;
    if (deflate && inflateInit2(&stream, -MAX_WBITS) != Z_OK) throw ZipError("could not initialize deflate");

    uint64_t remaining = entry.compressed_size;
    try {
        while (remaining > 0 || (deflate && stream.avail_out == 0)) {
            size_t wanted = static_cast<size_t>(std::min<uint64_t>(chunk_size, remaining));
            if (wanted > 0) {
                file.read(reinterpret_cast<char*>(input.data()), wanted);
                if (file.gcount() != static_cast<std::streamsize>(wanted)) throw ZipError("truncated ZIP entry");
                remaining -= wanted;
            }
            if (!deflate) {
                sink(input.data(), wanted);
            } else {
                stream.next_in = input.data();
                stream.avail_in = static_cast<uInt>(wanted);
                int flush = remaining == 0 ? Z_FINISH : Z_NO_FLUSH;
                do {
                    stream.next_out = output.data();
                    stream.avail_out = static_cast<uInt>(output.size());
                    int status = inflate(&stream, flush);
                    if (status != Z_OK && status != Z_STREAM_END && status != Z_BUF_ERROR)
                        throw ZipError("corrupt deflate data in ZIP entry " + entry.name);
                    size_t produced = output.size() - stream.avail_out;
                    if (produced) sink(output.data(), produced);
                    if (status == Z_STREAM_END) break;
                    if (stream.avail_in == 0 && stream.avail_out != 0) break;
                } while (true);
                if (remaining == 0 && stream.avail_in == 0 && flush == Z_FINISH) break;
            }
            if (progress) progress(1.0 - static_cast<double>(remaining) / std::max<uint64_t>(entry.compressed_size, 1));
        }
    } catch (...) {
        if (deflate) inflateEnd(&stream);
        throw;
    }
    if (deflate) inflateEnd(&stream);
    if (progress) progress(1.0);
}

std::vector<uint8_t> ZipArchiveReader::read(const ZipEntry& entry, Progress progress) const {
    std::vector<uint8_t> out;
    out.reserve(static_cast<size_t>(entry.uncompressed_size));
    read_payload(entry, std::move(progress), [&out](const uint8_t* bytes, size_t count) {
        out.insert(out.end(), bytes, bytes + count);
    });
    return out;
}

void ZipArchiveReader::stream_to_file(const ZipEntry& entry, const std::filesystem::path& destination,
                                      Progress progress) const {
    std::ofstream out(destination, std::ios::binary | std::ios::trunc);
    if (!out) throw ZipError("could not create extracted file: " + destination.string());
    read_payload(entry, std::move(progress), [&out](const uint8_t* bytes, size_t count) {
        out.write(reinterpret_cast<const char*>(bytes), static_cast<std::streamsize>(count));
    });
}

} // namespace platform
} // namespace podium
