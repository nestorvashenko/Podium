#ifndef PODIUM_FIRMWARE_ROOTFS_ROOT_FILESYSTEM_BUILDER_H
#define PODIUM_FIRMWARE_ROOTFS_ROOT_FILESYSTEM_BUILDER_H

// was RootFilesystemBuilder.swift (including RootFilesystemRecipe)
//
// Edits an HFS+ volume's catalog in memory — removing items, replacing file
// contents, adding files — then writes the result as a new, packed volume.
// Records stay byte for byte (ownership, modes, dates, hard links, flags);
// only where each fork lives is new.

#include "hfsplus_volume.h"
#include "hfsplus_writer.h"
#include "plist.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace podium {
namespace firmware {

class RootFilesystemBuilder {
public:
    struct FileSource {
        std::filesystem::path path;
        uint64_t length = 0;
    };

    explicit RootFilesystemBuilder(const HFSPlusVolume& volume);

    size_t file_count() const;
    uint64_t volume_free_bytes() const { return uint64_t(volume_.header().free_blocks()) * uint64_t(volume_.block_size()); }

    static std::vector<std::vector<uint16_t>> components(const std::string& path);
    std::optional<size_t> index_of(const std::string& path) const;
    std::vector<std::pair<std::string, size_t>> children_of(const std::string& path) const;
    bool contains(const std::string& path) const { return index_of(path).has_value(); }
    bool is_folder(const std::string& path) const;
    bool is_symbolic_link(const std::string& path) const;
    /// Resolves symlinks in an absolute guest path without escaping the root.
    std::string resolved_path(const std::string& path, bool resolving_final_component = true) const;

    std::vector<uint8_t> contents_of(const std::string& path) const;

    // install* replace an existing item; add* refuse to replace one.
    void install_file(const std::string& path, const std::filesystem::path& source,
                      uint64_t length, uint32_t owner, uint32_t group, uint16_t mode);
    void install_file(const std::string& path, const std::vector<uint8_t>& contents,
                      uint32_t owner, uint32_t group, uint16_t mode);
    void install_symbolic_link(const std::string& path, const std::string& target,
                               uint32_t owner, uint32_t group);

    void add_file(const std::string& path, const std::filesystem::path& source, uint64_t length,
                  uint32_t owner, uint32_t group, uint16_t mode,
                  const std::string& templ = "/private/etc/fstab");
    void add_file(const std::string& path, const std::vector<uint8_t>& contents,
                  const std::string& templ, std::optional<uint16_t> mode = std::nullopt);
    void add_file(const std::string& path, const std::vector<uint8_t>& contents,
                  uint32_t owner, uint32_t group, uint16_t mode, const std::string& templ);
    void add_folder(const std::string& path, uint32_t owner, uint32_t group, uint16_t mode);
    void add_symbolic_link(const std::string& path, const std::string& target,
                           uint32_t owner, uint32_t group, const std::string& templ);

    /// Like `rm -rf`: missing paths are ignored.
    void remove(const std::string& path);
    /// Removes children whose names match a shell-style glob, except `keeping`.
    void remove_children(const std::string& path, const std::string& pattern = "*",
                         const std::set<std::string>& keeping = {});
    /// Stores a compressed file's contents uncompressed (drops decmpfs).
    void store_uncompressed(const std::string& path);
    void replace_contents(const std::string& path, const std::vector<uint8_t>& bytes);
    /// Rewrites a dictionary plist as binary, preserving its other entries.
    void edit_property_list(const std::string& path,
                            const std::function<void(platform::PlistValue&)>& edit);

    /// Adds `/.journal_info_block` and `/.journal` and writes a journaled volume.
    void journal(uint64_t size);

    void write(const std::filesystem::path& destination, uint64_t free_space,
               std::optional<uint64_t> maximum_volume_bytes = std::nullopt,
               const HFSPlusVolumeWriter::ProgressCallback& progress = {}) const;

private:
    void set_ownership(size_t index, uint32_t owner, uint32_t group, uint16_t mode);
    std::pair<size_t, std::vector<uint16_t>> parent_and_name(const std::string& path) const;
    size_t insert_file_record(const std::string& path, const std::string& templ,
                              std::optional<uint16_t> mode);
    void insert(const HFSPlusCatalogRecord& record, size_t parent);
    void remove_at(size_t index);
    void remove_subtree(size_t index);
    std::optional<std::vector<uint8_t>> decmpfs_attribute(uint32_t file_id) const;

    const HFSPlusVolume& volume_;
    std::vector<HFSPlusCatalogRecord> records_;
    std::vector<HFSPlusAttributeRecord> attributes_;
    std::unordered_set<size_t> removed_;
    std::unordered_map<uint32_t, size_t> index_by_id_;
    std::unordered_map<uint32_t, std::vector<size_t>> children_by_parent_;
    std::unordered_map<uint32_t, std::vector<uint8_t>> replaced_content_;
    std::unordered_map<uint32_t, FileSource> replaced_file_content_;
    std::unordered_set<uint32_t> decompressed_;
    uint32_t next_catalog_id_ = 0;
    std::optional<HFSPlusVolumeWriter::JournalFiles> journal_files_;
};

/// The changes Podium makes to iOS 6.1.6's root filesystem so it can boot
/// from a RAM disk in the emulator — the same set prepare_rootfs.sh applies.
struct RootFilesystemRecipe {
    /// Bumped whenever the edits change, so prepared images are rebuilt.
    static constexpr int version = 13;
    /// Room left for the guest to write into (logs, caches, preferences).
    static constexpr uint64_t free_space = 64ull << 20;

    struct Options {
        std::vector<uint8_t> keybag_bootstrap;
        std::optional<std::vector<uint8_t>> sync_daemon;
        std::optional<std::vector<uint8_t>> first_boot_state;
        std::vector<std::string> boot_read_files;
    };

    static void apply(RootFilesystemBuilder& builder, const Options& options);
    static void apply_first_boot_state(const std::vector<uint8_t>& plist,
                                       RootFilesystemBuilder& builder);
    static void apply_hactivation(RootFilesystemBuilder& builder);

    /// One path per line; `#` starts a comment.
    static std::vector<std::string> file_list(const std::string& text);

    static constexpr uint32_t hactivation_offset = 0x1BD40;
    static const uint8_t hactivation_original[8];
    static const uint8_t hactivation_patched[8];
};

}  // namespace firmware
}  // namespace podium

#endif  // PODIUM_FIRMWARE_ROOTFS_ROOT_FILESYSTEM_BUILDER_H
