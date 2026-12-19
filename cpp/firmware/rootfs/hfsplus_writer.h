#ifndef PODIUM_FIRMWARE_ROOTFS_HFSPLUS_WRITER_H
#define PODIUM_FIRMWARE_ROOTFS_HFSPLUS_WRITER_H

// was HFSPlusVolumeWriter.swift
//
// Builds HFS+ B-trees bottom-up and writes a new volume with contiguous
// forks, a fresh allocation bitmap and room for the guest to grow files.

#include "hfsplus_volume.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <unordered_map>
#include <vector>

namespace podium {
namespace firmware {

/// Builds a B-tree file bottom-up from records already in key order.
class BTreeBuilder {
public:
    static constexpr uint32_t variable_index_keys_attribute = 1u << 2;

    /// Nodes the records need (header node included).
    static size_t nodes_needed(const std::vector<BTreeRecord>& records, size_t node_size);
    /// The largest node count a header node's map record can describe.
    static size_t map_capacity(size_t node_size);
    /// The tree's bytes, `total_nodes * node_size` long.
    static std::vector<uint8_t> build(const std::vector<BTreeRecord>& records,
                                      const BTreeHeader& header_template, size_t total_nodes);

    /// Packing helpers, exposed for tests and for callers that plan layouts.
    static std::vector<size_t> packed_sizes(const std::vector<size_t>& record_sizes,
                                            size_t node_size);
    static std::vector<std::vector<uint8_t>> pack_first_keys(
        const std::vector<std::vector<uint8_t>>& keys, const std::vector<size_t>& sizes);

private:
    static constexpr size_t descriptor_size = 14;
};

/// Where a fork's new contents come from (was `enum HFSPlusForkContent`).
struct HFSPlusForkContent {
    enum class Kind { SourceFork, Bytes, File };

    Kind kind = Kind::Bytes;
    HFSPlusForkData fork;
    uint32_t file_id = 0;
    uint8_t fork_type = 0;
    std::vector<uint8_t> bytes;
    std::filesystem::path path;
    uint64_t declared_length = 0;

    static HFSPlusForkContent source_fork(const HFSPlusForkData& fork_, uint32_t file_id_,
                                          uint8_t fork_type_);
    static HFSPlusForkContent from_bytes(std::vector<uint8_t> bytes_);
    static HFSPlusForkContent from_file(std::filesystem::path path_, uint64_t length);

    uint64_t length() const { return declared_length; }
};

/// Writes a new HFSX volume.  Catalog and attributes are rebuilt from the
/// given records, every fork packed contiguously, with `free_space` bytes
/// left free for the guest.  The volume header is written at byte 1024 and
/// in the last block.
class HFSPlusVolumeWriter {
public:
    struct Progress {
        uint64_t bytes_written = 0;
        uint64_t total_bytes = 0;
    };
    using ProgressCallback = std::function<void(const Progress&)>;

    struct JournalFiles {
        uint32_t info_block = 0;
        uint32_t journal = 0;
    };

    /// Each file's forks by CNID; files missing here get empty forks.
    struct ForkPair {
        std::optional<HFSPlusForkContent> data;
        std::optional<HFSPlusForkContent> resource;
    };
    using ContentMap = std::unordered_map<uint32_t, ForkPair>;

    explicit HFSPlusVolumeWriter(const HFSPlusVolume& source_volume);

    /// - `catalog`: every catalog record (threads included), in key order.
    ///   File records' fork data is replaced with the new layout.
    void write(const std::vector<HFSPlusCatalogRecord>& catalog,
               const std::vector<HFSPlusAttributeRecord>& attributes,
               const ContentMap& content,
               uint32_t next_catalog_id,
               uint64_t free_space,
               const std::filesystem::path& destination,
               std::optional<uint64_t> maximum_volume_bytes = std::nullopt,
               std::optional<JournalFiles> journal_files = std::nullopt,
               const ProgressCallback& progress = {}) const;

private:
    const HFSPlusVolume& source_volume_;
    int block_size_;
};

}  // namespace firmware
}  // namespace podium

#endif  // PODIUM_FIRMWARE_ROOTFS_HFSPLUS_WRITER_H
