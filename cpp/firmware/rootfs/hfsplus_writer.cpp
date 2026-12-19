// was HFSPlusVolumeWriter.swift
#include "hfsplus_writer.h"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <limits>
#include <utility>

namespace podium {
namespace firmware {

namespace {

constexpr uint32_t journal_in_file_system = 1u << 0;
constexpr uint32_t journal_needs_initializing = 1u << 2;
constexpr uint64_t progress_interval = 8ull << 20;
constexpr uint64_t stream_chunk = 1ull << 20;

/// Set bits among the first `bits` bits (MSB first).
size_t bitmap_pop_count(const std::vector<uint8_t>& bitmap, uint64_t bits) {
    size_t count = 0;
    const uint64_t whole = bits / 8;
    for (uint64_t i = 0; i < whole; ++i) {
        const uint8_t byte = bitmap[static_cast<size_t>(i)];
        for (int bit = 0; bit < 8; ++bit) {
            if (byte & (0x80u >> bit)) ++count;
        }
    }
    for (uint64_t bit = 0; bit < bits % 8; ++bit) {
        if (bitmap[static_cast<size_t>(whole)] & (0x80u >> bit)) ++count;
    }
    return count;
}

}  // namespace

// ---------------------------------------------------------------------------
// BTreeBuilder
// ---------------------------------------------------------------------------

std::vector<size_t> BTreeBuilder::packed_sizes(const std::vector<size_t>& record_sizes,
                                              size_t node_size) {
    std::vector<size_t> groups;
    size_t used = descriptor_size + 2;
    size_t count = 0;
    for (size_t size : record_sizes) {
        if (count > 0 && used + size + 2 > node_size) {
            groups.push_back(count);
            used = descriptor_size + 2;
            count = 0;
        }
        used += size + 2;
        ++count;
    }
    if (count > 0) groups.push_back(count);
    return groups;
}

std::vector<std::vector<uint8_t>> BTreeBuilder::pack_first_keys(
    const std::vector<std::vector<uint8_t>>& keys, const std::vector<size_t>& sizes) {
    std::vector<std::vector<uint8_t>> result;
    size_t index = 0;
    for (size_t size : sizes) {
        if (index < keys.size()) result.push_back(keys[index]);
        index += size;
    }
    return result;
}

size_t BTreeBuilder::map_capacity(size_t node_size) {
    return node_size > 256 ? (node_size - 256) * 8 : 0;
}

size_t BTreeBuilder::nodes_needed(const std::vector<BTreeRecord>& records, size_t node_size) {
    std::vector<size_t> record_sizes;
    std::vector<std::vector<uint8_t>> keys;
    record_sizes.reserve(records.size());
    keys.reserve(records.size());
    for (const BTreeRecord& record : records) {
        record_sizes.push_back(record.key.size() + record.data.size());
        keys.push_back(record.key);
    }
    std::vector<size_t> level_sizes = packed_sizes(record_sizes, node_size);
    size_t total = 1 + level_sizes.size();  // header node
    std::vector<std::vector<uint8_t>> first_keys = pack_first_keys(keys, level_sizes);
    while (level_sizes.size() > 1) {
        std::vector<size_t> key_sizes;
        key_sizes.reserve(first_keys.size());
        for (const std::vector<uint8_t>& key : first_keys) key_sizes.push_back(key.size() + 4);
        level_sizes = packed_sizes(key_sizes, node_size);
        first_keys = pack_first_keys(first_keys, level_sizes);
        total += level_sizes.size();
    }
    return total;
}

namespace {

struct TreeEntry {
    std::vector<uint8_t> key;
    std::vector<uint8_t> record;
};

std::vector<std::vector<TreeEntry>> group_entries(const std::vector<TreeEntry>& entries,
                                                  size_t node_size) {
    std::vector<size_t> sizes;
    sizes.reserve(entries.size());
    for (const TreeEntry& entry : entries) sizes.push_back(entry.record.size());
    const std::vector<size_t> groups = BTreeBuilder::packed_sizes(sizes, node_size);
    std::vector<std::vector<TreeEntry>> result;
    result.reserve(groups.size());
    size_t index = 0;
    for (size_t size : groups) {
        result.emplace_back(entries.begin() + static_cast<std::ptrdiff_t>(index),
                            entries.begin() + static_cast<std::ptrdiff_t>(index + size));
        index += size;
    }
    return result;
}

std::vector<uint8_t> make_node(int8_t kind, uint8_t height,
                               const std::vector<std::vector<uint8_t>>& records,
                               size_t node_size, size_t previous, size_t next) {
    std::vector<uint8_t> node(node_size, 0);
    put_be32(node, static_cast<uint32_t>(next), 0);
    put_be32(node, static_cast<uint32_t>(previous), 4);
    node[8] = static_cast<uint8_t>(kind);
    node[9] = height;
    put_be16(node, static_cast<uint16_t>(records.size()), 10);
    size_t offset = 14;  // B-tree node descriptor size
    for (size_t i = 0; i < records.size(); ++i) {
        const std::vector<uint8_t>& record = records[i];
        if (offset + record.size() > node_size - 2 * (records.size() + 1)) {
            throw HFSPlusError::corrupt("B-tree record overruns its node");
        }
        std::copy(record.begin(), record.end(), node.begin() + static_cast<std::ptrdiff_t>(offset));
        put_be16(node, static_cast<uint16_t>(offset), node_size - 2 * (i + 1));
        offset += record.size();
    }
    put_be16(node, static_cast<uint16_t>(offset), node_size - 2 * (records.size() + 1));
    return node;
}

std::vector<uint8_t> make_header_node(const BTreeHeader& header, size_t used_nodes,
                                      size_t node_size) {
    std::vector<uint8_t> node(node_size, 0);
    node[8] = 1;  // kBTHeaderNode
    put_be16(node, 3, 10);
    put_be16(node, header.tree_depth, 14);
    put_be32(node, header.root_node, 16);
    put_be32(node, header.leaf_records, 20);
    put_be32(node, header.first_leaf_node, 24);
    put_be32(node, header.last_leaf_node, 28);
    put_be16(node, header.node_size, 32);
    put_be16(node, header.max_key_length, 34);
    put_be32(node, header.total_nodes, 36);
    put_be32(node, header.free_nodes, 40);
    put_be32(node, header.clump_size, 46);
    node[50] = header.btree_type;
    node[51] = header.key_compare_type;
    put_be32(node, header.attributes, 52);
    for (size_t used = 0; used < used_nodes; ++used) {
        node[248 + used / 8] = static_cast<uint8_t>(node[248 + used / 8] | (0x80u >> (used % 8)));
    }
    put_be16(node, 14, node_size - 2);
    put_be16(node, 120, node_size - 4);
    put_be16(node, 248, node_size - 6);
    put_be16(node, static_cast<uint16_t>(node_size - 8), node_size - 8);
    return node;
}

}  // namespace

std::vector<uint8_t> BTreeBuilder::build(const std::vector<BTreeRecord>& records,
                                         const BTreeHeader& header_template, size_t total_nodes) {
    const size_t node_size = header_template.node_size;
    if (node_size < 256) throw HFSPlusError::corrupt("B-tree node size too small");
    if (total_nodes > map_capacity(node_size)) {
        throw HFSPlusError::unsupported("B-tree of " + std::to_string(total_nodes) +
                                        " nodes needs map nodes");
    }

    std::vector<std::vector<uint8_t>> nodes(1);  // node 0 filled last
    BTreeHeader header = header_template;
    std::vector<std::vector<uint8_t>> level_keys;
    std::vector<size_t> level_nodes;

    // Leaves.
    std::vector<TreeEntry> leaves;
    leaves.reserve(records.size());
    for (const BTreeRecord& record : records) {
        TreeEntry entry;
        entry.key = record.key;
        entry.record = record.key;
        entry.record.insert(entry.record.end(), record.data.begin(), record.data.end());
        leaves.push_back(std::move(entry));
    }
    const std::vector<std::vector<TreeEntry>> leaf_groups = group_entries(leaves, node_size);
    for (size_t index = 0; index < leaf_groups.size(); ++index) {
        std::vector<std::vector<uint8_t>> group_records;
        group_records.reserve(leaf_groups[index].size());
        for (const TreeEntry& entry : leaf_groups[index]) group_records.push_back(entry.record);
        const size_t number = nodes.size();
        nodes.push_back(make_node(-1, 1, group_records, node_size,
                                  index > 0 ? number - 1 : 0,
                                  index + 1 < leaf_groups.size() ? number + 1 : 0));
        level_keys.push_back(leaf_groups[index].front().key);
        level_nodes.push_back(number);
    }
    header.leaf_records = static_cast<uint32_t>(records.size());
    header.first_leaf_node = static_cast<uint32_t>(level_nodes.empty() ? 0 : level_nodes.front());
    header.last_leaf_node = static_cast<uint32_t>(level_nodes.empty() ? 0 : level_nodes.back());
    uint8_t height = 1;

    // Index levels.
    if (level_nodes.size() > 1 &&
        (header_template.attributes & variable_index_keys_attribute) == 0) {
        throw HFSPlusError::unsupported("index nodes with fixed-size keys");
    }
    while (level_nodes.size() > 1) {
        ++height;
        std::vector<TreeEntry> entries;
        entries.reserve(level_keys.size());
        for (size_t i = 0; i < level_keys.size(); ++i) {
            TreeEntry entry;
            entry.key = level_keys[i];
            entry.record = level_keys[i];
            append_be32(entry.record, static_cast<uint32_t>(level_nodes[i]));
            entries.push_back(std::move(entry));
        }
        const std::vector<std::vector<TreeEntry>> groups = group_entries(entries, node_size);
        level_keys.clear();
        level_nodes.clear();
        for (size_t index = 0; index < groups.size(); ++index) {
            std::vector<std::vector<uint8_t>> group_records;
            group_records.reserve(groups[index].size());
            for (const TreeEntry& entry : groups[index]) group_records.push_back(entry.record);
            const size_t number = nodes.size();
            nodes.push_back(make_node(0, height, group_records, node_size,
                                      index > 0 ? number - 1 : 0,
                                      index + 1 < groups.size() ? number + 1 : 0));
            level_keys.push_back(groups[index].front().key);
            level_nodes.push_back(number);
        }
    }
    header.tree_depth = records.empty() ? 0 : height;
    header.root_node = static_cast<uint32_t>(level_nodes.empty() ? 0 : level_nodes.front());
    if (nodes.size() > total_nodes) {
        throw HFSPlusError::corrupt("B-tree needs " + std::to_string(nodes.size()) +
                                    " nodes, given " + std::to_string(total_nodes));
    }
    header.total_nodes = static_cast<uint32_t>(total_nodes);
    header.free_nodes = static_cast<uint32_t>(total_nodes - nodes.size());
    nodes[0] = make_header_node(header, nodes.size(), node_size);

    std::vector<uint8_t> bytes(total_nodes * node_size, 0);
    for (size_t number = 0; number < nodes.size(); ++number) {
        std::copy(nodes[number].begin(), nodes[number].end(),
                  bytes.begin() + static_cast<std::ptrdiff_t>(number * node_size));
    }
    return bytes;
}

// ---------------------------------------------------------------------------
// Fork content
// ---------------------------------------------------------------------------

HFSPlusForkContent HFSPlusForkContent::source_fork(const HFSPlusForkData& fork_,
                                                   uint32_t file_id_, uint8_t fork_type_) {
    HFSPlusForkContent content;
    content.kind = Kind::SourceFork;
    content.fork = fork_;
    content.file_id = file_id_;
    content.fork_type = fork_type_;
    content.declared_length = fork_.logical_size;
    return content;
}

HFSPlusForkContent HFSPlusForkContent::from_bytes(std::vector<uint8_t> bytes_) {
    HFSPlusForkContent content;
    content.kind = Kind::Bytes;
    content.declared_length = bytes_.size();
    content.bytes = std::move(bytes_);
    return content;
}

HFSPlusForkContent HFSPlusForkContent::from_file(std::filesystem::path path_, uint64_t length) {
    HFSPlusForkContent content;
    content.kind = Kind::File;
    content.path = std::move(path_);
    content.declared_length = length;
    return content;
}

// ---------------------------------------------------------------------------
// HFSPlusVolumeWriter
// ---------------------------------------------------------------------------

HFSPlusVolumeWriter::HFSPlusVolumeWriter(const HFSPlusVolume& source_volume)
    : source_volume_(source_volume), block_size_(source_volume.block_size()) {}

void HFSPlusVolumeWriter::write(
    const std::vector<HFSPlusCatalogRecord>& input_catalog,
    const std::vector<HFSPlusAttributeRecord>& attributes,
    const ContentMap& content,
    uint32_t next_catalog_id,
    uint64_t free_space,
    const std::filesystem::path& destination,
    std::optional<uint64_t> maximum_volume_bytes,
    std::optional<JournalFiles> journal_files,
    const ProgressCallback& progress) const {

    const HFSPlusVolumeHeader& source = source_volume_.header();
    const std::optional<BTreeHeader> catalog_template =
        source_volume_.btree_header_of(source.catalog_file(), 4);
    const std::optional<BTreeHeader> extents_template =
        source_volume_.btree_header_of(source.extents_file(), 3);
    if (!catalog_template || !extents_template) {
        throw HFSPlusError::corrupt("missing catalog or extents B-tree");
    }
    const std::optional<BTreeHeader> attributes_header =
        source_volume_.btree_header_of(source.attributes_file(), 8);
    const BTreeHeader attributes_template = attributes_header.value_or(
        BTreeHeader(8192, 266, static_cast<uint32_t>(block_size_) * 256, 0, 0, 0x6));

    std::vector<HFSPlusCatalogRecord> catalog = input_catalog;
    const uint64_t bs = static_cast<uint64_t>(block_size_);
    auto blocks_for = [bs](uint64_t bytes) { return (bytes + bs - 1) / bs; };

    // B-tree sizes: what the records need, plus room for the guest to grow.
    const size_t catalog_node_size = catalog_template->node_size;
    std::vector<BTreeRecord> catalog_tree_records;
    catalog_tree_records.reserve(catalog.size());
    for (const HFSPlusCatalogRecord& record : catalog) {
        catalog_tree_records.push_back(BTreeRecord{record.key(), record.data});
    }
    const size_t catalog_used = BTreeBuilder::nodes_needed(catalog_tree_records, catalog_node_size);
    const size_t catalog_nodes = std::min(
        catalog_used + std::max(catalog_used / 4, static_cast<size_t>(1024)),
        BTreeBuilder::map_capacity(catalog_node_size));

    std::vector<BTreeRecord> attribute_tree_records;
    attribute_tree_records.reserve(attributes.size());
    for (const HFSPlusAttributeRecord& record : attributes) {
        attribute_tree_records.push_back(BTreeRecord{record.key(), record.data});
    }
    const size_t attributes_node_size = attributes_template.node_size;
    const size_t attributes_used =
        BTreeBuilder::nodes_needed(attribute_tree_records, attributes_node_size);
    const size_t attributes_nodes = std::min(
        attributes_used + std::max(attributes_used / 4, static_cast<size_t>(256)),
        BTreeBuilder::map_capacity(attributes_node_size));
    const size_t extents_node_size = extents_template->node_size;
    const size_t extents_nodes = 128;

    const uint64_t extents_blocks = blocks_for(static_cast<uint64_t>(extents_nodes * extents_node_size));
    const uint64_t catalog_blocks = blocks_for(static_cast<uint64_t>(catalog_nodes * catalog_node_size));
    const uint64_t attributes_blocks =
        blocks_for(static_cast<uint64_t>(attributes_nodes * attributes_node_size));
    uint64_t fork_blocks = 0;
    for (const HFSPlusCatalogRecord& record : catalog) {
        if (!record.is_file()) continue;
        const auto it = content.find(record.catalog_node_id());
        if (it != content.end()) {
            if (it->second.data) fork_blocks += blocks_for(it->second.data->length());
            if (it->second.resource) fork_blocks += blocks_for(it->second.resource->length());
        }
    }

    // The primary volume header starts at byte 1024: reserve every block
    // containing it before placing the bitmap or any fork.
    const uint64_t primary_header_blocks =
        blocks_for(HFSPlusVolumeHeader::offset + HFSPlusVolumeHeader::byte_count);
    const uint64_t alternate_header_blocks = blocks_for(1024);
    const uint64_t occupied_blocks = primary_header_blocks + extents_blocks + catalog_blocks +
                                     attributes_blocks + fork_blocks + alternate_header_blocks;
    const uint64_t minimum_fixed_blocks = occupied_blocks + blocks_for(free_space);
    uint64_t minimum_allocation_blocks = 1;
    while (blocks_for((minimum_fixed_blocks + minimum_allocation_blocks + 7) / 8) >
           minimum_allocation_blocks) {
        ++minimum_allocation_blocks;
    }
    const uint64_t minimum_total_blocks = minimum_fixed_blocks + minimum_allocation_blocks;

    uint64_t total_blocks = 0;
    uint64_t allocation_blocks = 0;
    if (maximum_volume_bytes) {
        const uint64_t capacity_blocks = *maximum_volume_bytes / bs;
        if (capacity_blocks < minimum_total_blocks) {
            throw HFSPlusError::unsupported("the rebuilt volume exceeds its maximum capacity");
        }
        total_blocks = capacity_blocks;
        const uint64_t bitmap_bytes = (capacity_blocks + 7) / 8;
        allocation_blocks = blocks_for(bitmap_bytes);
        if (capacity_blocks < occupied_blocks ||
            capacity_blocks - occupied_blocks < allocation_blocks) {
            throw HFSPlusError::unsupported("the rebuilt volume exceeds its maximum capacity");
        }
        const uint64_t actual_free_blocks =
            capacity_blocks - occupied_blocks - allocation_blocks;
        if (actual_free_blocks < blocks_for(free_space)) {
            throw HFSPlusError::unsupported("the rebuilt volume cannot retain the requested free space");
        }
    } else {
        total_blocks = minimum_total_blocks;
        allocation_blocks = minimum_allocation_blocks;
    }
    if (total_blocks > std::numeric_limits<uint32_t>::max() ||
        allocation_blocks > std::numeric_limits<uint32_t>::max()) {
        throw HFSPlusError::unsupported("volume too large");
    }

    // Assign blocks.
    std::vector<uint8_t> bitmap(static_cast<size_t>(allocation_blocks * bs), 0);
    auto mark_used = [&bitmap](uint64_t start, uint64_t count) {
        for (uint64_t block = start; block < start + count; ++block) {
            const size_t index = static_cast<size_t>(block / 8);
            if (index < bitmap.size()) {
                bitmap[index] = static_cast<uint8_t>(bitmap[index] | (0x80u >> (block % 8)));
            }
        }
    };
    for (uint64_t block = 0; block < primary_header_blocks; ++block) mark_used(block, 1);
    uint64_t next = primary_header_blocks;
    auto allocate = [&mark_used, &next](uint64_t count) {
        const uint64_t start = next;
        mark_used(start, count);
        next += count;
        return start;
    };
    const uint64_t allocation_start = allocate(allocation_blocks);
    const uint64_t extents_start = allocate(extents_blocks);
    const uint64_t catalog_start = allocate(catalog_blocks);
    const uint64_t attributes_start = allocate(attributes_blocks);

    struct Placement {
        uint64_t start;
        HFSPlusForkContent content;
    };
    std::vector<Placement> placements;
    std::unordered_map<uint32_t, std::pair<uint64_t, uint64_t>> data_starts;
    uint32_t file_count = 0;
    uint32_t folder_count = 0;
    for (size_t index = 0; index < catalog.size(); ++index) {
        if (catalog[index].is_folder() &&
            catalog[index].catalog_node_id() != HFSPlusVolume::root_folder_id) {
            ++folder_count;
        }
        if (!catalog[index].is_file()) continue;
        ++file_count;
        const uint32_t node_id = catalog[index].catalog_node_id();
        const auto it = content.find(node_id);
        for (uint8_t fork_type : {uint8_t(0), uint8_t(0xFF)}) {
            const HFSPlusForkContent* fork_content = nullptr;
            if (it != content.end()) {
                fork_content = fork_type == 0 ? it->second.data.has_value() ? &*it->second.data : nullptr
                                              : it->second.resource.has_value() ? &*it->second.resource : nullptr;
            }
            const uint64_t length = fork_content ? fork_content->length() : 0;
            const uint64_t count = blocks_for(length);
            const uint64_t start = count > 0 ? allocate(count) : 0;
            const HFSPlusForkData fork = HFSPlusForkData::contiguous(
                length, static_cast<uint32_t>(start), static_cast<uint32_t>(count));
            if (fork_type == 0) {
                catalog[index].set_data_fork(fork);
                data_starts[node_id] = {start, length};
            } else {
                catalog[index].set_resource_fork(fork);
            }
            if (fork_content && count > 0) {
                placements.push_back(Placement{start, *fork_content});
            }
        }
    }
    const uint64_t next_allocation = next;
    for (uint64_t block = total_blocks - alternate_header_blocks; block < total_blocks; ++block) {
        mark_used(block, 1);
    }

    // Rebuild metadata.
    catalog_tree_records.clear();
    catalog_tree_records.reserve(catalog.size());
    for (const HFSPlusCatalogRecord& record : catalog) {
        catalog_tree_records.push_back(BTreeRecord{record.key(), record.data});
    }
    const std::vector<uint8_t> catalog_bytes = BTreeBuilder::build(
        catalog_tree_records, *catalog_template, catalog_nodes);
    const std::vector<uint8_t> attributes_bytes = BTreeBuilder::build(
        attribute_tree_records, attributes_template, attributes_nodes);
    const std::vector<uint8_t> extents_bytes =
        BTreeBuilder::build({}, *extents_template, extents_nodes);

    // Volume header.
    std::vector<uint8_t> header = source.bytes;
    const uint32_t new_attributes =
        (source.attributes() &
         ~(HFSPlusVolumeHeader::journaled_attribute | HFSPlusVolumeHeader::inconsistent_attribute)) |
        HFSPlusVolumeHeader::unmounted_attribute;
    put_be32(header, new_attributes, 4);
    put_be32(header, 0x31302E30, 8);   // lastMountedVersion "10.0"
    put_be32(header, 0, 12);           // journalInfoBlock

    // The journal info block says where the journal is and that it still
    // needs initializing; the kernel creates it on first mount.
    if (journal_files) {
        const auto info = data_starts.find(journal_files->info_block);
        const auto journal = data_starts.find(journal_files->journal);
        if (info != data_starts.end() && journal != data_starts.end() &&
            info->second.second >= bs && journal->second.second > 0) {
            std::vector<uint8_t> info_block(static_cast<size_t>(info->second.second), 0);
            put_be32(info_block, journal_in_file_system | journal_needs_initializing, 0);
            put_be64(info_block, journal->second.first * bs, 36);
            put_be64(info_block, journal->second.second, 44);
            const auto placement = std::find_if(
                placements.begin(), placements.end(), [&info](const Placement& p) {
                    return p.start == info->second.first;
                });
            if (placement != placements.end()) {
                placement->content = HFSPlusForkContent::from_bytes(std::move(info_block));
            }
            put_be32(header, be32(header, 4) | HFSPlusVolumeHeader::journaled_attribute, 4);
            put_be32(header, 0x4846534A, 8);  // "HFSJ"
            put_be32(header, static_cast<uint32_t>(info->second.first), 12);
        }
    }

    put_be32(header, file_count, 32);
    put_be32(header, folder_count, 36);
    put_be32(header, static_cast<uint32_t>(total_blocks), 44);
    put_be32(header,
             static_cast<uint32_t>(total_blocks - bitmap_pop_count(bitmap, total_blocks)), 48);
    put_be32(header, static_cast<uint32_t>(next_allocation), 52);
    put_be32(header, next_catalog_id, 64);
    put_be32(header, be32(source.bytes, 68) + 1u, 68);  // writeCount (wraps)

    const uint32_t clump = static_cast<uint32_t>(block_size_);
    HFSPlusForkData::contiguous(allocation_blocks * bs, static_cast<uint32_t>(allocation_start),
                                static_cast<uint32_t>(allocation_blocks), clump)
        .write_into(header, 112);
    HFSPlusForkData::contiguous(extents_bytes.size(), static_cast<uint32_t>(extents_start),
                                static_cast<uint32_t>(extents_blocks), extents_template->clump_size)
        .write_into(header, 192);
    HFSPlusForkData::contiguous(catalog_bytes.size(), static_cast<uint32_t>(catalog_start),
                                static_cast<uint32_t>(catalog_blocks), catalog_template->clump_size)
        .write_into(header, 272);
    HFSPlusForkData::contiguous(attributes_bytes.size(), static_cast<uint32_t>(attributes_start),
                                static_cast<uint32_t>(attributes_blocks), attributes_template.clump_size)
        .write_into(header, 352);
    HFSPlusForkData().write_into(header, 432);  // no startup file

    // Write it all out.
    const uint64_t volume_size = total_blocks * bs;
    std::ofstream out(destination, std::ios::binary | std::ios::trunc);
    if (!out) throw HFSPlusError::corrupt("cannot create volume image: " + destination.string());
    out.seekp(static_cast<std::streamoff>(volume_size - 1));
    out.put('\0');  // truncate to the exact volume size (sparse where possible)
    if (!out) throw HFSPlusError::corrupt("cannot size volume image: " + destination.string());
    auto put = [&out](const std::vector<uint8_t>& bytes, uint64_t offset) {
        out.seekp(static_cast<std::streamoff>(offset));
        if (!bytes.empty()) {
            out.write(reinterpret_cast<const char*>(bytes.data()),
                      static_cast<std::streamsize>(bytes.size()));
        }
        if (!out) throw HFSPlusError::corrupt("failed writing volume image");
    };
    put(header, HFSPlusVolumeHeader::offset);
    put(header, volume_size - 1024);
    put(bitmap, allocation_start * bs);
    put(extents_bytes, extents_start * bs);
    put(catalog_bytes, catalog_start * bs);
    put(attributes_bytes, attributes_start * bs);

    uint64_t total_fork_bytes = 0;
    for (const Placement& placement : placements) total_fork_bytes += placement.content.length();
    uint64_t written = 0;
    uint64_t last_reported = 0;
    for (const Placement& placement : placements) {
        out.seekp(static_cast<std::streamoff>(placement.start * bs));
        switch (placement.content.kind) {
            case HFSPlusForkContent::Kind::Bytes: {
                const std::vector<uint8_t>& bytes = placement.content.bytes;
                out.write(reinterpret_cast<const char*>(bytes.data()),
                          static_cast<std::streamsize>(bytes.size()));
                written += bytes.size();
                break;
            }
            case HFSPlusForkContent::Kind::SourceFork: {
                const HFSPlusForkContent& content = placement.content;
                source_volume_.read_fork(
                    content.fork, content.file_id, content.fork_type,
                    [&out, &written](const std::vector<uint8_t>& chunk) {
                        out.write(reinterpret_cast<const char*>(chunk.data()),
                                  static_cast<std::streamsize>(chunk.size()));
                        written += chunk.size();
                    });
                break;
            }
            case HFSPlusForkContent::Kind::File: {
                std::ifstream source(placement.content.path, std::ios::binary | std::ios::in);
                if (!source) {
                    throw HFSPlusError::corrupt("cannot read source file: " +
                                                placement.content.path.string());
                }
                uint64_t remaining = placement.content.length();
                while (remaining > 0) {
                    const size_t requested = static_cast<size_t>(std::min(remaining, stream_chunk));
                    std::vector<uint8_t> chunk(requested);
                    source.read(reinterpret_cast<char*>(chunk.data()),
                                static_cast<std::streamsize>(requested));
                    const size_t got = static_cast<size_t>(source.gcount());
                    if (got == 0) {
                        throw HFSPlusError::corrupt("short source file: " +
                                                    placement.content.path.string());
                    }
                    chunk.resize(got);
                    out.write(reinterpret_cast<const char*>(chunk.data()),
                              static_cast<std::streamsize>(chunk.size()));
                    remaining -= got;
                    written += got;
                    if (written - last_reported >= progress_interval) {
                        last_reported = written;
                        if (progress) progress(Progress{written, total_fork_bytes});
                    }
                }
                break;
            }
        }
        if (!out) throw HFSPlusError::corrupt("failed writing volume image");
        if (written - last_reported >= progress_interval) {
            last_reported = written;
            if (progress) progress(Progress{written, total_fork_bytes});
        }
    }
    if (progress) progress(Progress{written, total_fork_bytes});
    out.flush();
    if (!out) throw HFSPlusError::corrupt("failed flushing volume image");
}

}  // namespace firmware
}  // namespace podium
