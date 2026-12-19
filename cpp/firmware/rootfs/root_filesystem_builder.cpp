// was RootFilesystemBuilder.swift (including RootFilesystemRecipe)
#include "root_filesystem_builder.h"

#include "binary_plist.h"
#include "code_directory.h"
#include "decmpfs.h"
#include "uikit_artwork.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <sstream>

namespace podium {
namespace firmware {

namespace {

using platform::PlistValue;

std::string utf16_to_utf8(const std::vector<uint16_t>& units) {
    std::string out;
    for (size_t i = 0; i < units.size(); ++i) {
        uint32_t code = units[i];
        if (code >= 0xD800 && code <= 0xDBFF && i + 1 < units.size() &&
            units[i + 1] >= 0xDC00 && units[i + 1] <= 0xDFFF) {
            code = 0x10000 + ((code - 0xD800) << 10) + (units[++i] - 0xDC00);
        }
        if (code < 0x80) {
            out.push_back(static_cast<char>(code));
        } else if (code < 0x800) {
            out.push_back(static_cast<char>(0xC0 | (code >> 6)));
            out.push_back(static_cast<char>(0x80 | (code & 0x3F)));
        } else if (code < 0x10000) {
            out.push_back(static_cast<char>(0xE0 | (code >> 12)));
            out.push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (code & 0x3F)));
        } else {
            out.push_back(static_cast<char>(0xF0 | (code >> 18)));
            out.push_back(static_cast<char>(0x80 | ((code >> 12) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (code & 0x3F)));
        }
    }
    return out;
}

std::string path_of(const std::vector<std::vector<uint16_t>>& parts) {
    std::string out = "/";
    for (size_t i = 0; i < parts.size(); ++i) {
        if (i) out += "/";
        out += utf16_to_utf8(parts[i]);
    }
    return out;
}

/// The patterns the recipe uses are simple fnmatch globs (* and ?).
bool glob_match(const std::string& pattern, const std::string& text) {
    size_t p = 0, t = 0, star = std::string::npos, mark = 0;
    while (t < text.size()) {
        if (p < pattern.size() && (pattern[p] == '?' || pattern[p] == text[t])) {
            ++p;
            ++t;
        } else if (p < pattern.size() && pattern[p] == '*') {
            star = p++;
            mark = t;
        } else if (star != std::string::npos) {
            p = star + 1;
            t = ++mark;
        } else {
            return false;
        }
    }
    while (p < pattern.size() && pattern[p] == '*') ++p;
    return p == pattern.size();
}

std::vector<std::string> split_preserving_empty(const std::string& text) {
    std::vector<std::string> out;
    std::string component;
    for (char c : text) {
        if (c == '/') {
            out.push_back(component);
            component.clear();
        } else {
            component.push_back(c);
        }
    }
    out.push_back(component);
    return out;
}

PlistValue binary_plist(const PlistValue::Dict& dict) {
    return PlistValue(dict);
}

}  // namespace

// ---------------------------------------------------------------------------
// Builder
// ---------------------------------------------------------------------------

RootFilesystemBuilder::RootFilesystemBuilder(const HFSPlusVolume& volume)
    : volume_(volume),
      records_(volume.catalog_records()),
      attributes_(volume.attribute_records()),
      next_catalog_id_(volume.header().next_catalog_id()) {
    for (size_t i = 0; i < records_.size(); ++i) {
        if (!records_[i].is_folder() && !records_[i].is_file()) continue;
        index_by_id_[records_[i].catalog_node_id()] = i;
        children_by_parent_[records_[i].parent_id].push_back(i);
    }
    if (!index_by_id_.count(HFSPlusVolume::root_folder_id))
        throw HFSPlusError::corrupt("no root folder");
}

size_t RootFilesystemBuilder::file_count() const {
    size_t count = 0;
    for (size_t i = 0; i < records_.size(); ++i)
        if (!removed_.count(i) && records_[i].is_file()) ++count;
    return count;
}

std::vector<std::vector<uint16_t>> RootFilesystemBuilder::components(const std::string& path) {
    std::vector<std::vector<uint16_t>> result;
    std::string part;
    std::istringstream stream(path);
    while (std::getline(stream, part, '/')) {
        if (!part.empty()) result.push_back(utf8_to_utf16(part));
    }
    return result;
}

std::optional<size_t> RootFilesystemBuilder::index_of(const std::string& path) const {
    uint32_t current = HFSPlusVolume::root_folder_id;
    auto root = index_by_id_.find(current);
    if (root == index_by_id_.end()) return std::nullopt;
    size_t found = root->second;
    for (const auto& component : components(path)) {
        auto children = children_by_parent_.find(current);
        if (children == children_by_parent_.end()) return std::nullopt;
        bool matched = false;
        for (size_t index : children->second) {
            if (removed_.count(index) || records_[index].name != component) continue;
            found = index;
            current = records_[index].catalog_node_id();
            matched = true;
            break;
        }
        if (!matched) return std::nullopt;
    }
    return found;
}

std::vector<std::pair<std::string, size_t>> RootFilesystemBuilder::children_of(
    const std::string& path) const {
    auto folder = index_of(path);
    if (!folder || !records_[*folder].is_folder()) throw HFSPlusError::missing_path(path);
    std::vector<std::pair<std::string, size_t>> result;
    auto children = children_by_parent_.find(records_[*folder].catalog_node_id());
    if (children == children_by_parent_.end()) return result;
    for (size_t index : children->second) {
        if (!removed_.count(index)) result.emplace_back(utf16_to_utf8(records_[index].name), index);
    }
    return result;
}

bool RootFilesystemBuilder::is_folder(const std::string& path) const {
    auto index = index_of(path);
    return index && records_[*index].is_folder();
}

bool RootFilesystemBuilder::is_symbolic_link(const std::string& path) const {
    auto index = index_of(path);
    return index && records_[*index].is_symbolic_link();
}

std::string RootFilesystemBuilder::resolved_path(const std::string& path,
                                                 bool resolving_final_component) const {
    if (path.empty() || path.front() != '/' ||
        path.find('\0') != std::string::npos)
        throw HFSPlusError::unsupported("guest path must be absolute and contain no NUL");

    std::vector<std::string> pending = split_preserving_empty(path);
    std::vector<std::string> resolved;
    int hops = 0;
    while (!pending.empty()) {
        std::string component = pending.front();
        pending.erase(pending.begin());
        if (component.empty() || component == ".") continue;
        if (component == "..") {
            if (resolved.empty())
                throw HFSPlusError::unsupported("guest path escapes the root: " + path);
            resolved.pop_back();
            continue;
        }
        std::string candidate = "/" + [&] {
            std::string joined;
            for (const auto& part : resolved) {
                if (!joined.empty()) joined += "/";
                joined += part;
            }
            if (!joined.empty()) joined += "/";
            return joined + component;
        }();
        auto item = index_of(candidate);
        if (item && records_[*item].is_symbolic_link() &&
            (resolving_final_component || !pending.empty())) {
            if (++hops > 40)
                throw HFSPlusError::unsupported("symbolic-link loop at " + candidate);
            const std::vector<uint8_t> bytes = contents_of(candidate);
            std::string target(bytes.begin(), bytes.end());
            if (target.empty() || target.find('\0') != std::string::npos)
                throw HFSPlusError::unsupported("invalid symbolic link at " + candidate);
            if (target.front() == '/') resolved.clear();
            std::vector<std::string> target_parts = split_preserving_empty(target);
            target_parts.insert(target_parts.end(), pending.begin(), pending.end());
            pending = std::move(target_parts);
        } else {
            resolved.push_back(component);
        }
    }
    std::string result;
    for (const auto& part : resolved) {
        result += "/";
        result += part;
    }
    return result.empty() ? "/" : result;
}

std::optional<std::vector<uint8_t>> RootFilesystemBuilder::decmpfs_attribute(
    uint32_t file_id) const {
    const std::vector<uint16_t> name = utf8_to_utf16(decmpfs::attribute_name);
    for (const auto& attribute : attributes_) {
        if (attribute.file_id == file_id && attribute.name == name)
            return attribute.inline_data();
    }
    return std::nullopt;
}

std::vector<uint8_t> RootFilesystemBuilder::contents_of(const std::string& path) const {
    auto index = index_of(path);
    if (!index || !records_[*index].is_file()) throw HFSPlusError::missing_path(path);
    const HFSPlusCatalogRecord& record = records_[*index];
    const uint32_t id = record.catalog_node_id();
    auto replaced = replaced_content_.find(id);
    if (replaced != replaced_content_.end()) return replaced->second;
    if (record.is_compressed()) {
        auto attribute = decmpfs_attribute(id);
        if (attribute) {
            return decmpfs::decompress(*attribute, [&] {
                return volume_.read_whole_fork(record.resource_fork(), id, 0xFF);
            });
        }
    }
    return volume_.read_whole_fork(record.data_fork(), id, 0);
}

void RootFilesystemBuilder::set_ownership(size_t index, uint32_t owner, uint32_t group,
                                          uint16_t mode) {
    HFSPlusCatalogRecord& record = records_[index];
    put_be32(record.data, owner, 32);
    put_be32(record.data, group, 36);
    const uint16_t type = record.is_folder()
        ? 040000
        : static_cast<uint16_t>((mode & 0170000) != 0 ? (mode & 0170000) : 0100000);
    put_be16(record.data, static_cast<uint16_t>(type | (mode & 07777)), 42);
}

std::pair<size_t, std::vector<uint16_t>> RootFilesystemBuilder::parent_and_name(
    const std::string& path) const {
    auto parts = components(path);
    if (parts.empty()) throw HFSPlusError::missing_path(path);
    std::vector<uint16_t> name = parts.back();
    parts.pop_back();
    const std::string parent_path = path_of(parts);
    auto parent = index_of(parent_path);
    if (!parent || !records_[*parent].is_folder()) throw HFSPlusError::missing_path(parent_path);
    return {*parent, std::move(name)};
}

void RootFilesystemBuilder::insert(const HFSPlusCatalogRecord& record, size_t parent) {
    records_.push_back(record);
    const size_t index = records_.size() - 1;
    index_by_id_[record.catalog_node_id()] = index;
    children_by_parent_[record.parent_id].push_back(index);
    records_[parent].set_valence(records_[parent].valence() + 1);
    if (record.is_folder() &&
        (records_[parent].flags() & HFSPlusCatalogRecord::has_folder_count_flag))
        records_[parent].set_folder_count(records_[parent].folder_count() + 1);
}

size_t RootFilesystemBuilder::insert_file_record(const std::string& path,
                                                  const std::string& templ,
                                                  std::optional<uint16_t> mode) {
    if (index_of(path)) throw HFSPlusError::unsupported("file already exists: " + path);
    auto parts = components(path);
    if (parts.empty()) throw HFSPlusError::missing_path(path);
    std::vector<uint16_t> name = parts.back();
    parts.pop_back();
    const std::string parent_path = path_of(parts);
    auto parent = index_of(parent_path);
    if (!parent || !records_[*parent].is_folder()) throw HFSPlusError::missing_path(parent_path);
    auto templ_index = index_of(templ);
    if (!templ_index || !records_[*templ_index].is_file() ||
        records_[*templ_index].is_hard_link())
        throw HFSPlusError::missing_path(templ);

    const uint32_t id = next_catalog_id_++;
    std::vector<uint8_t> data = records_[*templ_index].data;
    put_be16(data, HFSPlusCatalogRecord::file_type, 0);   // recordType = file
    put_be16(data, 0x0002, 2);                            // thread exists, no attrs/links
    put_be32(data, id, 8);
    data[40] = 0;                                         // adminFlags
    data[41] = 0;                                         // ownerFlags: not compressed
    if (mode) put_be16(data, static_cast<uint16_t>((be16(data, 42) & 0xF000) | (*mode & 0x0FFF)), 42);
    put_be32(data, 0, 44);                                // bsdInfo.special
    for (size_t i = 48; i < 80; ++i) data[i] = 0;         // Finder info

    HFSPlusCatalogRecord record;
    record.parent_id = records_[*parent].catalog_node_id();
    record.name = std::move(name);
    record.data = std::move(data);
    insert(record, *parent);
    return records_.size() - 1;
}

void RootFilesystemBuilder::add_file(const std::string& path,
                                     const std::filesystem::path& source, uint64_t length,
                                     uint32_t owner, uint32_t group, uint16_t mode,
                                     const std::string& templ) {
    const size_t index = insert_file_record(path, templ, mode);
    set_ownership(index, owner, group, mode);
    replaced_file_content_[records_[index].catalog_node_id()] = FileSource{source, length};
}

void RootFilesystemBuilder::add_file(const std::string& path,
                                     const std::vector<uint8_t>& contents,
                                     const std::string& templ, std::optional<uint16_t> mode) {
    if (index_of(path)) {
        replace_contents(path, contents);
    } else {
        const size_t index = insert_file_record(path, templ, mode);
        replaced_content_[records_[index].catalog_node_id()] = contents;
    }
}

void RootFilesystemBuilder::add_file(const std::string& path,
                                     const std::vector<uint8_t>& contents,
                                     uint32_t owner, uint32_t group, uint16_t mode,
                                     const std::string& templ) {
    add_file(path, contents, templ, std::nullopt);
    auto index = index_of(path);
    if (!index) throw HFSPlusError::missing_path(path);
    set_ownership(*index, owner, group, mode);
}

void RootFilesystemBuilder::add_folder(const std::string& path, uint32_t owner,
                                       uint32_t group, uint16_t mode) {
    auto existing = index_of(path);
    if (existing) {
        if (!records_[*existing].is_folder())
            throw HFSPlusError::unsupported(path + " exists and isn't a folder");
        set_ownership(*existing, owner, group, mode);
        return;
    }
    auto parent_and_name_ = parent_and_name(path);
    const size_t parent = parent_and_name_.first;
    const uint32_t id = next_catalog_id_++;
    std::vector<uint8_t> data = records_[parent].data;
    put_be32(data, 0, 4);                                 // valence
    put_be32(data, id, 8);
    put_be32(data, 0, 84);                                // folderCount
    put_be16(data, static_cast<uint16_t>(be16(data, 2) & HFSPlusCatalogRecord::has_folder_count_flag), 2);
    for (size_t i = 48; i < 80; ++i) data[i] = 0;
    HFSPlusCatalogRecord record;
    record.parent_id = records_[parent].catalog_node_id();
    record.name = std::move(parent_and_name_.second);
    record.data = std::move(data);
    insert(record, parent);
    set_ownership(records_.size() - 1, owner, group, mode);
}

void RootFilesystemBuilder::add_symbolic_link(const std::string& path,
                                              const std::string& target,
                                              uint32_t owner, uint32_t group,
                                              const std::string& templ) {
    add_file(path, std::vector<uint8_t>(target.begin(), target.end()), templ, std::nullopt);
    auto index = index_of(path);
    if (!index) throw HFSPlusError::missing_path(path);
    put_be32(records_[*index].data, 0x736C6E6B, 48);  // 'slnk'
    put_be32(records_[*index].data, 0x72686170, 52);  // 'rhap'
    set_ownership(*index, owner, group, 0120755);
}

void RootFilesystemBuilder::install_file(const std::string& path,
                                         const std::filesystem::path& source,
                                         uint64_t length, uint32_t owner, uint32_t group,
                                         uint16_t mode) {
    if (auto existing = index_of(path)) {
        if (records_[*existing].is_folder())
            throw HFSPlusError::unsupported("package file conflicts with directory " + path);
        remove_at(*existing);
    }
    add_file(path, source, length, owner, group, mode);
}

void RootFilesystemBuilder::install_file(const std::string& path,
                                         const std::vector<uint8_t>& contents,
                                         uint32_t owner, uint32_t group, uint16_t mode) {
    if (auto existing = index_of(path)) {
        if (records_[*existing].is_folder())
            throw HFSPlusError::unsupported("package file conflicts with directory " + path);
        remove_at(*existing);
    }
    add_file(path, contents, owner, group, mode, "/private/etc/fstab");
}

void RootFilesystemBuilder::install_symbolic_link(const std::string& path,
                                                  const std::string& target,
                                                  uint32_t owner, uint32_t group) {
    if (auto existing = index_of(path)) {
        if (records_[*existing].is_folder())
            throw HFSPlusError::unsupported("package symlink conflicts with directory " + path);
        remove_at(*existing);
    }
    add_symbolic_link(path, target, owner, group, "/private/etc/fstab");
}

void RootFilesystemBuilder::remove(const std::string& path) {
    auto index = index_of(path);
    if (index) remove_at(*index);
}

void RootFilesystemBuilder::remove_at(size_t index) {
    const HFSPlusCatalogRecord record = records_[index];
    if (record.catalog_node_id() == HFSPlusVolume::root_folder_id)
        throw HFSPlusError::unsupported("removing the root folder");
    if (record.is_hard_link())
        throw HFSPlusError::unsupported("removing hard link " + utf16_to_utf8(record.name));
    remove_subtree(index);
    auto parent = index_by_id_.find(record.parent_id);
    if (parent != index_by_id_.end()) {
        records_[parent->second].set_valence(records_[parent->second].valence() - 1);
        if (record.is_folder() &&
            (records_[parent->second].flags() & HFSPlusCatalogRecord::has_folder_count_flag))
            records_[parent->second].set_folder_count(records_[parent->second].folder_count() - 1);
    }
}

void RootFilesystemBuilder::remove_subtree(size_t index) {
    removed_.insert(index);
    const uint32_t id = records_[index].catalog_node_id();
    if (!records_[index].is_folder()) return;
    auto children = children_by_parent_.find(id);
    if (children == children_by_parent_.end()) return;
    for (size_t child : children->second) {
        if (!removed_.count(child)) remove_subtree(child);
    }
}

void RootFilesystemBuilder::remove_children(const std::string& path,
                                            const std::string& pattern,
                                            const std::set<std::string>& keeping) {
    for (const auto& child : children_of(path)) {
        if (keeping.count(child.first) || !glob_match(pattern, child.first)) continue;
        remove_at(child.second);
    }
}

void RootFilesystemBuilder::replace_contents(const std::string& path,
                                             const std::vector<uint8_t>& bytes) {
    auto index = index_of(path);
    if (!index || !records_[*index].is_file() || records_[*index].is_hard_link())
        throw HFSPlusError::missing_path(path);
    HFSPlusCatalogRecord& record = records_[*index];
    const uint32_t id = record.catalog_node_id();
    if (record.is_compressed()) {
        record.set_compressed(false);
        decompressed_.insert(id);
        const std::vector<uint16_t> decmpfs_name = utf8_to_utf16(decmpfs::attribute_name);
        bool has_other_attributes = false;
        for (const auto& attribute : attributes_) {
            if (attribute.file_id == id && attribute.name != decmpfs_name) {
                has_other_attributes = true;
                break;
            }
        }
        if (!has_other_attributes)
            record.set_flags(record.flags() & ~HFSPlusCatalogRecord::has_attributes_flag);
    }
    replaced_content_[id] = bytes;
}

void RootFilesystemBuilder::store_uncompressed(const std::string& path) {
    auto index = index_of(path);
    if (!index || !records_[*index].is_file() || !records_[*index].is_compressed() ||
        records_[*index].is_hard_link())
        return;
    replace_contents(path, contents_of(path));
}

void RootFilesystemBuilder::edit_property_list(
    const std::string& path, const std::function<void(PlistValue&)>& edit) {
    const PlistValue original = platform::parse_plist(contents_of(path));
    if (original.type() != PlistValue::Type::Dict)
        throw HFSPlusError::corrupt(path + " isn't a dictionary property list");
    PlistValue plist = original;
    edit(plist);
    const std::vector<uint8_t> bytes = write_binary_plist(plist);
    replace_contents(path, bytes);
}

void RootFilesystemBuilder::journal(uint64_t size) {
    const std::vector<std::pair<std::string, uint64_t>> files = {
        {"/.journal_info_block", static_cast<uint64_t>(volume_.block_size())},
        {"/.journal", size},
    };
    std::vector<uint32_t> ids;
    for (const auto& item : files) {
        const std::vector<uint8_t> zeros(static_cast<size_t>(item.second), 0);
        if (contains(item.first)) {
            replace_contents(item.first, zeros);
        } else {
            add_file(item.first, zeros, uint32_t(0), 0, uint16_t(0400), "/private/etc/fstab");
        }
        auto index = index_of(item.first);
        if (!index) throw HFSPlusError::missing_path(item.first);
        ids.push_back(records_[*index].catalog_node_id());
    }
    journal_files_ = HFSPlusVolumeWriter::JournalFiles{ids[0], ids[1]};
}

void RootFilesystemBuilder::write(const std::filesystem::path& destination,
                                  uint64_t free_space,
                                  std::optional<uint64_t> maximum_volume_bytes,
                                  const HFSPlusVolumeWriter::ProgressCallback& progress) const {
    std::unordered_set<uint32_t> removed_ids;
    std::vector<HFSPlusCatalogRecord> catalog;
    HFSPlusVolumeWriter::ContentMap content;
    for (size_t i = 0; i < records_.size(); ++i) {
        if (records_[i].is_thread()) continue;
        if (removed_.count(i)) {
            removed_ids.insert(records_[i].catalog_node_id());
            continue;
        }
        const HFSPlusCatalogRecord& record = records_[i];
        catalog.push_back(record);
        catalog.push_back(HFSPlusCatalogRecord::thread_for(record));
        if (!record.is_file()) continue;
        const uint32_t id = record.catalog_node_id();
        HFSPlusVolumeWriter::ForkPair forks;
        auto from_file = replaced_file_content_.find(id);
        auto from_bytes = replaced_content_.find(id);
        if (from_file != replaced_file_content_.end()) {
            forks.data = HFSPlusForkContent::from_file(from_file->second.path,
                                                       from_file->second.length);
        } else if (from_bytes != replaced_content_.end()) {
            forks.data = HFSPlusForkContent::from_bytes(from_bytes->second);
        } else if (record.data_fork().logical_size > 0) {
            forks.data = HFSPlusForkContent::source_fork(record.data_fork(), id, 0);
        }
        if (record.resource_fork().logical_size > 0 && !decompressed_.count(id))
            forks.resource = HFSPlusForkContent::source_fork(record.resource_fork(), id, 0xFF);
        content[id] = std::move(forks);
    }
    std::sort(catalog.begin(), catalog.end(), HFSPlusCatalogRecord::in_key_order);

    const std::vector<uint16_t> decmpfs_name = utf8_to_utf16(decmpfs::attribute_name);
    std::vector<HFSPlusAttributeRecord> kept_attributes;
    for (const auto& attribute : attributes_) {
        if (removed_ids.count(attribute.file_id)) continue;
        if (decompressed_.count(attribute.file_id) && attribute.name == decmpfs_name) continue;
        kept_attributes.push_back(attribute);
    }
    for (const auto& attribute : kept_attributes) {
        if (attribute.record_type() != HFSPlusAttributeRecord::inline_data_type) {
            throw HFSPlusError::unsupported("extended attribute stored out of line (type 0x" +
                                            std::to_string(attribute.record_type()) + ") on file " +
                                            std::to_string(attribute.file_id));
        }
    }
    std::sort(kept_attributes.begin(), kept_attributes.end(),
              HFSPlusAttributeRecord::in_key_order);

    HFSPlusVolumeWriter(volume_).write(catalog, kept_attributes, content, next_catalog_id_,
                                       free_space, destination, maximum_volume_bytes,
                                       journal_files_, progress);
}

// ---------------------------------------------------------------------------
// RootFilesystemRecipe
// ---------------------------------------------------------------------------

const uint8_t RootFilesystemRecipe::hactivation_original[8] = {
    0x00, 0xF0, 0xE8, 0xF8, 0x02, 0x46, 0x49, 0xF6,
};
const uint8_t RootFilesystemRecipe::hactivation_patched[8] = {
    0x00, 0xF0, 0xE8, 0xF8, 0x01, 0x22, 0x49, 0xF6,
};

std::vector<std::string> RootFilesystemRecipe::file_list(const std::string& text) {
    std::vector<std::string> result;
    std::istringstream stream(text);
    std::string line;
    while (std::getline(stream, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (!line.empty() && line.front() != '#') result.push_back(line);
    }
    return result;
}

void RootFilesystemRecipe::apply_hactivation(RootFilesystemBuilder& builder) {
    const std::string path = "/usr/libexec/lockdownd";
    std::vector<uint8_t> lockdownd = builder.contents_of(path);
    if (lockdownd.size() < hactivation_offset + 8 ||
        !std::equal(hactivation_original, hactivation_original + 8,
                    lockdownd.begin() + hactivation_offset))
        throw HFSPlusError::corrupt("lockdownd isn't the 10B500 build this expects");
    std::copy(hactivation_patched, hactivation_patched + 8,
              lockdownd.begin() + hactivation_offset);
    CodeDirectory::update_page_hashes(lockdownd);
    builder.replace_contents(path, lockdownd);
}

void RootFilesystemRecipe::apply_first_boot_state(const std::vector<uint8_t>& bytes,
                                                  RootFilesystemBuilder& builder) {
    const PlistValue root = platform::parse_plist(bytes);
    if (root.type() != PlistValue::Type::Array)
        throw HFSPlusError::corrupt("first-boot state isn't an array of entries");
    const std::string templ = "/private/var/mobile/Library/Preferences/.GlobalPreferences.plist";
    for (const auto& entry : root.as_array()) {
        if (entry["path"].type() != PlistValue::Type::String ||
            entry["kind"].type() != PlistValue::Type::String ||
            entry["mode"].type() != PlistValue::Type::Integer ||
            entry["uid"].type() != PlistValue::Type::Integer ||
            entry["gid"].type() != PlistValue::Type::Integer)
            continue;
        const std::string path = entry["path"].as_string();
        const std::string kind = entry["kind"].as_string();
        const auto mode = static_cast<uint16_t>(entry["mode"].as_int());
        const auto uid = static_cast<uint32_t>(entry["uid"].as_int());
        const auto gid = static_cast<uint32_t>(entry["gid"].as_int());
        if (kind == "folder") {
            builder.add_folder(path, uid, gid, mode);
        } else if (kind == "file") {
            const std::vector<uint8_t> data = entry["data"].type() == PlistValue::Type::Data
                ? entry["data"].as_data() : std::vector<uint8_t>{};
            builder.add_file(path, data, uid, gid, mode, templ);
        } else if (kind == "symlink") {
            builder.add_symbolic_link(path, entry["target"].as_string(), uid, gid, templ);
        }
    }
}

void RootFilesystemRecipe::apply(RootFilesystemBuilder& builder, const Options& options) {
    // A fresh 8 MB journal: a power-off costs a journal replay, not a full fsck.
    builder.journal(8ull << 20);

    // Trim assets the lock screen never touches, leaving room in guest RAM.
    builder.remove_children("/private/var/mobile/Library/PreinstalledAssets");
    builder.remove_children("/System/Library/PrivateFrameworks/VoiceServices.framework/TTSResources");
    builder.remove_children("/System/Library/PrivateFrameworks/VoiceServices.framework/RecognitionResources");
    builder.remove_children("/System/Library/PrivateFrameworks/SportsWorkout.framework/voices");
    builder.remove_children("/System/Library/PrivateFrameworks/CoreHandwriting.framework/CDModel-bin");
    builder.remove_children("/System/Library/PrivateFrameworks/FaceCoreLight.framework", "*.dat");
    builder.remove_children("/System/Library/PrivateFrameworks/GeoServices.framework", "*.shieldpack");
    builder.remove_children("/System/Library/PrivateFrameworks/GeoServices.framework", "*.shieldindex");
    for (const char* font : {"HiraginoKakuGothicProNW3.otf", "HiraginoKakuGothicProNW6.otf",
                             "HiraginoMinchoProNW3.otf", "HiraginoMinchoProNW6.otf",
                             "STHeiti-Light.ttc", "STHeiti-Medium.ttc",
                             "AppleSDGothicNeoBold.otf", "AppleSDGothicNeoMedium.otf",
                             "AppleGothic.otf"}) {
        builder.remove(std::string("/System/Library/Fonts/Cache/") + font);
    }
    builder.remove_children("/System/Library/TextInput",
                            "*", {"TextInput_en.bundle", "TextInput_emoji.bundle"});
    builder.remove_children("/System/Library/LinguisticData", "*", {"en", "Latn"});
    builder.remove("/usr/standalone/update/ramdisk/H3SURamDisk.dmg");
    for (const char* path : {"/usr/share/mecabra/zh", "/usr/share/mecabra/ja",
                             "/usr/share/tokenizer/ja", "/usr/share/tokenizer/zh"})
        builder.remove(path);
    builder.remove("/System/Library/Frameworks/GameKit.framework/GameKit@2x.artwork");
    builder.remove("/System/Library/Frameworks/GameKit.framework/GameKit@2x~iphone.artwork");
    builder.remove_children("/System/Library/PrivateFrameworks/DataDetectorsCore.framework",
                            "*asia*");

    // Root on the RAM disk, read-write.
    builder.replace_contents("/private/etc/fstab",
                             std::vector<uint8_t>{'/', 'd', 'e', 'v', '/', 'm', 'd', '0', ' ', '/',
                                                  ' ', 'h', 'f', 's', ' ', 'r', 'w', ' ', '0',
                                                  ' ', '1', '\n'});

    // No SGX GPU: keep CoreAnimation and CoreGraphics off the GL/IOSurface paths.
    builder.edit_property_list("/System/Library/LaunchDaemons/com.apple.backboardd.plist",
        [](PlistValue& plist) {
            PlistValue::Dict dict = plist.as_dict();
            PlistValue::Dict environment;
            if (dict.count("EnvironmentVariables") &&
                dict["EnvironmentVariables"].type() == PlistValue::Type::Dict)
                environment = dict["EnvironmentVariables"].as_dict();
            environment["CA_NO_ACCEL"] = PlistValue(std::string("1"));
            environment["CA_ENABLE_OGL"] = PlistValue(std::string("0"));
            dict["EnvironmentVariables"] = PlistValue(std::move(environment));
            plist = PlistValue(std::move(dict));
        });

    // keybagd reboots into recovery without a system keybag; the bootstrap
    // creates one the way a restore does, then execs keybagd.
    builder.add_file("/usr/libexec/keybag_bootstrap", options.keybag_bootstrap,
                     "/usr/libexec/keybagd", uint16_t(0755));
    builder.edit_property_list("/System/Library/LaunchDaemons/com.apple.mobile.keybagd.plist",
        [](PlistValue& plist) {
            PlistValue::Dict dict = plist.as_dict();
            PlistValue::Array arguments;
            for (const char* argument : {"/usr/libexec/keybag_bootstrap", "/usr/libexec/keybagd",
                                         "-t", "15"})
                arguments.push_back(PlistValue(std::string(argument)));
            dict["ProgramArguments"] = PlistValue(std::move(arguments));
            plist = PlistValue(std::move(dict));
        });

    if (options.sync_daemon) {
        builder.add_file("/usr/libexec/podium_syncd", *options.sync_daemon,
                         "/usr/libexec/keybagd", uint16_t(0755));
        const PlistValue::Dict daemon{
            {"Label", PlistValue(std::string("com.podium.syncd"))},
            {"ProgramArguments", PlistValue(PlistValue::Array{
                PlistValue(std::string("/usr/libexec/podium_syncd"))})},
            {"RunAtLoad", PlistValue(true)},
            {"KeepAlive", PlistValue(true)},
        };
        builder.add_file("/System/Library/LaunchDaemons/com.podium.syncd.plist",
                         write_binary_plist(binary_plist(daemon)),
                         "/System/Library/LaunchDaemons/com.apple.mobile.keybagd.plist");
    }

    // First-boot state a restored device already has.
    const std::string preferences = "/private/var/mobile/Library/Preferences/";
    const std::string template_path = preferences + ".GlobalPreferences.plist";
    builder.add_file(preferences + "com.apple.backboardd.plist",
        write_binary_plist(binary_plist({{"BKDataMigratorLastSystemVersion",
                                          PlistValue(std::string("10B500"))}})),
        template_path);
    const std::vector<uint8_t> setup_done = write_binary_plist(binary_plist({
        {"SetupDone", PlistValue(true)},
        {"SetupFinishedAllSteps", PlistValue(true)},
        {"SetupVersion", PlistValue(int64_t(3))},
    }));
    builder.add_file(preferences + "com.apple.purplebuddy.plist", setup_done, template_path);
    builder.add_folder(preferences + "ByHost", 501, 501, 0755);
    builder.add_file(preferences + "ByHost/com.apple.purplebuddy.plist", setup_done, template_path);
    builder.add_file(preferences + "com.apple.keyboard.plist",
        write_binary_plist(binary_plist({{"BuddySetupDone", PlistValue(true)}})), template_path);

    apply_hactivation(builder);
    if (options.first_boot_state) apply_first_boot_state(*options.first_boot_state, builder);

    // One screen-sized tile instead of ~17,000 tiny pattern quads.
    UIKitArtwork::tile("UITableViewTexture.png",
        "/System/Library/Frameworks/UIKit.framework/Shared@2x.artwork",
        640, 960, builder);

    // Keep the boot-time files uncompressed; the kernel otherwise inflates
    // them on every read.
    for (const auto& path : options.boot_read_files) builder.store_uncompressed(path);
}

}  // namespace firmware
}  // namespace podium
