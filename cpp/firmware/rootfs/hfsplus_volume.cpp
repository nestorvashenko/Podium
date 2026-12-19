// was HFSPlusVolume.swift
#include "hfsplus_volume.h"

#include <algorithm>
#include <cstring>
#include <limits>
#include <utility>

namespace podium {
namespace firmware {

// ---------------------------------------------------------------------------
// Errors
// ---------------------------------------------------------------------------

HFSPlusError::HFSPlusError(Kind kind, const std::string& detail)
    : FriendlyError(
          kind == Kind::NotHFSPlus ? "Not an HFS+ volume." :
          kind == Kind::Corrupt ? "The HFS+ volume is corrupt." :
          kind == Kind::Unsupported ? "Unsupported HFS+ feature." :
          "A path is missing from the HFS+ volume.",
          detail),
      kind_(kind) {}

HFSPlusError HFSPlusError::not_hfs_plus() { return HFSPlusError(Kind::NotHFSPlus, "invalid volume signature"); }
HFSPlusError HFSPlusError::corrupt(const std::string& what) { return HFSPlusError(Kind::Corrupt, what); }
HFSPlusError HFSPlusError::unsupported(const std::string& what) { return HFSPlusError(Kind::Unsupported, what); }
HFSPlusError HFSPlusError::missing_path(const std::string& path) {
    return HFSPlusError(Kind::MissingPath, path);
}

// ---------------------------------------------------------------------------
// UTF-8 / UTF-16
// ---------------------------------------------------------------------------

std::vector<uint16_t> utf8_to_utf16(const std::string& text) {
    std::vector<uint16_t> out;
    out.reserve(text.size());
    size_t i = 0;
    while (i < text.size()) {
        const uint8_t first = static_cast<uint8_t>(text[i]);
        uint32_t code_point = 0;
        size_t extra = 0;
        if (first < 0x80) {
            code_point = first;
        } else if ((first & 0xE0) == 0xC0) {
            code_point = first & 0x1F;
            extra = 1;
        } else if ((first & 0xF0) == 0xE0) {
            code_point = first & 0x0F;
            extra = 2;
        } else if ((first & 0xF8) == 0xF0) {
            code_point = first & 0x07;
            extra = 3;
        } else {
            throw std::invalid_argument("invalid UTF-8 lead byte");
        }
        if (i + extra >= text.size()) throw std::invalid_argument("truncated UTF-8 sequence");
        for (size_t j = 1; j <= extra; ++j) {
            const uint8_t next = static_cast<uint8_t>(text[i + j]);
            if ((next & 0xC0) != 0x80) throw std::invalid_argument("invalid UTF-8 continuation byte");
            code_point = (code_point << 6) | (next & 0x3F);
        }
        i += extra + 1;
        if (code_point > 0x10FFFF) throw std::invalid_argument("UTF-8 code point out of range");
        if (code_point >= 0x10000) {
            code_point -= 0x10000;
            out.push_back(static_cast<uint16_t>(0xD800 + (code_point >> 10)));
            out.push_back(static_cast<uint16_t>(0xDC00 + (code_point & 0x3FF)));
        } else {
            out.push_back(static_cast<uint16_t>(code_point));
        }
    }
    return out;
}

// ---------------------------------------------------------------------------
// Byte source
// ---------------------------------------------------------------------------

FileVolumeSource::FileVolumeSource(const std::filesystem::path& path) {
    file_.open(path, std::ios::binary | std::ios::in);
    if (!file_) {
        throw HFSPlusError::corrupt("cannot open volume image: " + path.string());
    }
}

std::vector<uint8_t> FileVolumeSource::readBytes(size_t count, uint64_t offset) {
    std::vector<uint8_t> bytes(count);
    if (count == 0) return bytes;
    if (offset > static_cast<uint64_t>(std::numeric_limits<std::streamoff>::max())) {
        throw HFSPlusError::corrupt("read offset out of range");
    }
    file_.clear();
    file_.seekg(static_cast<std::streamoff>(offset), std::ios::beg);
    if (!file_) throw HFSPlusError::corrupt("cannot seek volume image");
    file_.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(count));
    if (static_cast<size_t>(file_.gcount()) != count) {
        throw HFSPlusError::corrupt("read past the end of the image at " + std::to_string(offset));
    }
    return bytes;
}

// ---------------------------------------------------------------------------
// Forks
// ---------------------------------------------------------------------------

HFSPlusForkData::HFSPlusForkData(const std::vector<uint8_t>& bytes, size_t offset) {
    logical_size = be64(bytes, offset);
    clump_size = be32(bytes, offset + 8);
    total_blocks = be32(bytes, offset + 12);
    for (size_t i = 0; i < 8; ++i) {
        extents[i] = HFSPlusExtent{be32(bytes, offset + 16 + i * 8),
                                   be32(bytes, offset + 20 + i * 8)};
    }
}

void HFSPlusForkData::write_into(std::vector<uint8_t>& bytes, size_t offset) const {
    put_be64(bytes, logical_size, offset);
    put_be32(bytes, clump_size, offset + 8);
    put_be32(bytes, total_blocks, offset + 12);
    for (size_t i = 0; i < extents.size(); ++i) {
        put_be32(bytes, extents[i].start_block, offset + 16 + i * 8);
        put_be32(bytes, extents[i].block_count, offset + 20 + i * 8);
    }
}

HFSPlusForkData HFSPlusForkData::contiguous(uint64_t logical_size_, uint32_t start_block,
                                            uint32_t block_count, uint32_t clump_size_) {
    HFSPlusForkData fork;
    fork.logical_size = logical_size_;
    fork.clump_size = clump_size_;
    fork.total_blocks = block_count;
    if (block_count > 0) fork.extents[0] = HFSPlusExtent{start_block, block_count};
    return fork;
}

bool HFSPlusForkData::operator==(const HFSPlusForkData& other) const {
    return logical_size == other.logical_size && clump_size == other.clump_size &&
           total_blocks == other.total_blocks && extents == other.extents;
}

// ---------------------------------------------------------------------------
// B-trees / records
// ---------------------------------------------------------------------------

BTreeHeader::BTreeHeader(const std::vector<uint8_t>& node) {
    const size_t o = 14;
    tree_depth = be16(node, o);
    root_node = be32(node, o + 2);
    leaf_records = be32(node, o + 6);
    first_leaf_node = be32(node, o + 10);
    last_leaf_node = be32(node, o + 14);
    node_size = be16(node, o + 18);
    max_key_length = be16(node, o + 20);
    total_nodes = be32(node, o + 22);
    free_nodes = be32(node, o + 26);
    clump_size = be32(node, o + 32);
    btree_type = node.at(o + 36);
    key_compare_type = node.at(o + 37);
    attributes = be32(node, o + 38);
}

BTreeHeader::BTreeHeader(uint16_t node_size_, uint16_t max_key_length_, uint32_t clump_size_,
                         uint8_t btree_type_, uint8_t key_compare_type_, uint32_t attributes_)
    : node_size(node_size_), max_key_length(max_key_length_), clump_size(clump_size_),
      btree_type(btree_type_), key_compare_type(key_compare_type_), attributes(attributes_) {}

std::vector<uint8_t> HFSPlusCatalogRecord::make_key(uint32_t parent,
                                                     const std::vector<uint16_t>& name_) {
    std::vector<uint8_t> key;
    key.reserve(8 + name_.size() * 2);
    append_be16(key, static_cast<uint16_t>(6 + name_.size() * 2));
    append_be32(key, parent);
    append_be16(key, static_cast<uint16_t>(name_.size()));
    for (uint16_t unit : name_) append_be16(key, unit);
    return key;
}

bool HFSPlusCatalogRecord::in_key_order(const HFSPlusCatalogRecord& a,
                                        const HFSPlusCatalogRecord& b) {
    if (a.parent_id != b.parent_id) return a.parent_id < b.parent_id;
    return a.name < b.name;
}

HFSPlusCatalogRecord HFSPlusCatalogRecord::thread_for(const HFSPlusCatalogRecord& item) {
    std::vector<uint8_t> data;
    data.reserve(12 + item.name.size() * 2);
    append_be16(data, item.is_folder() ? folder_thread_type : file_thread_type);
    append_be16(data, 0);
    append_be32(data, item.parent_id);
    append_be16(data, static_cast<uint16_t>(item.name.size()));
    for (uint16_t unit : item.name) append_be16(data, unit);
    return HFSPlusCatalogRecord{item.catalog_node_id(), {}, std::move(data)};
}

std::optional<std::vector<uint8_t>> HFSPlusAttributeRecord::inline_data() const {
    if (record_type() != inline_data_type || data.size() < 16) return std::nullopt;
    // HFS+ is big-endian throughout, including the attribute's attrSize
    // field (Swift: `data.be32(12)`). The decmpfs *payload* after it is
    // little-endian, but its length is not.
    const size_t size = be32(data, 12);
    if (data.size() < 16 + size) return std::nullopt;
    return std::vector<uint8_t>(data.begin() + 16, data.begin() + 16 + static_cast<std::ptrdiff_t>(size));
}

std::vector<uint8_t> HFSPlusAttributeRecord::key() const {
    std::vector<uint8_t> result;
    result.reserve(14 + name.size() * 2);
    append_be16(result, static_cast<uint16_t>(12 + name.size() * 2));
    append_be16(result, 0);
    append_be32(result, file_id);
    append_be32(result, start_block);
    append_be16(result, static_cast<uint16_t>(name.size()));
    for (uint16_t unit : name) append_be16(result, unit);
    return result;
}

bool HFSPlusAttributeRecord::in_key_order(const HFSPlusAttributeRecord& a,
                                          const HFSPlusAttributeRecord& b) {
    if (a.file_id != b.file_id) return a.file_id < b.file_id;
    if (a.name != b.name) return a.name < b.name;
    return a.start_block < b.start_block;
}

// ---------------------------------------------------------------------------
// Volume reader
// ---------------------------------------------------------------------------

HFSPlusVolume::HFSPlusVolume(std::shared_ptr<VolumeByteSource> source)
    : source_(std::move(source)) {
    initialize();
}

HFSPlusVolume::HFSPlusVolume(VolumeByteSource& source)
    : source_(std::shared_ptr<VolumeByteSource>(&source, [](VolumeByteSource*) {})) {
    initialize();
}

HFSPlusVolume::HFSPlusVolume(const std::filesystem::path& path)
    : source_(std::make_shared<FileVolumeSource>(path)) {
    initialize();
}

void HFSPlusVolume::initialize() {
    if (!source_) throw HFSPlusError::corrupt("no volume byte source");
    header_ = HFSPlusVolumeHeader(
        source_->readBytes(HFSPlusVolumeHeader::byte_count, HFSPlusVolumeHeader::offset));
    const uint16_t signature = header_.signature();
    if (signature != HFSPlusVolumeHeader::signature_hfs_plus &&
        signature != HFSPlusVolumeHeader::signature_hfsx) {
        throw HFSPlusError::not_hfs_plus();
    }
    const uint32_t block_size = header_.block_size();
    if (block_size < 512 || (block_size & (block_size - 1)) != 0) {
        throw HFSPlusError::corrupt("bad block size " + std::to_string(block_size));
    }
    block_size_ = static_cast<int>(block_size);

    // The extents overflow file records extents beyond the first eight.
    for (const BTreeRecord& record : leaf_records_of_special_fork(header_.extents_file(), 3)) {
        if (record.key.size() < 8 || record.data.size() < 64) {
            throw HFSPlusError::corrupt("short extents overflow record");
        }
        const uint64_t fork_type = record.key.at(2);
        const uint64_t file_id = be32(record.key, 4);
        std::vector<HFSPlusExtent> extents;
        for (size_t i = 0; i < 8; ++i) {
            HFSPlusExtent extent{be32(record.data, i * 8), be32(record.data, i * 8 + 4)};
            if (extent.block_count > 0) extents.push_back(extent);
        }
        auto& list = overflow_extents_[(file_id << 8) | fork_type];
        list.insert(list.end(), extents.begin(), extents.end());
    }
}

std::vector<HFSPlusExtent> HFSPlusVolume::extents_of(const HFSPlusForkData& fork,
                                                     uint32_t file_id, uint8_t fork_type) const {
    std::vector<HFSPlusExtent> all;
    uint64_t inline_blocks = 0;
    for (const HFSPlusExtent& extent : fork.extents) {
        if (extent.block_count > 0) {
            all.push_back(extent);
            inline_blocks += extent.block_count;
        }
    }
    if (inline_blocks < fork.total_blocks) {
        const auto it = overflow_extents_.find((static_cast<uint64_t>(file_id) << 8) | fork_type);
        if (it != overflow_extents_.end()) {
            all.insert(all.end(), it->second.begin(), it->second.end());
        }
    }
    return all;
}

void HFSPlusVolume::read_fork(const HFSPlusForkData& fork, uint32_t file_id, uint8_t fork_type,
                              const std::function<void(const std::vector<uint8_t>&)>& body,
                              size_t chunk_blocks) const {
    if (chunk_blocks == 0) throw HFSPlusError::corrupt("zero chunk size");
    uint64_t remaining = fork.logical_size;
    for (const HFSPlusExtent& extent : extents_of(fork, file_id, fork_type)) {
        uint64_t block = extent.start_block;
        uint64_t left = extent.block_count;
        while (left > 0 && remaining > 0) {
            const uint64_t blocks = std::min(left, static_cast<uint64_t>(chunk_blocks));
            const uint64_t bytes = std::min(blocks * static_cast<uint64_t>(block_size_), remaining);
            body(source_->readBytes(static_cast<size_t>(bytes),
                                    block * static_cast<uint64_t>(block_size_)));
            remaining -= bytes;
            block += blocks;
            left -= blocks;
        }
    }
    if (remaining != 0) {
        throw HFSPlusError::corrupt("fork of file " + std::to_string(file_id) +
                                    " is shorter than its logical size");
    }
}

std::vector<uint8_t> HFSPlusVolume::read_whole_fork(const HFSPlusForkData& fork,
                                                     uint32_t file_id, uint8_t fork_type) const {
    std::vector<uint8_t> out;
    if (fork.logical_size <= std::numeric_limits<size_t>::max()) {
        out.reserve(static_cast<size_t>(fork.logical_size));
    }
    read_fork(fork, file_id, fork_type, [&out](const std::vector<uint8_t>& chunk) {
        out.insert(out.end(), chunk.begin(), chunk.end());
    });
    return out;
}

std::optional<BTreeHeader> HFSPlusVolume::btree_header_of(const HFSPlusForkData& fork,
                                                          uint32_t file_id) const {
    if (fork.logical_size == 0) return std::nullopt;
    if (fork.logical_size < 512) throw HFSPlusError::corrupt("B-tree has no header node");
    const std::vector<uint8_t> first = read_fork_range(fork, file_id, 0, 512);
    const size_t node_size = be16(first, 14 + 18);
    if (node_size < 512 || node_size > 65536 || (node_size & (node_size - 1)) != 0) {
        throw HFSPlusError::corrupt("bad B-tree node size " + std::to_string(node_size));
    }
    if (fork.logical_size < node_size) throw HFSPlusError::corrupt("B-tree shorter than one node");
    return BTreeHeader(read_fork_range(fork, file_id, 0, node_size));
}

std::vector<uint8_t> HFSPlusVolume::read_fork_range(const HFSPlusForkData& fork,
                                                    uint32_t file_id, uint64_t offset,
                                                    size_t count) const {
    std::vector<uint8_t> out;
    out.reserve(count);
    uint64_t logical = 0;
    const uint64_t block_bytes = static_cast<uint64_t>(block_size_);
    for (const HFSPlusExtent& extent : extents_of(fork, file_id, 0)) {
        const uint64_t length = static_cast<uint64_t>(extent.block_count) * block_bytes;
        const uint64_t want_start = offset + out.size();
        if (want_start < logical + length && out.size() < count) {
            const uint64_t within = want_start - logical;
            const uint64_t take = std::min(static_cast<uint64_t>(count - out.size()), length - within);
            const std::vector<uint8_t> bytes = source_->readBytes(
                static_cast<size_t>(take),
                static_cast<uint64_t>(extent.start_block) * block_bytes + within);
            out.insert(out.end(), bytes.begin(), bytes.end());
        }
        logical += length;
        if (out.size() == count) break;
    }
    if (out.size() != count) {
        throw HFSPlusError::corrupt("read past the end of special file " + std::to_string(file_id));
    }
    return out;
}

std::vector<BTreeRecord> HFSPlusVolume::leaf_records_of_special_fork(const HFSPlusForkData& fork,
                                                                     uint32_t file_id) const {
    const std::optional<BTreeHeader> header = btree_header_of(fork, file_id);
    if (!header || header->first_leaf_node == 0) return {};
    const size_t node_size = header->node_size;
    std::vector<BTreeRecord> records;
    uint32_t node_number = header->first_leaf_node;
    uint32_t visited = 0;
    while (node_number != 0) {
        if (++visited > header->total_nodes) throw HFSPlusError::corrupt("leaf chain loops");
        const std::vector<uint8_t> node = read_fork_range(
            fork, file_id, static_cast<uint64_t>(node_number) * node_size, node_size);
        if (static_cast<int8_t>(node.at(8)) != -1) {
            throw HFSPlusError::corrupt("node " + std::to_string(node_number) +
                                        " in the leaf chain isn't a leaf");
        }
        const size_t record_count = be16(node, 10);
        if (2 * (record_count + 1) > node_size) {
            throw HFSPlusError::corrupt("too many records in node " + std::to_string(node_number));
        }
        const size_t free_space_start = node_size - 2 * (record_count + 1);
        for (size_t index = 0; index < record_count; ++index) {
            const size_t start = be16(node, node_size - 2 * (index + 1));
            const size_t end = be16(node, node_size - 2 * (index + 2));
            if (!(start < end) || end > free_space_start || start < 14) {
                throw HFSPlusError::corrupt("bad record offsets in node " + std::to_string(node_number));
            }
            const size_t key_length = static_cast<size_t>(be16(node, start)) + 2;
            const size_t key_end = start + key_length;
            if (key_end > end) {
                throw HFSPlusError::corrupt("key overruns its record in node " + std::to_string(node_number));
            }
            BTreeRecord record;
            record.key.assign(node.begin() + static_cast<std::ptrdiff_t>(start),
                              node.begin() + static_cast<std::ptrdiff_t>(key_end));
            record.data.assign(node.begin() + static_cast<std::ptrdiff_t>(key_end),
                               node.begin() + static_cast<std::ptrdiff_t>(end));
            records.push_back(std::move(record));
        }
        node_number = be32(node, 0);  // forward link
    }
    return records;
}

std::vector<HFSPlusCatalogRecord> HFSPlusVolume::catalog_records() const {
    std::vector<HFSPlusCatalogRecord> records;
    for (const BTreeRecord& record : leaf_records_of_special_fork(header_.catalog_file(), 4)) {
        if (record.key.size() < 8) throw HFSPlusError::corrupt("short catalog key");
        const size_t name_length = be16(record.key, 6);
        if (record.key.size() < 8 + 2 * name_length) {
            throw HFSPlusError::corrupt("catalog name overruns its key");
        }
        HFSPlusCatalogRecord decoded;
        decoded.parent_id = be32(record.key, 2);
        for (size_t i = 0; i < name_length; ++i) {
            decoded.name.push_back(be16(record.key, 8 + i * 2));
        }
        decoded.data = record.data;
        records.push_back(std::move(decoded));
    }
    return records;
}

std::vector<HFSPlusAttributeRecord> HFSPlusVolume::attribute_records() const {
    std::vector<HFSPlusAttributeRecord> records;
    for (const BTreeRecord& record : leaf_records_of_special_fork(header_.attributes_file(), 8)) {
        if (record.key.size() < 14) throw HFSPlusError::corrupt("short attribute key");
        const size_t name_length = be16(record.key, 12);
        if (record.key.size() < 14 + 2 * name_length) {
            throw HFSPlusError::corrupt("attribute name overruns its key");
        }
        HFSPlusAttributeRecord decoded;
        decoded.file_id = be32(record.key, 4);
        decoded.start_block = be32(record.key, 8);
        for (size_t i = 0; i < name_length; ++i) {
            decoded.name.push_back(be16(record.key, 14 + i * 2));
        }
        decoded.data = record.data;
        records.push_back(std::move(decoded));
    }
    return records;
}

std::optional<HFSPlusCatalogRecord> HFSPlusVolume::catalog_record_named(
    uint32_t parent_id, const std::vector<uint16_t>& name) const {
    for (const HFSPlusCatalogRecord& record : catalog_records()) {
        if (!record.is_thread() && record.parent_id == parent_id && record.name == name) {
            return record;
        }
    }
    return std::nullopt;
}

std::optional<HFSPlusCatalogRecord> HFSPlusVolume::catalog_record_at_path(
    const std::string& path) const {
    const std::vector<HFSPlusCatalogRecord> catalog = catalog_records();
    std::vector<std::vector<uint16_t>> components;
    size_t start = 0;
    while (start <= path.size()) {
        const size_t end = path.find('/', start);
        const std::string part = path.substr(
            start, end == std::string::npos ? std::string::npos : end - start);
        if (!part.empty() && part != ".") components.push_back(utf8_to_utf16(part));
        if (end == std::string::npos) break;
        start = end + 1;
    }

    if (components.empty()) {
        for (const HFSPlusCatalogRecord& record : catalog) {
            if (!record.is_thread() && record.catalog_node_id() == root_folder_id) {
                return record;
            }
        }
        throw HFSPlusError::missing_path(path);
    }

    uint32_t parent = root_folder_id;
    std::optional<HFSPlusCatalogRecord> found;
    for (const std::vector<uint16_t>& component : components) {
        found.reset();
        for (const HFSPlusCatalogRecord& record : catalog) {
            if (!record.is_thread() && record.parent_id == parent && record.name == component) {
                found = record;
                break;
            }
        }
        if (!found) throw HFSPlusError::missing_path(path);
        parent = found->catalog_node_id();
    }
    return found;
}

}  // namespace firmware
}  // namespace podium
