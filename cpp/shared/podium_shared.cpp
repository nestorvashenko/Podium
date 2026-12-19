#include "podium_shared.h"

#include <algorithm>
#include <cctype>
#include <sstream>
#include <iomanip>

namespace podium {

//-----------------------------------------------------------------------------
// ByteBuffer::from_hex
//-----------------------------------------------------------------------------
ByteBuffer ByteBuffer::from_hex(const std::string& hex) {
    if (hex.size() % 2 != 0) {
        throw std::invalid_argument("hex string must have an even number of characters");
    }
    ByteBuffer buf;
    buf.reserve(hex.size() / 2);
    for (size_t i = 0; i + 1 < hex.size(); i += 2) {
        unsigned int value = 0;
        std::istringstream iss(hex.substr(i, 2));
        iss >> std::hex >> value;
        if (iss.fail()) {
            throw std::invalid_argument("invalid hex string");
        }
        buf.push_back(static_cast<uint8_t>(value));
    }
    return buf;
}

//-----------------------------------------------------------------------------
// Logging
//-----------------------------------------------------------------------------
namespace {
LogCallback g_log_callback;
} // namespace

void set_log_callback(LogCallback cb) {
    g_log_callback = std::move(cb);
}

void log_message(LogCategory category, const std::string& message) {
    if (g_log_callback) {
        g_log_callback(category, message);
    } else {
        // Fallback: write to stderr with a category prefix.
        const char* cat = "?";
        switch (category) {
            case LogCategory::Firmware: cat = "firmware"; break;
            case LogCategory::Emulator: cat = "emulator"; break;
            case LogCategory::UI:       cat = "ui";       break;
        }
        std::fprintf(stderr, "[%s] %s\n", cat, message.c_str());
    }
}

//-----------------------------------------------------------------------------
// DeviceCatalog
//-----------------------------------------------------------------------------
namespace {
const SupportedDevice g_ipod_touch_4 = {
    "iPod4,1",
    "iPod touch (4th generation)",
    "iPod touch 4",
};

const std::vector<SupportedDevice> g_all_devices = { g_ipod_touch_4 };
} // namespace

const SupportedDevice& DeviceCatalog::ipod_touch_4() {
    return g_ipod_touch_4;
}

std::vector<SupportedDevice> DeviceCatalog::all() {
    return g_all_devices;
}

const SupportedDevice* DeviceCatalog::device_for_identifier(
    const std::string& identifier) {
    for (const auto& d : g_all_devices) {
        if (d.identifier == identifier) return &d;
    }
    return nullptr;
}

//-----------------------------------------------------------------------------
// ReferenceFirmware
//-----------------------------------------------------------------------------
namespace {
const std::string g_product_version = "6.1.6";
const std::string g_build_version   = "10B500";
} // namespace

const SupportedDevice& ReferenceFirmware::device() {
    return g_ipod_touch_4;
}

const std::string& ReferenceFirmware::product_version() {
    return g_product_version;
}

const std::string& ReferenceFirmware::build_version() {
    return g_build_version;
}

//-----------------------------------------------------------------------------
// FriendlyError
//-----------------------------------------------------------------------------
FriendlyError::FriendlyError(const std::string& user_message,
                             const std::string& developer_detail)
    : std::runtime_error(user_message),
      user_message_(user_message),
      developer_detail_(developer_detail) {}

//-----------------------------------------------------------------------------
// ByteCountFormatting
//-----------------------------------------------------------------------------
std::string formatted_byte_count(int64_t bytes) {
    static const char* units[] = { "B", "KB", "MB", "GB", "TB" };
    if (bytes == 0) return "0 B";
    int64_t abs_bytes = bytes < 0 ? -bytes : bytes;
    int unit_index = 0;
    double value = static_cast<double>(abs_bytes);
    while (value >= 1024.0 && unit_index < 4) {
        value /= 1024.0;
        ++unit_index;
    }
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%.0f %s", value, units[unit_index]);
    return std::string(buf);
}

//-----------------------------------------------------------------------------
// AppStorageKeys
//-----------------------------------------------------------------------------
namespace app_storage_keys {
const char* appearance                    = "podium.appearance";
const char* confirm_before_deleting_firmware = "podium.confirmBeforeDeletingFirmware";
const char* show_developer_settings       = "podium.showDeveloperSettings";
const char* show_frame_rate               = "podium.showFrameRate";
} // namespace app_storage_keys

} // namespace podium
