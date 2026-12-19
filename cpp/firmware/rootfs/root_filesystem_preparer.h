#ifndef PODIUM_FIRMWARE_ROOTFS_ROOT_FILESYSTEM_PREPARER_H
#define PODIUM_FIRMWARE_ROOTFS_ROOT_FILESYSTEM_PREPARER_H

// was RootFilesystemPreparer.swift
//
// Produces the root filesystem image the emulator boots from, straight from
// the imported IPSW, once: stream the encrypted root filesystem DMG out of
// the IPSW, decrypt it, read its HFSX partition, apply the recipe, and write
// a new packed volume. The prepared system image stays next to the IPSW with
// a version marker; the persistent user image is owned by the app's support
// store.

#include "hfsplus_volume.h"
#include "root_filesystem_builder.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace podium {
namespace firmware {

/// Swift's `PreparationError`, with user-facing messages.
class PreparationError : public FriendlyError {
public:
    enum class Kind { WrongFirmware, MissingRootFilesystem, IncompleteDecryption, InvalidHFSImage };

    PreparationError(Kind kind, const std::string& detail);
    Kind kind() const { return kind_; }

    static PreparationError wrong_firmware(const std::string& build);
    static PreparationError missing_root_filesystem();
    static PreparationError incomplete_decryption();
    static PreparationError invalid_hfs_image(const std::string& detail);

private:
    Kind kind_;
};

class RootFilesystemPreparer {
public:
    /// Progress phases, named exactly as in the Swift enum (for UI display).
    enum class Phase { Extracting, Building };
    static const char* phase_name(Phase phase);
    static constexpr const char* kPhaseExtracting = "extracting";
    static constexpr const char* kPhaseBuilding = "building";

    static constexpr const char* reference_build = "10B500";
    static constexpr int version = RootFilesystemRecipe::version;
    static constexpr uint64_t free_space = RootFilesystemRecipe::free_space;

    struct PrepareOptions {
        std::vector<uint8_t> keybag_bootstrap;
        std::vector<uint8_t> sync_daemon;
        std::vector<uint8_t> first_boot_state;
        std::vector<std::string> boot_read_files;
    };

    using ProgressCallback = std::function<void(const std::string& phase, double fraction)>;

    /// The version-marked system image beside the IPSW is up to date.
    static bool is_prepared(const std::filesystem::path& ipsw);

    /// Returns the persistent user image, building/copying it if needed.
    static std::filesystem::path prepare(const std::filesystem::path& ipsw,
                                         const PrepareOptions& options,
                                         const ProgressCallback& progress = {});

    /// Stable user-volume location in Application Support; independent of the
    /// imported IPSW's generated filename and lifetime.
    static std::filesystem::path user_image_path();
    /// The prepared image next to the IPSW (`<name>.rootfs.hfs`).
    static std::filesystem::path prepared_image_path(const std::filesystem::path& ipsw);

    /// Reads and validates the primary HFS+ volume header in a raw image.
    static HFSPlusVolumeHeader read_volume_header(const std::filesystem::path& image);

    /// Streams the root filesystem DMG out of the IPSW, decrypting it into a
    /// UDIF image at `decrypted`.
    static void decrypt_root_filesystem(const std::filesystem::path& ipsw,
                                        const std::filesystem::path& decrypted,
                                        const std::function<void(double)>& progress = {});

private:
    static std::filesystem::path prepare_system_image(const std::filesystem::path& ipsw,
                                                      const PrepareOptions& options,
                                                      const ProgressCallback& progress);
    static std::filesystem::path build(const std::filesystem::path& decrypted,
                                       const std::filesystem::path& image,
                                       const std::filesystem::path& partial,
                                       const PrepareOptions& options,
                                       const ProgressCallback& progress);
    static std::filesystem::path prepare_user_image(const std::filesystem::path& prepared,
                                                    const std::filesystem::path& user);
};

}  // namespace firmware
}  // namespace podium

#endif  // PODIUM_FIRMWARE_ROOTFS_ROOT_FILESYSTEM_PREPARER_H
