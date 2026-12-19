#ifndef PODIUM_FIRMWARE_ROOTFS_HFSPLUS_VOLUME_H
#define PODIUM_FIRMWARE_ROOTFS_HFSPLUS_VOLUME_H

// was HFSPlusVolume.swift
//
// Portable reading of HFS+/HFSX volumes: volume header, B-trees, catalog,
// attributes, extents overflow and file forks.  Foundation's Data/URL are
// replaced by std::vector<uint8_t>/std::filesystem::path.

#include "podium_shared.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

namespace podium {
namespace firmware {

// ---------------------------------------------------------------------------
// Big/little-endian byte helpers (was the [UInt8] extension in the Swift file)
// ---------------------------------------------------------------------------

inline uint16_t be16(const std::vector<uint8_t>& bytes, size_t offset) {
    return static_cast<uint16_t>((static_cast<uint16_t>(bytes.at(offset)) << 8) |
                                 static_cast<uint16_t>(bytes.at(offset + 1)));
}
inline uint32_t be32(const std::vector<uint8_t>& bytes, size_t offset) {
    return (static_cast<uint32_t>(bytes.at(offset)) << 24) |
           (static_cast<uint32_t>(bytes.at(offset + 1)) << 16) |
           (static_cast<uint32_t>(bytes.at(offset + 2)) << 8) |
           static_cast<uint32_t>(bytes.at(offset + 3));
}
inline uint64_t be64(const std::vector<uint8_t>& bytes, size_t offset) {
    return (static_cast<uint64_t>(be32(bytes, offset)) << 32) |
           static_cast<uint64_t>(be32(bytes, offset + 4));
}
inline uint32_t le32(const std::vector<uint8_t>& bytes, size_t offset) {
    return static_cast<uint32_t>(bytes.at(offset)) |
           (static_cast<uint32_t>(bytes.at(offset + 1)) << 8) |
           (static_cast<uint32_t>(bytes.at(offset + 2)) << 16) |
           (static_cast<uint32_t>(bytes.at(offset + 3)) << 24);
}

inline void put_be16(std::vector<uint8_t>& bytes, uint16_t value, size_t offset) {
    if (bytes.size() < offset + 2) bytes.resize(offset + 2, 0);
    bytes[offset] = static_cast<uint8_t>(value >> 8);
    bytes[offset + 1] = static_cast<uint8_t>(value & 0xFF);
}
inline void put_be32(std::vector<uint8_t>& bytes, uint32_t value, size_t offset) {
    if (bytes.size() < offset + 4) bytes.resize(offset + 4, 0);
    for (int i = 0; i < 4; ++i) {
        bytes[offset + static_cast<size_t>(i)] = static_cast<uint8_t>(value >> (24 - 8 * i));
    }
}
inline void put_be64(std::vector<uint8_t>& bytes, uint64_t value, size_t offset) {
    put_be32(bytes, static_cast<uint32_t>(value >> 32), offset);
    put_be32(bytes, static_cast<uint32_t>(value & 0xFFFFFFFFu), offset + 4);
}
inline void append_be16(std::vector<uint8_t>& bytes, uint16_t value) {
    bytes.push_back(static_cast<uint8_t>(value >> 8));
    bytes.push_back(static_cast<uint8_t>(value & 0xFF));
}
inline void append_be32(std::vector<uint8_t>& bytes, uint32_t value) {
    append_be16(bytes, static_cast<uint16_t>(value >> 16));
    append_be16(bytes, static_cast<uint16_t>(value & 0xFFFF));
}

/// UTF-8 to UTF-16 code units as used by HFS catalog names.  Invalid UTF-8
/// throws std::invalid_argument; code points above the BMP become surrogates.
std::vector<uint16_t> utf8_to_utf16(const std::string& text);

// ---------------------------------------------------------------------------
// Errors
// ---------------------------------------------------------------------------

/// was `enum HFSPlusError`
class HFSPlusError : public FriendlyError {
public:
    enum class Kind { NotHFSPlus, Corrupt, Unsupported, MissingPath };

    HFSPlusError(Kind kind, const std::string& detail);
    Kind kind() const { return kind_; }

    static HFSPlusError not_hfs_plus();
    static HFSPlusError corrupt(const std::string& what);
    static HFSPlusError unsupported(const std::string& what);
    static HFSPlusError missing_path(const std::string& path);

private:
    Kind kind_;
};

// ---------------------------------------------------------------------------
// Byte source (was `protocol VolumeByteSource`)
// ---------------------------------------------------------------------------

class VolumeByteSource {
public:
    virtual ~VolumeByteSource() = default;
    virtual std::vector<uint8_t> readBytes(size_t count, uint64_t offset) = 0;
};

/// A volume stored as a plain file (a raw HFS+ image).
class FileVolumeSource : public VolumeByteSource {
public:
    explicit FileVolumeSource(const std::filesystem::path& path);
    std::vector<uint8_t> readBytes(size_t count, uint64_t offset) override;

private:
    mutable std::ifstream file_;
};

// ---------------------------------------------------------------------------
// On-disk structures
// ---------------------------------------------------------------------------

/// An HFS+ extent descriptor: a run of allocation blocks.
struct HFSPlusExtent {
    uint32_t start_block = 0;
    uint32_t block_count = 0;

    bool operator==(const HFSPlusExtent& other) const {
        return start_block == other.start_block && block_count == other.block_count;
    }
    bool operator!=(const HFSPlusExtent& other) const { return !(*this == other); }
};

/// `HFSPlusForkData`: a fork's size and its first eight extents (80 bytes).
struct HFSPlusForkData {
    static constexpr size_t byte_count = 80;

    uint64_t logical_size = 0;
    uint32_t clump_size = 0;
    uint32_t total_blocks = 0;
    std::array<HFSPlusExtent, 8> extents{};

    HFSPlusForkData() = default;
    HFSPlusForkData(const std::vector<uint8_t>& bytes, size_t offset);

    void write_into(std::vector<uint8_t>& bytes, size_t offset) const;

    /// One contiguous run of `block_count` blocks at `start_block`.
    static HFSPlusForkData contiguous(uint64_t logical_size, uint32_t start_block,
                                      uint32_t block_count, uint32_t clump_size = 0);

    bool operator==(const HFSPlusForkData& other) const;
    bool operator!=(const HFSPlusForkData& other) const { return !(*this == other); }
};

/// The volume header at byte 1024 (TN1150), kept as raw bytes with accessors
/// for the fields Podium reads or rewrites.
struct HFSPlusVolumeHeader {
    static constexpr uint64_t offset = 1024;
    static constexpr size_t byte_count = 512;
    static constexpr uint16_t signature_hfs_plus = 0x482B;  // "H+"
    static constexpr uint16_t signature_hfsx = 0x4858;      // "HX"
    static constexpr uint32_t journaled_attribute = 1u << 13;
    static constexpr uint32_t unmounted_attribute = 1u << 8;
    static constexpr uint32_t inconsistent_attribute = 1u << 11;

    std::vector<uint8_t> bytes;

    HFSPlusVolumeHeader() : bytes(byte_count, 0) {}
    explicit HFSPlusVolumeHeader(std::vector<uint8_t> raw) : bytes(std::move(raw)) {}

    uint16_t signature() const { return be16(bytes, 0); }
    uint32_t attributes() const { return be32(bytes, 4); }
    void set_attributes(uint32_t value) { put_be32(bytes, value, 4); }
    uint32_t block_size() const { return be32(bytes, 40); }
    uint32_t total_blocks() const { return be32(bytes, 44); }
    uint32_t free_blocks() const { return be32(bytes, 48); }
    uint32_t next_catalog_id() const { return be32(bytes, 64); }
    void set_next_catalog_id(uint32_t value) { put_be32(bytes, value, 64); }
    uint32_t modify_date() const { return be32(bytes, 16); }

    HFSPlusForkData allocation_file() const { return HFSPlusForkData(bytes, 112); }
    HFSPlusForkData extents_file() const { return HFSPlusForkData(bytes, 192); }
    HFSPlusForkData catalog_file() const { return HFSPlusForkData(bytes, 272); }
    HFSPlusForkData attributes_file() const { return HFSPlusForkData(bytes, 352); }
};

/// Fixed B-tree header record fields (`BTHeaderRec`).
struct BTreeHeader {
    uint16_t tree_depth = 0;
    uint32_t root_node = 0;
    uint32_t leaf_records = 0;
    uint32_t first_leaf_node = 0;
    uint32_t last_leaf_node = 0;
    uint16_t node_size = 0;
    uint16_t max_key_length = 0;
    uint32_t total_nodes = 0;
    uint32_t free_nodes = 0;
    uint32_t clump_size = 0;
    uint8_t btree_type = 0;
    uint8_t key_compare_type = 0;
    uint32_t attributes = 0;

    explicit BTreeHeader(const std::vector<uint8_t>& node);  // parse at offset 14
    BTreeHeader(uint16_t node_size_, uint16_t max_key_length_, uint32_t clump_size_,
                uint8_t btree_type_, uint8_t key_compare_type_, uint32_t attributes_);
    BTreeHeader() = default;
};

/// Key and data bytes of one B-tree leaf record.
struct BTreeRecord {
    std::vector<uint8_t> key;
    std::vector<uint8_t> data;
};

/// A catalog leaf record, decoded just enough to rebuild the volume.  The
/// record's bytes are kept verbatim; only fork data and counts are rewritten.
struct HFSPlusCatalogRecord {
    static constexpr uint16_t folder_type = 1;
    static constexpr uint16_t file_type = 2;
    static constexpr uint16_t folder_thread_type = 3;
    static constexpr uint16_t file_thread_type = 4;
    static constexpr uint16_t has_attributes_flag = 0x0004;
    static constexpr uint16_t has_folder_count_flag = 0x0010;
    /// UF_COMPRESSED: contents live in com.apple.decmpfs + resource fork.
    static constexpr uint8_t compressed_owner_flag = 0x20;

    uint32_t parent_id = 0;
    std::vector<uint16_t> name;
    std::vector<uint8_t> data;

    uint16_t record_type() const { return be16(data, 0); }
    bool is_folder() const { return record_type() == folder_type; }
    bool is_file() const { return record_type() == file_type; }
    bool is_thread() const {
        return record_type() == folder_thread_type || record_type() == file_thread_type;
    }
    uint32_t catalog_node_id() const { return be32(data, 8); }
    uint32_t thread_parent_id() const { return be32(data, 4); }

    uint16_t flags() const { return be16(data, 2); }
    void set_flags(uint16_t value) { put_be16(data, value, 2); }
    uint32_t valence() const { return be32(data, 4); }
    void set_valence(uint32_t value) { put_be32(data, value, 4); }
    uint32_t folder_count() const { return be32(data, 84); }
    void set_folder_count(uint32_t value) { put_be32(data, value, 84); }
    uint16_t file_mode() const { return be16(data, 42); }
    bool is_compressed() const {
        return is_file() && (data.at(41) & compressed_owner_flag) != 0;
    }
    void set_compressed(bool value) {
        if (!is_file()) return;
        data.at(41) = value ? static_cast<uint8_t>(data.at(41) | compressed_owner_flag)
                            : static_cast<uint8_t>(data.at(41) & ~compressed_owner_flag);
    }
    uint32_t file_type_code() const { return be32(data, 48); }
    uint32_t file_creator() const { return be32(data, 52); }

    HFSPlusForkData data_fork() const { return HFSPlusForkData(data, 88); }
    void set_data_fork(const HFSPlusForkData& fork) { fork.write_into(data, 88); }
    HFSPlusForkData resource_fork() const { return HFSPlusForkData(data, 168); }
    void set_resource_fork(const HFSPlusForkData& fork) { fork.write_into(data, 168); }

    bool is_hard_link() const {
        return is_file() && file_type_code() == 0x686C6E6Bu && file_creator() == 0x6866732Bu;
    }
    bool is_symbolic_link() const {
        return is_file() && file_type_code() == 0x736C6E6Bu && file_creator() == 0x72686170u;
    }

    std::vector<uint8_t> key() const { return make_key(parent_id, name); }
    static std::vector<uint8_t> make_key(uint32_t parent, const std::vector<uint16_t>& name_);

    /// HFSX binary ordering: parent ID, then unsigned UTF-16 code units.
    static bool in_key_order(const HFSPlusCatalogRecord& a, const HFSPlusCatalogRecord& b);
    static HFSPlusCatalogRecord thread_for(const HFSPlusCatalogRecord& item);
};

/// An extended attribute record (attributes B-tree leaf).
struct HFSPlusAttributeRecord {
    static constexpr uint32_t inline_data_type = 0x10;

    uint32_t file_id = 0;
    uint32_t start_block = 0;
    std::vector<uint16_t> name;
    std::vector<uint8_t> data;

    uint32_t record_type() const { return be32(data, 0); }
    std::optional<std::vector<uint8_t>> inline_data() const;
    std::vector<uint8_t> key() const;
    static bool in_key_order(const HFSPlusAttributeRecord& a, const HFSPlusAttributeRecord& b);
};

// ---------------------------------------------------------------------------
// Volume reader
// ---------------------------------------------------------------------------

/// Reads an HFS+/HFSX volume: its header, catalog, attributes and file forks.
class HFSPlusVolume {
public:
    static constexpr uint32_t root_folder_id = 2;

    explicit HFSPlusVolume(std::shared_ptr<VolumeByteSource> source);
    explicit HFSPlusVolume(VolumeByteSource& source);  // non-owning
    explicit HFSPlusVolume(const std::filesystem::path& path);

    const HFSPlusVolumeHeader& header() const { return header_; }
    int block_size() const { return block_size_; }

    /// Every extent of a fork, including extents in the overflow file.
    std::vector<HFSPlusExtent> extents_of(const HFSPlusForkData& fork, uint32_t file_id,
                                          uint8_t fork_type) const;

    /// Streams `logical_size` bytes through `body`, chunked at `chunk_blocks`.
    void read_fork(const HFSPlusForkData& fork, uint32_t file_id, uint8_t fork_type,
                   const std::function<void(const std::vector<uint8_t>&)>& body,
                   size_t chunk_blocks = 256) const;
    std::vector<uint8_t> read_whole_fork(const HFSPlusForkData& fork, uint32_t file_id,
                                         uint8_t fork_type) const;

    std::optional<BTreeHeader> btree_header_of(const HFSPlusForkData& fork, uint32_t file_id) const;
    std::vector<BTreeRecord> leaf_records_of_special_fork(const HFSPlusForkData& fork,
                                                          uint32_t file_id) const;

    std::vector<HFSPlusCatalogRecord> catalog_records() const;
    std::vector<HFSPlusAttributeRecord> attribute_records() const;

    /// Catalog lookups by parent CNID/name or by a '/' separated path.
    std::optional<HFSPlusCatalogRecord> catalog_record_named(
        uint32_t parent_id, const std::vector<uint16_t>& name) const;
    std::optional<HFSPlusCatalogRecord> catalog_record_at_path(const std::string& path) const;

private:
    void initialize();
    std::vector<uint8_t> read_fork_range(const HFSPlusForkData& fork, uint32_t file_id,
                                         uint64_t offset, size_t count) const;

    std::shared_ptr<VolumeByteSource> source_;
    HFSPlusVolumeHeader header_;
    int block_size_ = 0;
    /// (fileID << 8 | forkType) -> extents past the first eight.
    std::unordered_map<uint64_t, std::vector<HFSPlusExtent>> overflow_extents_;
};

}  // namespace firmware
}  // namespace podium

#endif  // PODIUM_FIRMWARE_ROOTFS_HFSPLUS_VOLUME_H
