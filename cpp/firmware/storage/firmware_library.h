#ifndef PODIUM_FIRMWARE_STORAGE_FIRMWARE_LIBRARY_H
#define PODIUM_FIRMWARE_STORAGE_FIRMWARE_LIBRARY_H

// was FirmwareLibrary.swift

#include "imported_firmware.h"

#include <filesystem>
#include <functional>
#include <vector>

namespace podium {
namespace firmware {

/// Owns every firmware Podium has imported: where it lives on disk, what
/// Podium knows about it, and which one (if any) is the active target.
///
/// Imported firmware is always a *copy* under Application Support
/// (Podium/Firmware); the user's original IPSW is never modified.
///
/// Swift's library holds a PersistentGuestStorage and calls its
/// removeFirmware(at:emulatorIsBusy:removeImportedFile:) hook before deleting
/// a stored IPSW. The emulator-side storage class belongs to another porting
/// area, so the hook is injected here as a callback; the default enforces the
/// "power off before removing firmware" rule and deletes the imported file.
class FirmwareLibrary {
public:
    /// (stored file path, emulator is busy, delete imported file callback)
    using GuestStorageRemovalHandler =
        std::function<void(const std::filesystem::path&, bool, const std::function<void()>&)>;

    explicit FirmwareLibrary(std::filesystem::path storage_directory = {},
                             GuestStorageRemovalHandler guest_storage_removal = {});

    FirmwareLibrary(const FirmwareLibrary&) = delete;
    FirmwareLibrary& operator=(const FirmwareLibrary&) = delete;

    const std::vector<ImportedFirmware>& firmwares() const { return firmwares_; }
    bool is_importing() const { return is_importing_; }

    const ImportedFirmware* active_firmware() const;

    const std::filesystem::path& storage_directory() const { return storage_directory_; }
    std::filesystem::path index_file_path() const { return storage_directory_ / "index.json"; }
    std::filesystem::path file_path(const ImportedFirmware& firmware) const {
        return storage_directory_ / firmware.stored_file_name;
    }

    /// Copies `source` into Podium's storage, then parses the copy.
    /// Throws on copy/parse failure and removes the partial copy.
    ImportedFirmware import_firmware(const std::filesystem::path& source);

    void remove(const ImportedFirmware& firmware, bool emulator_is_busy);
    void set_active(const ImportedFirmware& firmware);

    /// Re-parses the stored copy and confirms its metadata still matches
    /// what Podium recorded at import time (not a cryptographic check).
    bool verify(const ImportedFirmware& firmware) const;

private:
    void persist_index() const;
    static std::vector<ImportedFirmware> load_index(const std::filesystem::path& path);

    std::vector<ImportedFirmware> firmwares_;
    bool is_importing_ = false;
    std::filesystem::path storage_directory_;
    GuestStorageRemovalHandler guest_storage_removal_;
};

} // namespace firmware
} // namespace podium

#endif // PODIUM_FIRMWARE_STORAGE_FIRMWARE_LIBRARY_H
