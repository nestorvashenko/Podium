#ifndef PODIUM_APP_SETTINGS_H
#define PODIUM_APP_SETTINGS_H

#include <filesystem>
#include <string>

#include "shared/podium_shared.h"

namespace podium {
namespace app {

// Portable replacement for @AppStorage/UserDefaults in the Swift app.
// Stored as a small JSON object in the application support directory.
class Settings {
public:
    Settings();

    AppearanceOption appearance() const { return appearance_; }
    void set_appearance(AppearanceOption value) { appearance_ = value; save(); }

    bool confirm_before_deleting_firmware() const { return confirm_before_deleting_firmware_; }
    void set_confirm_before_deleting_firmware(bool value) {
        confirm_before_deleting_firmware_ = value;
        save();
    }

    bool show_developer_settings() const { return show_developer_settings_; }
    void set_show_developer_settings(bool value) { show_developer_settings_ = value; save(); }

    bool show_frame_rate() const { return show_frame_rate_; }
    void set_show_frame_rate(bool value) { show_frame_rate_ = value; save(); }

    double measured_boot_instructions() const { return measured_boot_instructions_; }
    void set_measured_boot_instructions(double value) { measured_boot_instructions_ = value; save(); }

    void load();
    void save() const;

    const std::filesystem::path& path() const { return path_; }

private:
    std::filesystem::path path_;
    AppearanceOption appearance_ = AppearanceOption::System;
    bool confirm_before_deleting_firmware_ = true;
    bool show_developer_settings_ = false;
    bool show_frame_rate_ = false;
    double measured_boot_instructions_ = 0;
};

} // namespace app
} // namespace podium

#endif
