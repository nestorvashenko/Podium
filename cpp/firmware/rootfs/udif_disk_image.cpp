// was UDIFDiskImage.swift
#include "udif_disk_image.h"

#include "plist.h"
#include "platform/portable_aes.h"
#include "platform/portable_hash.h"

#if PODIUM_HAVE_OPENSSL
#include <openssl/evp.h>
#include <openssl/hmac.h>
#endif
#include <zlib.h>

#include <algorithm>
#include <cstring>
#include <limits>
#include <system_error>
#include <utility>

namespace podium {
namespace firmware {

namespace {

/// Raw DEFLATE stream (zlib's 2-byte header already removed).
std::vector<uint8_t> inflate_raw(const uint8_t* input, size_t input_size, size_t expected) {
    std::vector<uint8_t> out(expected);
    if (expected == 0) return out;
    if (input_size > std::numeric_limits<uInt>::max() ||
        expected > std::numeric_limits<uInt>::max()) {
        throw DiskImageError(DiskImageError::Kind::Corrupt, "compressed chunk is too large");
    }
    z_stream stream;
    std::memset(&stream, 0, sizeof(stream));
    if (inflateInit2(&stream, -MAX_WBITS) != Z_OK) {
        throw DiskImageError(DiskImageError::Kind::Corrupt, "cannot initialize zlib");
    }
    stream.next_in = const_cast<Bytef*>(input);
    stream.avail_in = static_cast<uInt>(input_size);
    stream.next_out = out.data();
    stream.avail_out = static_cast<uInt>(expected);
    const int status = inflate(&stream, Z_FINISH);
    const uLong produced = stream.total_out;
    inflateEnd(&stream);
    if (status != Z_STREAM_END || produced != expected) {
        throw DiskImageError(DiskImageError::Kind::Corrupt,
                             "chunk inflated to " + std::to_string(produced) + " of " +
                                 std::to_string(expected) + " bytes");
    }
    return out;
}

}  // namespace

// ---------------------------------------------------------------------------
// Errors
// ---------------------------------------------------------------------------

DiskImageError::DiskImageError(Kind kind, const std::string& detail)
    : FriendlyError(kind == Kind::NotUDIF ? "Not a UDIF disk image." :
                    kind == Kind::NoHFSPartition ? "The disk image has no HFS partition." :
                    kind == Kind::UnsupportedChunk ? "Unsupported disk image chunk type." :
                    "The disk image is corrupt.",
                    detail),
      kind_(kind) {}

EncryptedDiskImageError::EncryptedDiskImageError(Kind kind, const std::string& detail)
    : FriendlyError(kind == Kind::NotEncrypted ? "Not an encrypted disk image." :
                    kind == Kind::BadKey ? "The image decryption key has the wrong length." :
                    "Image decryption failed.",
                    detail),
      kind_(kind) {}

// ---------------------------------------------------------------------------
// UDIFDiskImage
// ---------------------------------------------------------------------------

UDIFDiskImage::UDIFDiskImage(const std::filesystem::path& path,
                             const std::string& partition_name_containing) {
    std::error_code ec;
    const uint64_t file_size = std::filesystem::file_size(path, ec);
    if (ec) throw DiskImageError(DiskImageError::Kind::NotUDIF, "cannot stat image: " + path.string());
    file_.open(path, std::ios::binary | std::ios::in);
    if (!file_) throw DiskImageError(DiskImageError::Kind::NotUDIF, "cannot open image: " + path.string());
    if (file_size < 512) {
        throw DiskImageError(DiskImageError::Kind::NotUDIF, "image is shorter than its trailer");
    }

    const std::vector<uint8_t> trailer = read_at(file_size - 512, 512);
    if (std::memcmp(trailer.data(), "koly", 4) != 0) {
        throw DiskImageError(DiskImageError::Kind::NotUDIF, "missing koly trailer");
    }
    const uint64_t data_fork_offset = be64(trailer, 24);
    const uint64_t xml_offset = be64(trailer, 0xD8);
    const uint64_t xml_length = be64(trailer, 0xE0);
    if (xml_offset > file_size || xml_length > file_size - xml_offset) {
        throw DiskImageError(DiskImageError::Kind::Corrupt, "plist outside the file");
    }
    const std::vector<uint8_t> xml = read_at(xml_offset, static_cast<size_t>(xml_length));
    const platform::PlistValue plist = platform::parse_plist(xml);
    const platform::PlistValue& blkx = plist["resource-fork"]["blkx"];
    if (blkx.type() != platform::PlistValue::Type::Array) {
        throw DiskImageError(DiskImageError::Kind::Corrupt, "no blkx table");
    }

    bool found_partition = false;
    for (const platform::PlistValue& partition : blkx.as_array()) {
        const std::string& name = partition["Name"].as_string();
        if (name.find(partition_name_containing) == std::string::npos) continue;
        const platform::PlistValue& data = partition["Data"];
        if (data.type() != platform::PlistValue::Type::Data) {
            throw DiskImageError(DiskImageError::Kind::Corrupt, "blkx partition has no Data");
        }
        const std::vector<uint8_t>& mish = data.as_data();
        if (mish.size() < 204 || std::memcmp(mish.data(), "mish", 4) != 0) {
            throw DiskImageError(DiskImageError::Kind::Corrupt, "bad mish header");
        }
        const uint64_t partition_sectors = be64(mish, 16);
        const uint64_t chunk_data_offset = be64(mish, 24);
        const size_t count = be32(mish, 200);
        if (mish.size() < 204 + count * 40) {
            throw DiskImageError(DiskImageError::Kind::Corrupt, "truncated chunk table");
        }
        std::vector<UDIFChunk> chunks;
        chunks.reserve(count);
        for (size_t index = 0; index < count; ++index) {
            const size_t o = 204 + index * 40;
            const uint32_t type = be32(mish, o);
            if (type == comment_chunk || type == terminator_chunk) continue;
            chunks.push_back(UDIFChunk{
                type,
                be64(mish, o + 8),
                be64(mish, o + 16),
                data_fork_offset + chunk_data_offset + be64(mish, o + 24),
                be64(mish, o + 32),
            });
        }
        std::sort(chunks.begin(), chunks.end(), [](const UDIFChunk& a, const UDIFChunk& b) {
            return a.first_sector < b.first_sector;
        });
        chunks_ = std::move(chunks);
        partition_name_ = name;
        length_ = partition_sectors * sector_size;
        found_partition = true;
        break;
    }
    if (!found_partition) {
        throw DiskImageError(DiskImageError::Kind::NoHFSPartition, partition_name_containing);
    }
}

std::vector<uint8_t> UDIFDiskImage::read_at(uint64_t offset, size_t count) const {
    std::vector<uint8_t> bytes(count);
    if (count == 0) return bytes;
    if (offset > static_cast<uint64_t>(std::numeric_limits<std::streamoff>::max())) {
        throw DiskImageError(DiskImageError::Kind::Corrupt, "read offset out of range");
    }
    file_.clear();
    file_.seekg(static_cast<std::streamoff>(offset), std::ios::beg);
    file_.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(count));
    if (static_cast<size_t>(file_.gcount()) != count) {
        throw DiskImageError(DiskImageError::Kind::Corrupt,
                             "read failed at " + std::to_string(offset));
    }
    return bytes;
}

std::vector<uint8_t> UDIFDiskImage::readBytes(size_t count, uint64_t offset) {
    if (offset > length_ || count > length_ - offset) {
        throw DiskImageError(DiskImageError::Kind::Corrupt, "read past the partition's end");
    }
    std::vector<uint8_t> out;
    out.reserve(count);
    uint64_t position = offset;
    const uint64_t end = offset + count;
    while (position < end) {
        const uint64_t sector = position / sector_size;
        const int index = chunk_index_containing(sector);
        if (index < 0) {
            throw DiskImageError(DiskImageError::Kind::Corrupt,
                                 "no chunk covers sector " + std::to_string(sector));
        }
        const UDIFChunk& chunk = chunks_[static_cast<size_t>(index)];
        const uint64_t chunk_start = chunk.first_sector * sector_size;
        const uint64_t chunk_end = chunk_start + chunk.sector_count * sector_size;
        const uint64_t take = std::min(end, chunk_end) - position;
        if (take == 0) {
            throw DiskImageError(DiskImageError::Kind::Corrupt, "empty chunk span");
        }
        if (is_zero_chunk(chunk.type)) {
            out.insert(out.end(), static_cast<size_t>(take), 0);
        } else {
            const std::vector<uint8_t> bytes = decoded(static_cast<size_t>(index));
            const size_t from = static_cast<size_t>(position - chunk_start);
            if (from > bytes.size() || take > bytes.size() - from) {
                throw DiskImageError(DiskImageError::Kind::Corrupt, "chunk data is short");
            }
            out.insert(out.end(), bytes.begin() + static_cast<std::ptrdiff_t>(from),
                        bytes.begin() + static_cast<std::ptrdiff_t>(from + take));
        }
        position += take;
    }
    return out;
}

int UDIFDiskImage::chunk_index_containing(uint64_t sector) const {
    if (chunks_.empty()) return -1;
    int64_t low = 0;
    int64_t high = static_cast<int64_t>(chunks_.size()) - 1;
    while (low <= high) {
        const int64_t mid = low + (high - low) / 2;
        const UDIFChunk& chunk = chunks_[static_cast<size_t>(mid)];
        if (sector < chunk.first_sector) {
            high = mid - 1;
        } else if (sector >= chunk.first_sector + chunk.sector_count) {
            low = mid + 1;
        } else {
            return static_cast<int>(mid);
        }
    }
    return -1;
}

std::vector<uint8_t> UDIFDiskImage::decoded(size_t index) {
    const auto hit = std::find_if(cache_.begin(), cache_.end(),
                                  [index](const std::pair<size_t, std::vector<uint8_t>>& entry) {
                                      return entry.first == index;
                                  });
    if (hit != cache_.end()) {
        std::pair<size_t, std::vector<uint8_t>> entry = std::move(*hit);
        cache_.erase(hit);
        cache_.push_back(std::move(entry));  // most recently used at the back
        return cache_.back().second;
    }

    const UDIFChunk& chunk = chunks_[index];
    const uint64_t byte_size = chunk.sector_count * sector_size;
    if (byte_size > std::numeric_limits<size_t>::max() ||
        chunk.data_length > std::numeric_limits<size_t>::max()) {
        throw DiskImageError(DiskImageError::Kind::Corrupt, "chunk is too large");
    }
    const std::vector<uint8_t> stored =
        read_at(chunk.data_offset, static_cast<size_t>(chunk.data_length));
    std::vector<uint8_t> bytes;
    if (chunk.type == raw_chunk) {
        if (stored.size() < byte_size) {
            throw DiskImageError(DiskImageError::Kind::Corrupt, "short raw chunk");
        }
        bytes.assign(stored.begin(), stored.begin() + static_cast<std::ptrdiff_t>(byte_size));
    } else if (chunk.type == zlib_chunk) {
        // The stored bytes have a 2-byte zlib header; the remaining stream
        // is raw DEFLATE, just as Compression.framework's COMPRESSION_ZLIB.
        if (stored.size() <= 2) {
            throw DiskImageError(DiskImageError::Kind::Corrupt, "empty zlib chunk");
        }
        bytes = inflate_raw(stored.data() + 2, stored.size() - 2, static_cast<size_t>(byte_size));
    } else {
        char detail[32];
        std::snprintf(detail, sizeof(detail), "0x%08x", chunk.type);
        throw DiskImageError(DiskImageError::Kind::UnsupportedChunk, detail);
    }
    cache_.emplace_back(index, bytes);
    if (cache_.size() > 8) cache_.erase(cache_.begin());
    return bytes;
}

// ---------------------------------------------------------------------------
// EncryptedDiskImageDecryptor
// ---------------------------------------------------------------------------

EncryptedDiskImageDecryptor::EncryptedDiskImageDecryptor(const std::vector<uint8_t>& key,
                                                         Output output)
    : output_(std::move(output)) {
    if (key.size() != 36) {
        throw EncryptedDiskImageError(EncryptedDiskImageError::Kind::BadKey,
                                      "expected a 36-byte key");
    }
    aes_key_.assign(key.begin(), key.begin() + 16);
    hmac_key_.assign(key.begin() + 16, key.end());
}

void EncryptedDiskImageDecryptor::feed(const uint8_t* bytes, size_t count) {
    if (count > 0) pending_.insert(pending_.end(), bytes, bytes + count);

    if (!header_parsed_) {
        if (pending_.size() < 72) return;
        if (std::memcmp(pending_.data(), "encrcdsa", 8) != 0) {
            throw EncryptedDiskImageError(EncryptedDiskImageError::Kind::NotEncrypted,
                                          "missing encrcdsa header");
        }
        block_size_ = be32(pending_, 52);
        remaining_ = be64(pending_, 56);
        data_offset_ = be64(pending_, 64);
        if (block_size_ < 16 || block_size_ % 16 != 0) {
            throw EncryptedDiskImageError(EncryptedDiskImageError::Kind::NotEncrypted,
                                          "invalid encryption block size");
        }
        header_parsed_ = true;
    }

    if (consumed_ < data_offset_) {
        const size_t skip = static_cast<size_t>(
            std::min<uint64_t>(pending_.size(), data_offset_ - consumed_));
        pending_.erase(pending_.begin(), pending_.begin() + static_cast<std::ptrdiff_t>(skip));
        consumed_ += skip;
        if (consumed_ < data_offset_) return;
    }

    const size_t whole_blocks = pending_.size() / block_size_;
    if (whole_blocks == 0 || remaining_ == 0) return;

    std::vector<uint8_t> plain(whole_blocks * block_size_);
    for (size_t block = 0; block < whole_blocks; ++block) {
        decrypt_block(pending_.data() + block * block_size_,
                      plain.data() + block * block_size_);
    }
    pending_.erase(pending_.begin(),
                   pending_.begin() + static_cast<std::ptrdiff_t>(whole_blocks * block_size_));
    consumed_ += static_cast<uint64_t>(whole_blocks * block_size_);

    const size_t take = static_cast<size_t>(std::min<uint64_t>(plain.size(), remaining_));
    remaining_ -= take;
    if (take == plain.size()) {
        output_(plain);
    } else {
        output_(std::vector<uint8_t>(plain.begin(), plain.begin() + static_cast<std::ptrdiff_t>(take)));
    }
}

std::vector<uint8_t> EncryptedDiskImageDecryptor::mac_for(const uint8_t* data, size_t length) const {
#if PODIUM_HAVE_OPENSSL
    unsigned char mac[EVP_MAX_MD_SIZE];
    unsigned int mac_length = 0;
    if (HMAC(EVP_sha1(), hmac_key_.data(), static_cast<int>(hmac_key_.size()), data,
             static_cast<int>(length), mac, &mac_length) == nullptr || mac_length != 20)
        throw EncryptedDiskImageError(EncryptedDiskImageError::Kind::CryptoFailed, "HMAC-SHA1 failed");
    return std::vector<uint8_t>(mac, mac + 20);
#else
    const auto digest = platform::hmac_sha1(hmac_key_, std::vector<uint8_t>(data, data + length));
    return std::vector<uint8_t>(digest.begin(), digest.end());
#endif
}

void EncryptedDiskImageDecryptor::decrypt_block(const uint8_t* cipher, uint8_t* plain) {
    // blockNumber, big-endian (Swift: `var number = blockNumber.bigEndian`).
    const uint32_t number = block_number_++;
    std::array<uint8_t, 4> number_bytes = {
        static_cast<uint8_t>(number >> 24), static_cast<uint8_t>(number >> 16),
        static_cast<uint8_t>(number >> 8), static_cast<uint8_t>(number)};
    std::vector<uint8_t> mac = mac_for(number_bytes.data(), number_bytes.size());
    if (mac.size() != 20) {
        throw EncryptedDiskImageError(EncryptedDiskImageError::Kind::CryptoFailed,
                                      "HMAC-SHA1 failed");
    }
    std::vector<uint8_t> iv(mac.begin(), mac.end());
    std::vector<uint8_t> ciphertext(cipher, cipher + block_size_);
    std::vector<uint8_t> decrypted;
#if PODIUM_HAVE_OPENSSL
    EVP_CIPHER_CTX* ctx = EVP_CIPHER_CTX_new();
    if (!ctx) {
        throw EncryptedDiskImageError(EncryptedDiskImageError::Kind::CryptoFailed,
                                      "cannot allocate cipher context");
    }
    int produced = 0;
    int final_produced = 0;
    const bool ok = EVP_DecryptInit_ex(ctx, EVP_aes_128_cbc(), nullptr, aes_key_.data(), mac.data()) == 1 &&
                    EVP_CIPHER_CTX_set_padding(ctx, 0) == 1 &&
                    EVP_DecryptUpdate(ctx, plain, &produced, cipher, static_cast<int>(block_size_)) == 1 &&
                    EVP_DecryptFinal_ex(ctx, plain + produced, &final_produced) == 1 &&
                    final_produced == 0 && produced == static_cast<int>(block_size_);
    EVP_CIPHER_CTX_free(ctx);
    if (!ok) {
        throw EncryptedDiskImageError(EncryptedDiskImageError::Kind::CryptoFailed,
                                      "AES-128-CBC decryption failed");
    }
#else
    decrypted = platform::aes_cbc_decrypt(ciphertext, aes_key_, iv);
    if (decrypted.size() != block_size_) {
        throw EncryptedDiskImageError(EncryptedDiskImageError::Kind::CryptoFailed,
                                      "AES-128-CBC decryption failed");
    }
    std::memcpy(plain, decrypted.data(), block_size_);
#endif
}

}  // namespace firmware
}  // namespace podium
