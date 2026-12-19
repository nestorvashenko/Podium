#include "settings.h"

#include "platform/json.h"
#include "platform/platform_paths.h"

namespace podium {
namespace app {

Settings::Settings() : path_(platform::application_support_directory() / "settings.json") {
    load();
}

void Settings::load() {
    if (!platform::file_exists(path_)) return;
    auto json = platform::parse_json(platform::read_file_as_string(path_));
    appearance_ = appearance_from_label(json["appearance"].as_string("System"));
    confirm_before_deleting_firmware_ = json["confirm_before_deleting_firmware"].as_bool(true);
    show_developer_settings_ = json["show_developer_settings"].as_bool(false);
    show_frame_rate_ = json["show_frame_rate"].as_bool(false);
    measured_boot_instructions_ = json["measured_boot_instructions"].as_double(0);
}

void Settings::save() const {
    platform::JsonValue::Object object;
    object["appearance"] = platform::JsonValue(appearance_label(appearance_));
    object["confirm_before_deleting_firmware"] = platform::JsonValue(confirm_before_deleting_firmware_);
    object["show_developer_settings"] = platform::JsonValue(show_developer_settings_);
    object["show_frame_rate"] = platform::JsonValue(show_frame_rate_);
    object["measured_boot_instructions"] = platform::JsonValue(measured_boot_instructions_);
    std::string text = platform::JsonValue(std::move(object)).dump();
    platform::write_file(path_, text.data(), text.size());
}

} // namespace app
} // namespace podium
