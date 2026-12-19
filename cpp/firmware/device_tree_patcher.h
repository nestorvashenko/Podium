#ifndef PODIUM_FIRMWARE_DEVICE_TREE_PATCHER_H
#define PODIUM_FIRMWARE_DEVICE_TREE_PATCHER_H

#include <cstdint>
#include <cstddef>
#include <string>
#include <utility>
#include <vector>

namespace podium { namespace firmware {

class DeviceTreePatcher {
public:
    typedef std::pair<std::string, std::string> NVRAMVariable;
    static const uint32_t StandInLCDPanelID = 0x00A2C102u;
    static const uint32_t PanelDotPitch = 326;
    static const uint32_t DisplayScale = 2;

    static void patch_clock_placeholders(std::vector<uint8_t>& tree);
    static void patch_pram_region(std::vector<uint8_t>& tree, uint32_t address, uint32_t size);
    static void patch_nvram_proxy_data(std::vector<uint8_t>& tree,
                                       const std::vector<NVRAMVariable>& variables = default_nvram_variables());
    static void patch_clock_frequencies(std::vector<uint8_t>& tree);
    static void add_ram_disk(std::vector<uint8_t>& tree, uint32_t address, uint32_t size);
    static void disable_secure_root_check(std::vector<uint8_t>& tree);
    static void enable_debugging(std::vector<uint8_t>& tree);
    static void set_lcd_panel_id(std::vector<uint8_t>& tree, uint32_t id = StandInLCDPanelID);
    static void set_dot_pitch(std::vector<uint8_t>& tree, uint32_t dpi = PanelDotPitch);
    static void set_display_scale(std::vector<uint8_t>& tree, uint32_t scale = DisplayScale);
    static void set_vram(std::vector<uint8_t>& tree, uint32_t address, uint32_t size);
    static void mark_no_effaceable_storage(std::vector<uint8_t>& tree);

    static std::vector<uint8_t> nvram_image(size_t size,
                                            const std::vector<NVRAMVariable>& variables = default_nvram_variables());
    static uint8_t partition_checksum(const uint8_t* bytes, size_t length);
    static std::vector<NVRAMVariable> default_nvram_variables();
};

} }
#endif
