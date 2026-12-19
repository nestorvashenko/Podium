#include "device_tree_patcher.h"

#include <algorithm>
#include <limits>

namespace podium { namespace firmware {
namespace {
const size_t kNodeHeaderSize = 8;
const size_t kNameSize = 32;
const size_t kPropertyHeaderSize = 36;
const uint64_t kTimebaseHz = 24000000;

bool has_bytes(const std::vector<uint8_t>& data, size_t offset, size_t count) {
    return offset <= data.size() && count <= data.size() - offset;
}
uint32_t read32(const std::vector<uint8_t>& data, size_t offset) {
    return static_cast<uint32_t>(data[offset]) | (static_cast<uint32_t>(data[offset + 1]) << 8) |
           (static_cast<uint32_t>(data[offset + 2]) << 16) | (static_cast<uint32_t>(data[offset + 3]) << 24);
}
void write32(std::vector<uint8_t>& data, size_t offset, uint32_t value) {
    for (int i = 0; i < 4; ++i) data[offset + i] = static_cast<uint8_t>(value >> (8 * i));
}
std::string field_string(const std::vector<uint8_t>& data, size_t offset) {
    size_t end = offset;
    while (end < offset + kNameSize && data[end] != 0) ++end;
    return std::string(data.begin() + offset, data.begin() + end);
}
size_t padded(size_t length) { return (length + 3) & ~static_cast<size_t>(3); }

bool skip_node(const std::vector<uint8_t>& data, size_t offset, size_t& end) {
    if (!has_bytes(data, offset, kNodeHeaderSize)) return false;
    const uint32_t properties = read32(data, offset);
    const uint32_t children = read32(data, offset + 4);
    size_t cursor = offset + kNodeHeaderSize;
    for (uint32_t i = 0; i < properties; ++i) {
        if (!has_bytes(data, cursor, kPropertyHeaderSize)) return false;
        const size_t length = read32(data, cursor + 32) & 0x7FFFFFFFu;
        const size_t value_offset = cursor + kPropertyHeaderSize;
        if (length > std::numeric_limits<size_t>::max() - 3 || !has_bytes(data, value_offset, padded(length))) return false;
        cursor = value_offset + padded(length);
    }
    for (uint32_t i = 0; i < children; ++i) {
        if (!skip_node(data, cursor, end)) return false;
        cursor = end;
    }
    end = cursor;
    return true;
}

bool peek_name(const std::vector<uint8_t>& data, size_t offset, std::string& name) {
    if (!has_bytes(data, offset, kNodeHeaderSize)) return false;
    const uint32_t properties = read32(data, offset);
    size_t cursor = offset + kNodeHeaderSize;
    for (uint32_t i = 0; i < properties; ++i) {
        if (!has_bytes(data, cursor, kPropertyHeaderSize)) return false;
        const std::string property_name = field_string(data, cursor);
        const size_t length = read32(data, cursor + 32) & 0x7FFFFFFFu;
        const size_t value = cursor + kPropertyHeaderSize;
        if (length > std::numeric_limits<size_t>::max() - 3 || !has_bytes(data, value, padded(length))) return false;
        if (property_name == "name") {
            size_t end = value;
            while (end < value + length && data[end] != 0) ++end;
            name.assign(data.begin() + value, data.begin() + end);
            return true;
        }
        cursor = value + padded(length);
    }
    return false;
}

bool node_offset(const std::vector<uint8_t>& data, const std::vector<std::string>& path, size_t& result) {
    size_t offset = 0;
    for (size_t segment = 0; segment < path.size(); ++segment) {
        if (!has_bytes(data, offset, kNodeHeaderSize)) return false;
        const uint32_t properties = read32(data, offset);
        const uint32_t children = read32(data, offset + 4);
        size_t cursor = offset + kNodeHeaderSize;
        for (uint32_t i = 0; i < properties; ++i) {
            if (!has_bytes(data, cursor, kPropertyHeaderSize)) return false;
            const size_t length = read32(data, cursor + 32) & 0x7FFFFFFFu;
            const size_t value = cursor + kPropertyHeaderSize;
            if (length > std::numeric_limits<size_t>::max() - 3 || !has_bytes(data, value, padded(length))) return false;
            cursor = value + padded(length);
        }
        bool found = false;
        for (uint32_t i = 0; i < children; ++i) {
            std::string child_name;
            if (!peek_name(data, cursor, child_name)) return false;
            if (child_name == path[segment]) { offset = cursor; found = true; break; }
            size_t end = 0;
            if (!skip_node(data, cursor, end)) return false;
            cursor = end;
        }
        if (!found) return false;
    }
    result = offset;
    return has_bytes(data, result, kNodeHeaderSize);
}

struct PropertyLocation { std::string name; size_t length_offset, value_offset, length; };
std::vector<PropertyLocation> properties_at(const std::vector<uint8_t>& data,
                                             const std::vector<std::string>& path,
                                             const std::vector<std::string>& wanted) {
    std::vector<PropertyLocation> result;
    size_t node = 0;
    if (!node_offset(data, path, node)) return result;
    size_t cursor = node + kNodeHeaderSize;
    const uint32_t count = read32(data, node);
    for (uint32_t i = 0; i < count; ++i) {
        if (!has_bytes(data, cursor, kPropertyHeaderSize)) return std::vector<PropertyLocation>();
        const std::string name = field_string(data, cursor);
        const size_t length = read32(data, cursor + 32) & 0x7FFFFFFFu;
        const size_t value = cursor + kPropertyHeaderSize;
        if (length > std::numeric_limits<size_t>::max() - 3 || !has_bytes(data, value, padded(length))) return std::vector<PropertyLocation>();
        if (std::find(wanted.begin(), wanted.end(), name) != wanted.end()) {
            PropertyLocation location = { name, cursor + 32, value, length };
            result.push_back(location);
        }
        cursor = value + padded(length);
    }
    return result;
}

bool first_property(const std::vector<uint8_t>& data, const std::vector<std::string>& path,
                    const std::string& name, PropertyLocation& result) {
    const std::vector<PropertyLocation> found = properties_at(data, path, std::vector<std::string>(1, name));
    if (found.empty()) return false;
    result = found[0]; return true;
}

void set_word_property(std::vector<uint8_t>& data, const std::vector<std::string>& path,
                       const std::string& name, uint32_t value) {
    PropertyLocation loc;
    if (first_property(data, path, name, loc) && loc.length == 4) write32(data, loc.value_offset, value);
}

void set_pair_property(std::vector<uint8_t>& data, const std::vector<std::string>& path,
                       const std::string& name, uint32_t first, uint32_t second) {
    PropertyLocation loc;
    if (first_property(data, path, name, loc) && loc.length == 8) {
        write32(data, loc.value_offset, first); write32(data, loc.value_offset + 4, second);
    }
}

void add_property(std::vector<uint8_t>& data, const std::vector<std::string>& path,
                  const std::string& name, const std::vector<uint8_t>& value) {
    size_t node = 0;
    if (!node_offset(data, path, node)) return;
    const uint32_t count = read32(data, node);
    size_t cursor = node + kNodeHeaderSize;
    for (uint32_t i = 0; i < count; ++i) {
        if (!has_bytes(data, cursor, kPropertyHeaderSize)) return;
        const size_t length = read32(data, cursor + 32) & 0x7FFFFFFFu;
        const size_t value_offset = cursor + kPropertyHeaderSize;
        if (length > std::numeric_limits<size_t>::max() - 3 || !has_bytes(data, value_offset, padded(length))) return;
        cursor = value_offset + padded(length);
    }
    std::vector<uint8_t> property(kPropertyHeaderSize + padded(value.size()), 0);
    const size_t name_length = std::min<size_t>(name.size(), 31);
    std::copy(name.begin(), name.begin() + name_length, property.begin());
    for (int b = 0; b < 4; ++b) property[32 + b] = static_cast<uint8_t>(static_cast<uint32_t>(value.size()) >> (8 * b));
    std::copy(value.begin(), value.end(), property.begin() + kPropertyHeaderSize);
    data.insert(data.begin() + cursor, property.begin(), property.end());
    for (int b = 0; b < 4; ++b) data[node + b] = static_cast<uint8_t>((count + 1) >> (8 * b));
}

void rename_property(std::vector<uint8_t>& data, const std::vector<std::string>& path,
                     const std::string& from, const std::string& to) {
    PropertyLocation loc;
    if (!first_property(data, path, from, loc)) return;
    const size_t name_offset = loc.length_offset - kNameSize;
    std::fill(data.begin() + name_offset, data.begin() + name_offset + kNameSize, 0);
    std::copy(to.begin(), to.begin() + std::min<size_t>(to.size(), 31), data.begin() + name_offset);
}
}

std::vector<DeviceTreePatcher::NVRAMVariable> DeviceTreePatcher::default_nvram_variables() {
    return std::vector<NVRAMVariable>(1, NVRAMVariable("auto-boot", "true"));
}

void DeviceTreePatcher::patch_clock_placeholders(std::vector<uint8_t>& tree) {
    const std::vector<std::pair<std::string, uint64_t> > values = {
        {"bus-frequency", 200000000}, {"peripheral-frequency", 100000000},
        {"memory-frequency", 200000000}, {"timebase-frequency", kTimebaseHz},
        {"clock-frequency", 800000000}, {"fixed-frequency", kTimebaseHz}
    };
    std::vector<PropertyLocation> locations = properties_at(tree, {"cpus", "cpu0"},
        {"bus-frequency", "peripheral-frequency", "memory-frequency", "timebase-frequency", "clock-frequency", "fixed-frequency"});
    std::sort(locations.begin(), locations.end(), [](const PropertyLocation& a, const PropertyLocation& b) { return a.value_offset > b.value_offset; });
    for (size_t i = 0; i < locations.size(); ++i) {
        if (locations[i].length != 4) continue;
        uint64_t value = 0;
        for (size_t j = 0; j < values.size(); ++j) if (values[j].first == locations[i].name) value = values[j].second;
        tree.insert(tree.begin() + locations[i].value_offset + 4, 4, 0);
        write32(tree, locations[i].value_offset, static_cast<uint32_t>(value));
        write32(tree, locations[i].value_offset + 4, static_cast<uint32_t>(value >> 32));
        write32(tree, locations[i].length_offset, 8);
    }
}

void DeviceTreePatcher::patch_pram_region(std::vector<uint8_t>& tree, uint32_t address, uint32_t size) {
    PropertyLocation loc; if (!first_property(tree, {"pram"}, "reg", loc) || loc.length != 8) return;
    write32(tree, loc.value_offset, address); write32(tree, loc.value_offset + 4, size);
}

std::vector<uint8_t> DeviceTreePatcher::nvram_image(size_t size, const std::vector<NVRAMVariable>& variables) {
    std::vector<uint8_t> image(size, 0);
    const size_t common_size = size / 2;
    const auto write_header = [&image](size_t offset, uint8_t signature, size_t length, const std::string& name) {
        if (offset > image.size() || image.size() - offset < 16) return;
        image[offset] = signature;
        image[offset + 2] = static_cast<uint8_t>(length / 16);
        image[offset + 3] = static_cast<uint8_t>((length / 16) >> 8);
        std::copy(name.begin(), name.begin() + std::min<size_t>(name.size(), 12), image.begin() + offset + 4);
        image[offset + 1] = DeviceTreePatcher::partition_checksum(&image[offset], 16);
    };
    write_header(0, 0x70, common_size, "common");
    size_t cursor = 16;
    for (size_t i = 0; i < variables.size(); ++i) {
        const std::string entry = variables[i].first + "=" + variables[i].second;
        if (cursor > common_size || entry.size() + 1 >= common_size - cursor) break;
        std::copy(entry.begin(), entry.end(), image.begin() + cursor);
        cursor += entry.size(); image[cursor++] = 0;
    }
    write_header(common_size, 0x7F, size - common_size, "wwwwwwwwwwww");
    return image;
}

uint8_t DeviceTreePatcher::partition_checksum(const uint8_t* bytes, size_t length) {
    uint8_t sum = 0;
    for (size_t i = 0; i < length; ++i) {
        const uint8_t old = sum; sum = static_cast<uint8_t>(sum + bytes[i]);
        if (sum < old) ++sum;
    }
    return sum;
}

void DeviceTreePatcher::patch_nvram_proxy_data(std::vector<uint8_t>& tree, const std::vector<NVRAMVariable>& variables) {
    PropertyLocation loc;
    if (!first_property(tree, {"chosen"}, "nvram-proxy-data", loc) || loc.length < 64 || loc.length % 16) return;
    const std::vector<uint8_t> image = nvram_image(loc.length, variables);
    std::copy(image.begin(), image.end(), tree.begin() + loc.value_offset);
}

void DeviceTreePatcher::patch_clock_frequencies(std::vector<uint8_t>& tree) {
    PropertyLocation loc;
    if (!first_property(tree, {"arm-io"}, "clock-frequencies", loc) || loc.length % 4) return;
    for (size_t offset = 0; offset < loc.length; offset += 4) write32(tree, loc.value_offset + offset, static_cast<uint32_t>(kTimebaseHz));
}

void DeviceTreePatcher::add_ram_disk(std::vector<uint8_t>& tree, uint32_t address, uint32_t size) {
    std::vector<uint8_t> value(8, 0); write32(value, 0, address); write32(value, 4, size);
    add_property(tree, {"chosen", "memory-map"}, "RAMDisk", value);
}

void DeviceTreePatcher::disable_secure_root_check(std::vector<uint8_t>& tree) {
    rename_property(tree, {}, "secure-root-prefix", "podium-unused-secure-root");
}
void DeviceTreePatcher::enable_debugging(std::vector<uint8_t>& tree) { set_word_property(tree, {"chosen"}, "debug-enabled", 1); }
void DeviceTreePatcher::set_lcd_panel_id(std::vector<uint8_t>& tree, uint32_t id) { set_word_property(tree, {"arm-io", "mipi-dsim", "lcd"}, "lcd-panel-id", id); }
void DeviceTreePatcher::set_dot_pitch(std::vector<uint8_t>& tree, uint32_t dpi) { set_word_property(tree, {"arm-io", "clcd"}, "dot-pitch", dpi); }
void DeviceTreePatcher::set_display_scale(std::vector<uint8_t>& tree, uint32_t scale) { set_word_property(tree, {"chosen"}, "display-scale", scale); }
void DeviceTreePatcher::set_vram(std::vector<uint8_t>& tree, uint32_t address, uint32_t size) { set_pair_property(tree, {"vram"}, "reg", address, size); }

void DeviceTreePatcher::mark_no_effaceable_storage(std::vector<uint8_t>& tree) {
    add_property(tree, {"defaults"}, "no-effaceable-storage", std::vector<uint8_t>());
}

} }
