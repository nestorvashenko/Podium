#include "device_tree_memory_map.h"
#include "device_tree_patcher.h"
#include <cassert>
#include <iostream>

using namespace podium::firmware;

static void put32(std::vector<uint8_t>& out, uint32_t value) {
    out.push_back(static_cast<uint8_t>(value)); out.push_back(static_cast<uint8_t>(value >> 8));
    out.push_back(static_cast<uint8_t>(value >> 16)); out.push_back(static_cast<uint8_t>(value >> 24));
}
static std::vector<uint8_t> bytes32(uint32_t value) { std::vector<uint8_t> b; put32(b, value); return b; }
static std::vector<uint8_t> property(const std::string& name, const std::vector<uint8_t>& value) {
    std::vector<uint8_t> p(32, 0);
    for (size_t i = 0; i < name.size() && i < 32; ++i) p[i] = static_cast<uint8_t>(name[i]);
    put32(p, static_cast<uint32_t>(value.size())); p.insert(p.end(), value.begin(), value.end());
    while (p.size() % 4) p.push_back(0);
    return p;
}
static std::vector<uint8_t> node(const std::vector<std::vector<uint8_t> >& props,
                                 const std::vector<std::vector<uint8_t> >& children) {
    std::vector<uint8_t> data; put32(data, static_cast<uint32_t>(props.size())); put32(data, static_cast<uint32_t>(children.size()));
    for (size_t i = 0; i < props.size(); ++i) data.insert(data.end(), props[i].begin(), props[i].end());
    for (size_t i = 0; i < children.size(); ++i) data.insert(data.end(), children[i].begin(), children[i].end());
    return data;
}
static std::vector<uint8_t> name(const char* value) {
    std::vector<uint8_t> b(value, value + std::char_traits<char>::length(value)); b.push_back(0); return b;
}
static const DeviceTreeNode* find_node(const std::vector<DeviceTreeNode>& nodes, const std::string& path) {
    for (size_t i = 0; i < nodes.size(); ++i) if (nodes[i].path == path) return &nodes[i];
    return nullptr;
}
static uint32_t property_word(const DeviceTreeNode& node, const std::string& key) {
    uint32_t value = 0; assert(node.property_word(key, value)); return value;
}

int main() {
    const std::vector<std::string> clocks = {"bus-frequency", "peripheral-frequency", "memory-frequency",
        "timebase-frequency", "clock-frequency", "fixed-frequency"};
    std::vector<std::vector<uint8_t> > cpu_props(1, property("name", name("cpu0")));
    for (size_t i = 0; i < clocks.size(); ++i) cpu_props.push_back(property(clocks[i], bytes32(0)));
    cpu_props.push_back(property("unrelated", bytes32(0)));
    const std::vector<uint8_t> cpus = node(std::vector<std::vector<uint8_t> >(1, property("name", name("cpus"))),
                                          std::vector<std::vector<uint8_t> >(1, node(cpu_props, std::vector<std::vector<uint8_t> >())));
    const std::vector<uint8_t> pram = node(std::vector<std::vector<uint8_t> >{
        property("name", name("pram")), property("reg", std::vector<uint8_t>(8, 0))
    }, std::vector<std::vector<uint8_t> >());
    const std::vector<uint8_t> memory_map = node(std::vector<std::vector<uint8_t> >{
        property("name", name("memory-map"))
    }, std::vector<std::vector<uint8_t> >());
    const std::vector<uint8_t> chosen = node(std::vector<std::vector<uint8_t> >{
        property("name", name("chosen")), property("nvram-proxy-data", std::vector<uint8_t>(128, 0)),
        property("debug-enabled", bytes32(0)), property("display-scale", bytes32(0))
    }, std::vector<std::vector<uint8_t> >(1, memory_map));
    const std::vector<uint8_t> root = node(std::vector<std::vector<uint8_t> >{
        property("secure-root-prefix", name("md"))
    }, std::vector<std::vector<uint8_t> >{cpus, pram, chosen});

    std::vector<uint8_t> tree = root;
    const size_t original_size = tree.size();
    DeviceTreePatcher::patch_clock_placeholders(tree);
    assert(tree.size() == original_size + 24);
    DeviceTreePatcher::patch_pram_region(tree, 0x40001000u, 0x2000u);
    DeviceTreePatcher::patch_nvram_proxy_data(tree);
    DeviceTreePatcher::add_ram_disk(tree, 0x50000000u, 0x01000000u);
    DeviceTreePatcher::enable_debugging(tree);
    DeviceTreePatcher::set_display_scale(tree);
    DeviceTreePatcher::disable_secure_root_check(tree);
    DeviceTreePatcher::mark_no_effaceable_storage(tree);

    const std::vector<DeviceTreeNode> parsed = DeviceTreeMemoryMap::nodes(tree);
    const DeviceTreeNode* cpu0 = find_node(parsed, "/cpus/cpu0");
    const DeviceTreeNode* patched_pram = find_node(parsed, "/pram");
    const DeviceTreeNode* patched_chosen = find_node(parsed, "/chosen");
    const DeviceTreeNode* patched_map = find_node(parsed, "/chosen/memory-map");
    assert(cpu0 && patched_pram && patched_chosen && patched_map);
    assert(property_word(*patched_pram, "reg") == 0x40001000u);
    assert(property_word(*patched_chosen, "debug-enabled") == 1);
    assert(property_word(*patched_chosen, "display-scale") == DeviceTreePatcher::DisplayScale);
    assert(patched_map->properties.find("RAMDisk") != patched_map->properties.end());
    assert(patched_map->properties.find("no-effaceable-storage") == patched_map->properties.end());
    assert(find_node(parsed, "/defaults") == nullptr); // absent target is a no-op

    const std::vector<uint8_t>& nvram = patched_chosen->properties.find("nvram-proxy-data")->second;
    assert(nvram.size() == 128 && nvram[0] == 0x70 && nvram[64] == 0x7F);
    std::vector<uint8_t> common_header(nvram.begin(), nvram.begin() + 16);
    std::vector<uint8_t> free_header(nvram.begin() + 64, nvram.begin() + 80);
    const uint8_t common_checksum = common_header[1], free_checksum = free_header[1];
    common_header[1] = free_header[1] = 0;
    assert(DeviceTreePatcher::partition_checksum(&common_header[0], 16) == common_checksum);
    assert(DeviceTreePatcher::partition_checksum(&free_header[0], 16) == free_checksum);
    assert(tree.size() > original_size + 24); // Added RAMDisk property.

    std::cout << "Device-tree patcher tests passed.\n";
    return 0;
}
