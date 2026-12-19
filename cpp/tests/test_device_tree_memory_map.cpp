#include "device_tree_memory_map.h"
#include <cassert>
#include <iostream>

using namespace podium::firmware;

static void le32(std::vector<uint8_t>& out, uint32_t value) {
    out.push_back(static_cast<uint8_t>(value));
    out.push_back(static_cast<uint8_t>(value >> 8));
    out.push_back(static_cast<uint8_t>(value >> 16));
    out.push_back(static_cast<uint8_t>(value >> 24));
}

static std::vector<uint8_t> property(const std::string& name, const std::vector<uint8_t>& value) {
    std::vector<uint8_t> out(32, 0);
    for (size_t i = 0; i < name.size() && i < 32; ++i) out[i] = static_cast<uint8_t>(name[i]);
    le32(out, static_cast<uint32_t>(value.size()));
    out.insert(out.end(), value.begin(), value.end());
    while (out.size() % 4) out.push_back(0);
    return out;
}

static std::vector<uint8_t> words(std::initializer_list<uint32_t> values) {
    std::vector<uint8_t> out;
    for (std::initializer_list<uint32_t>::const_iterator i = values.begin(); i != values.end(); ++i) le32(out, *i);
    return out;
}

static std::vector<uint8_t> node(const std::vector<std::vector<uint8_t> >& properties,
                                 const std::vector<std::vector<uint8_t> >& children) {
    std::vector<uint8_t> out;
    le32(out, static_cast<uint32_t>(properties.size()));
    le32(out, static_cast<uint32_t>(children.size()));
    for (size_t i = 0; i < properties.size(); ++i) out.insert(out.end(), properties[i].begin(), properties[i].end());
    for (size_t i = 0; i < children.size(); ++i) out.insert(out.end(), children[i].begin(), children[i].end());
    return out;
}

int main() {
    const std::vector<uint8_t> sdio = node(std::vector<std::vector<uint8_t> >{
        property("name", std::vector<uint8_t>{'s', 'd', 'i', 'o', 0}),
        property("compatible", std::vector<uint8_t>{'s','d','i','o',',','s','5','l','8','9','3','0','x',0}),
        property("reg", words({0, 0x1000})),
        property("interrupts", words({38, 1})),
        property("interrupt-parent", words({0x1234})),
    }, std::vector<std::vector<uint8_t> >());
    const std::vector<uint8_t> vic = node(std::vector<std::vector<uint8_t> >{
        property("name", std::vector<uint8_t>{'v','i','c',0}),
        property("compatible", std::vector<uint8_t>{'v','i','c',',','p','l','1','9','2',0}),
        property("AAPL,phandle", words({0x1234})),
    }, std::vector<std::vector<uint8_t> >());
    const std::vector<uint8_t> arm_io = node(std::vector<std::vector<uint8_t> >{
        property("name", std::vector<uint8_t>{'a','r','m','-','i','o',0}),
        property("#address-cells", words({1})),
        property("#size-cells", words({1})),
        property("ranges", words({0, 0x80000000u, 0x40000000u})),
    }, std::vector<std::vector<uint8_t> >{sdio, vic});
    const std::vector<uint8_t> tree = node(std::vector<std::vector<uint8_t> >{
        property("#address-cells", words({1})), property("#size-cells", words({1})),
    }, std::vector<std::vector<uint8_t> >{arm_io});

    const std::vector<DeviceTreeNode> inventory = DeviceTreeMemoryMap::nodes(tree);
    assert(inventory.size() == 4);
    const DeviceTreeNode* controller = nullptr;
    for (size_t i = 0; i < inventory.size(); ++i) if (inventory[i].path == "/arm-io/sdio") controller = &inventory[i];
    assert(controller);
    assert(controller->compatible_identifiers() == std::vector<std::string>(1, "sdio,s5l8930x"));
    DeviceTreeRegion raw_region = {0, 0x1000};
    assert(controller->regions().size() == 1 && controller->regions()[0] == raw_region);
    assert(controller->property_words("interrupts") == std::vector<uint32_t>({38, 1}));
    assert(controller->property_words("interrupt-parent")[0] == 0x1234);
    assert(DeviceTreeMemoryMap::node_referenced_by(0x1234, inventory)->path == "/arm-io/vic");

    const std::vector<DeviceTreeRegion> physical = DeviceTreeMemoryMap::physical_regions(*controller, inventory);
    DeviceTreeRegion mapped_region = {0x80000000u, 0x1000};
    assert(physical.size() == 1 && physical[0] == mapped_region);
    const std::vector<DeviceTreeRegion> peripherals = DeviceTreeMemoryMap::peripheral_regions(
        tree, DeviceTreeMemoryMap::AddressRange(0x40000000u, 0x80000000u),
        std::vector<DeviceTreeMemoryMap::AddressRange>(1, DeviceTreeMemoryMap::AddressRange(0, 0x00100000u)));
    assert(peripherals.size() == 1 && peripherals[0] == mapped_region);
    std::vector<uint8_t> truncated_tree(8, 0);
    truncated_tree[0] = 1; // Declares a property but omits its bytes.
    assert(DeviceTreeMemoryMap::nodes(truncated_tree).empty());

    std::cout << "Device-tree memory map tests passed.\n";
    return 0;
}
