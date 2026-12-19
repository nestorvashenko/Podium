#ifndef PODIUM_FIRMWARE_DEVICE_TREE_MEMORY_MAP_H
#define PODIUM_FIRMWARE_DEVICE_TREE_MEMORY_MAP_H

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace podium { namespace firmware {

struct DeviceTreeRegion {
    uint32_t address;
    uint32_t size;
    bool operator==(const DeviceTreeRegion& other) const {
        return address == other.address && size == other.size;
    }
};

struct DeviceTreeNode {
    std::string name;
    std::string path;
    std::string parent_path;
    bool has_parent;
    std::map<std::string, std::vector<uint8_t> > properties;

    bool property_word(const std::string& key, uint32_t& value) const;
    std::vector<uint32_t> property_words(const std::string& key) const;
    std::vector<std::string> compatible_identifiers() const;
    std::vector<DeviceTreeRegion> regions() const;
    uint32_t phandle() const;
};

class DeviceTreeMemoryMap {
public:
    typedef std::pair<uint32_t, uint32_t> AddressRange;
    static std::vector<DeviceTreeNode> nodes(const std::vector<uint8_t>& tree);
    static const DeviceTreeNode* node_referenced_by(uint32_t phandle,
                                                    const std::vector<DeviceTreeNode>& nodes);
    static std::vector<DeviceTreeRegion> physical_regions(const DeviceTreeNode& node,
                                                          const std::vector<DeviceTreeNode>& nodes);
    static std::vector<DeviceTreeRegion> peripheral_regions(
        const std::vector<uint8_t>& tree, AddressRange ram_range,
        const std::vector<AddressRange>& other_exclusions = std::vector<AddressRange>());
};

} }
#endif
