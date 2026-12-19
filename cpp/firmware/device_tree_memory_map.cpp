#include "device_tree_memory_map.h"

#include <algorithm>
#include <limits>
#include <set>

namespace podium { namespace firmware {
namespace {
const size_t kNodeHeaderSize = 8;
const size_t kPropertyNameSize = 32;
const size_t kPropertyHeaderSize = kPropertyNameSize + 4;

bool has_bytes(const std::vector<uint8_t>& bytes, size_t offset, size_t count) {
    return offset <= bytes.size() && count <= bytes.size() - offset;
}

uint32_t read_le32(const std::vector<uint8_t>& bytes, size_t offset) {
    return static_cast<uint32_t>(bytes[offset]) |
           (static_cast<uint32_t>(bytes[offset + 1]) << 8) |
           (static_cast<uint32_t>(bytes[offset + 2]) << 16) |
           (static_cast<uint32_t>(bytes[offset + 3]) << 24);
}

std::string c_string(const std::vector<uint8_t>& bytes) {
    size_t size = 0;
    while (size < bytes.size() && bytes[size] != 0) ++size;
    return std::string(bytes.begin(), bytes.begin() + size);
}

bool property_cell_count(const DeviceTreeNode& node, const std::string& property,
                         int default_value, int& result) {
    std::map<std::string, std::vector<uint8_t> >::const_iterator found = node.properties.find(property);
    if (found == node.properties.end()) { result = default_value; return true; }
    if (found->second.size() < 4) return false;
    const uint32_t count = read_le32(found->second, 0);
    if (count < 1 || count > 2) return false;
    result = static_cast<int>(count);
    return true;
}

bool cell_value(const std::vector<uint8_t>& data, size_t offset, int count, uint64_t& result) {
    if (count < 1 || count > 2 || !has_bytes(data, offset, static_cast<size_t>(count) * 4)) return false;
    result = 0;
    for (int i = 0; i < count; ++i) result = (result << 32) | read_le32(data, offset + static_cast<size_t>(i) * 4);
    return true;
}

const DeviceTreeNode* find_path(const std::vector<DeviceTreeNode>& nodes, const std::string& path) {
    for (size_t i = 0; i < nodes.size(); ++i) if (nodes[i].path == path) return &nodes[i];
    return nullptr;
}

bool translate_address(uint64_t& address, uint64_t size, const DeviceTreeNode& initial_bus,
                       const std::vector<DeviceTreeNode>& nodes) {
    const DeviceTreeNode* bus = &initial_bus;
    while (bus->path != "/") {
        if (!bus->has_parent) return false;
        const DeviceTreeNode* parent = find_path(nodes, bus->parent_path);
        if (!parent) return false;
        std::map<std::string, std::vector<uint8_t> >::const_iterator ranges_it = bus->properties.find("ranges");
        if (ranges_it == bus->properties.end()) return false;
        const std::vector<uint8_t>& ranges = ranges_it->second;

        if (!ranges.empty()) {
            int child_address_cells, parent_address_cells, size_cells;
            if (!property_cell_count(*bus, "#address-cells", 2, child_address_cells) ||
                !property_cell_count(*parent, "#address-cells", 1, parent_address_cells) ||
                !property_cell_count(*bus, "#size-cells", 1, size_cells)) return false;
            const size_t tuple_bytes = static_cast<size_t>(child_address_cells + parent_address_cells + size_cells) * 4;
            if (tuple_bytes == 0 || ranges.size() % tuple_bytes != 0) return false;
            bool mapped = false;
            for (size_t offset = 0; offset < ranges.size(); offset += tuple_bytes) {
                uint64_t child_base, parent_base, range_size;
                if (!cell_value(ranges, offset, child_address_cells, child_base) ||
                    !cell_value(ranges, offset + static_cast<size_t>(child_address_cells) * 4,
                                parent_address_cells, parent_base) ||
                    !cell_value(ranges, offset + static_cast<size_t>(child_address_cells + parent_address_cells) * 4,
                                size_cells, range_size) || range_size == 0 || address < child_base) continue;
                const uint64_t delta = address - child_base;
                if (delta > range_size || size > range_size - delta ||
                    parent_base > std::numeric_limits<uint64_t>::max() - delta) continue;
                address = parent_base + delta;
                mapped = true;
                break;
            }
            if (!mapped) return false;
        }
        bus = parent;
    }
    return true;
}

bool collect(const std::vector<uint8_t>& data, size_t offset, bool has_parent,
             const std::string& parent_path, std::vector<DeviceTreeNode>& result,
             size_t& end_offset) {
    if (!has_bytes(data, offset, kNodeHeaderSize)) return false;
    const uint32_t property_count = read_le32(data, offset);
    const uint32_t child_count = read_le32(data, offset + 4);
    size_t cursor = offset + kNodeHeaderSize;
    DeviceTreeNode node;
    node.parent_path = parent_path;
    node.has_parent = has_parent;

    for (uint32_t i = 0; i < property_count; ++i) {
        if (!has_bytes(data, cursor, kPropertyHeaderSize)) return false;
        size_t name_length = 0;
        while (name_length < kPropertyNameSize && data[cursor + name_length] != 0) ++name_length;
        const std::string name(data.begin() + cursor, data.begin() + cursor + name_length);
        const uint32_t raw_length = read_le32(data, cursor + kPropertyNameSize);
        const size_t length = static_cast<size_t>(raw_length & 0x7FFFFFFFu);
        const size_t value_offset = cursor + kPropertyHeaderSize;
        if (length > std::numeric_limits<size_t>::max() - 3) return false;
        const size_t padded_length = (length + 3) & ~static_cast<size_t>(3);
        if (!has_bytes(data, value_offset, padded_length)) return false;
        node.properties[name] = std::vector<uint8_t>(data.begin() + value_offset,
                                                     data.begin() + value_offset + length);
        cursor = value_offset + padded_length;
    }

    std::map<std::string, std::vector<uint8_t> >::const_iterator name = node.properties.find("name");
    node.name = name == node.properties.end() ? std::string() : c_string(name->second);
    node.path = has_parent ? (parent_path == "/" ? "/" + node.name : parent_path + "/" + node.name) : "/";
    result.push_back(node);

    for (uint32_t i = 0; i < child_count; ++i) {
        if (!collect(data, cursor, true, node.path, result, cursor)) return false;
    }
    end_offset = cursor;
    return true;
}

} // namespace

bool DeviceTreeNode::property_word(const std::string& key, uint32_t& value) const {
    std::map<std::string, std::vector<uint8_t> >::const_iterator found = properties.find(key);
    if (found == properties.end() || found->second.size() < 4) return false;
    value = read_le32(found->second, 0);
    return true;
}

std::vector<uint32_t> DeviceTreeNode::property_words(const std::string& key) const {
    std::vector<uint32_t> values;
    std::map<std::string, std::vector<uint8_t> >::const_iterator found = properties.find(key);
    if (found == properties.end()) return values;
    for (size_t offset = 0; offset + 4 <= found->second.size(); offset += 4)
        values.push_back(read_le32(found->second, offset));
    return values;
}

std::vector<std::string> DeviceTreeNode::compatible_identifiers() const {
    std::vector<std::string> values;
    std::map<std::string, std::vector<uint8_t> >::const_iterator found = properties.find("compatible");
    if (found == properties.end()) return values;
    size_t start = 0;
    for (size_t i = 0; i <= found->second.size(); ++i) {
        if (i == found->second.size() || found->second[i] == 0) {
            if (i > start) values.push_back(std::string(found->second.begin() + start, found->second.begin() + i));
            start = i + 1;
        }
    }
    return values;
}

std::vector<DeviceTreeRegion> DeviceTreeNode::regions() const {
    std::vector<DeviceTreeRegion> result;
    std::map<std::string, std::vector<uint8_t> >::const_iterator found = properties.find("reg");
    if (found == properties.end()) return result;
    for (size_t offset = 0; offset + 8 <= found->second.size(); offset += 8) {
        DeviceTreeRegion region = { read_le32(found->second, offset), read_le32(found->second, offset + 4) };
        result.push_back(region);
    }
    return result;
}

uint32_t DeviceTreeNode::phandle() const {
    uint32_t value = 0;
    return property_word("AAPL,phandle", value) || property_word("phandle", value) ? value : 0;
}

std::vector<DeviceTreeNode> DeviceTreeMemoryMap::nodes(const std::vector<uint8_t>& tree) {
    std::vector<DeviceTreeNode> result;
    size_t end_offset = 0;
    if (!collect(tree, 0, false, std::string(), result, end_offset)) return std::vector<DeviceTreeNode>();
    return result;
}

const DeviceTreeNode* DeviceTreeMemoryMap::node_referenced_by(
    uint32_t phandle, const std::vector<DeviceTreeNode>& nodes) {
    for (size_t i = 0; i < nodes.size(); ++i) if (nodes[i].phandle() == phandle && phandle != 0) return &nodes[i];
    return nullptr;
}

std::vector<DeviceTreeRegion> DeviceTreeMemoryMap::physical_regions(
    const DeviceTreeNode& node, const std::vector<DeviceTreeNode>& nodes) {
    std::vector<DeviceTreeRegion> result;
    if (!node.has_parent) return result;
    const DeviceTreeNode* parent = find_path(nodes, node.parent_path);
    if (!parent) return result;
    std::map<std::string, std::vector<uint8_t> >::const_iterator reg = node.properties.find("reg");
    if (reg == node.properties.end()) return result;
    int address_cells, size_cells;
    if (!property_cell_count(*parent, "#address-cells", 2, address_cells) ||
        !property_cell_count(*parent, "#size-cells", 1, size_cells)) return result;
    const size_t tuple_bytes = static_cast<size_t>(address_cells + size_cells) * 4;
    if (!tuple_bytes || reg->second.size() % tuple_bytes) return result;

    for (size_t offset = 0; offset < reg->second.size(); offset += tuple_bytes) {
        uint64_t address, size;
        if (!cell_value(reg->second, offset, address_cells, address) ||
            !cell_value(reg->second, offset + static_cast<size_t>(address_cells) * 4, size_cells, size) ||
            size == 0 || !translate_address(address, size, *parent, nodes) ||
            address > UINT32_MAX || size > UINT32_MAX || size > UINT64_MAX - address ||
            address + size > static_cast<uint64_t>(UINT32_MAX) + 1) continue;
        DeviceTreeRegion region = { static_cast<uint32_t>(address), static_cast<uint32_t>(size) };
        result.push_back(region);
    }
    return result;
}

std::vector<DeviceTreeRegion> DeviceTreeMemoryMap::peripheral_regions(
    const std::vector<uint8_t>& tree, AddressRange ram_range,
    const std::vector<AddressRange>& other_exclusions) {
    const std::vector<DeviceTreeNode> inventory = nodes(tree);
    std::vector<DeviceTreeRegion> result;
    std::set<uint32_t> seen;
    std::vector<AddressRange> exclusions(1, ram_range);
    exclusions.insert(exclusions.end(), other_exclusions.begin(), other_exclusions.end());
    const auto excluded = [&exclusions](const DeviceTreeRegion& region) {
        const uint64_t start = region.address;
        const uint64_t end = start + region.size;
        for (size_t i = 0; i < exclusions.size(); ++i)
            if (start < exclusions[i].second && exclusions[i].first < end) return true;
        return false;
    };

    for (size_t i = 0; i < inventory.size(); ++i) {
        const std::vector<DeviceTreeRegion> regions = physical_regions(inventory[i], inventory);
        for (size_t j = 0; j < regions.size(); ++j) {
            if (excluded(regions[j])) continue;
            const uint32_t aliases[] = { regions[j].address, regions[j].address ^ 0x80000000u };
            for (size_t a = 0; a < 2; ++a) {
                DeviceTreeRegion candidate = { aliases[a], regions[j].size };
                if (!excluded(candidate) && seen.insert(candidate.address).second) result.push_back(candidate);
            }
        }
    }
    return result;
}

} }
