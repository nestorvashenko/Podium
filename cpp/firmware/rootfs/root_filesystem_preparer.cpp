// was RootFilesystemPreparer.swift
#include "root_filesystem_preparer.h"

#include "plist.h"
#include "platform_paths.h"
#include "reference_firmware_keys.h"
#include "udif_disk_image.h"
#include "zip_reader.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <utility>

namespace podium {
namespace firmware {

namespace {

std::string version_string() { return std::to_string(RootFilesystemRecipe::version); }

std::filesystem::path append_extension(const std::filesystem::path& path,
                                       const std::string& extension) {
    return std::filesystem::path(path.string() + "." + extension);
}

std::filesystem::path marker_path(const std::filesystem::path& image) {
    return append_extension(image, "version");
}

std::string trim(const std::string& text) {
    size_t first = 0;
    while (first < text.size() && std::isspace(static_cast<unsigned char>(text[first]))) ++first;
    size_t last = text.size();
    while (last > first && std::isspace(static_cast<unsigned char>(text[last - 1]))) --last;
    return text.substr(first, last - first);
}

std::optional<std::string> read_marker(const std::filesystem::path& image) {
    std::ifstream file(marker_path(image));
    if (!file) return std::nullopt;
    std::ostringstream content;
    content << file.rdbuf();
    return trim(content.str());
}

void write_marker(const std::filesystem::path& image, const std::string& version) {
    std::ofstream file(marker_path(image), std::ios::binary | std::ios::trunc);
    if (!file) throw PreparationError::invalid_hfs_image("couldn't write the version marker");
    file << version;
}

bool has_marker(const std::filesystem::path& image) {
    auto marker = read_marker(image);
    return marker && *marker == version_string();
}

void remove_if_present(const std::filesystem::path& path) {
    std::error_code ec;
    std::filesystem::remove(path, ec);
}

/// Deletes a staged file unless explicitly released (used for the decrypted
/// image when PODIUM_KEEP_DECRYPTED_ROOTFS is set).
class TempPath {
public:
    explicit TempPath(std::filesystem::path path) : path_(std::move(path)) {}
    ~TempPath() { remove_if_present(path_); }
    TempPath(const TempPath&) = delete;
    TempPath& operator=(const TempPath&) = delete;
    const std::filesystem::path& get() const { return path_; }
    void release() { path_.clear(); }

private:
    std::filesystem::path path_;
};

/// If a prior process stopped halfway through replacing an image, restore
/// the complete old image rather than treating the staged one as committed.
void recover_interrupted_replacement(const std::filesystem::path& destination) {
    const std::filesystem::path backup = append_extension(destination, "replacing");
    const std::filesystem::path backup_marker = marker_path(backup);
    const std::filesystem::path marker = marker_path(destination);
    if (std::filesystem::exists(backup)) {
        if (std::filesystem::exists(destination) && std::filesystem::exists(marker)) {
            remove_if_present(backup);
            remove_if_present(backup_marker);
        } else {
            remove_if_present(destination);
            if (std::filesystem::exists(backup_marker)) {
                remove_if_present(marker);
                std::filesystem::rename(backup_marker, marker);
            }
            std::filesystem::rename(backup, destination);
        }
    } else {
        // A first-time copy can survive without a marker if it came from an
        // older release; don't delete the image itself.
        remove_if_present(backup_marker);
    }
}

/// Stages the marker beside the complete temporary image, moves the old
/// image aside and promotes the new one. Deleting the backup is the commit.
void safely_promote(const std::filesystem::path& temporary,
                    const std::filesystem::path& destination,
                    const std::optional<std::string>& marker_version) {
    recover_interrupted_replacement(destination);
    const std::filesystem::path marker = marker_path(destination);
    const std::filesystem::path temporary_marker = marker_path(temporary);
    const std::filesystem::path backup = append_extension(destination, "replacing");
    const std::filesystem::path backup_marker = marker_path(backup);
    remove_if_present(temporary_marker);
    if (marker_version) write_marker(temporary, *marker_version);

    bool moved_old_image = false, moved_old_marker = false;
    bool moved_new_image = false, moved_new_marker = false;
    try {
        if (std::filesystem::exists(destination)) {
            std::filesystem::rename(destination, backup);
            moved_old_image = true;
        }
        if (std::filesystem::exists(marker)) {
            std::filesystem::rename(marker, backup_marker);
            moved_old_marker = true;
        }
        std::filesystem::rename(temporary, destination);
        moved_new_image = true;
        if (marker_version) {
            std::filesystem::rename(temporary_marker, marker);
            moved_new_marker = true;
        }
        if (moved_old_image) {
            std::filesystem::remove(backup);
            moved_old_image = false;
        }
        if (moved_old_marker) remove_if_present(backup_marker);
    } catch (...) {
        if (moved_new_image) remove_if_present(destination);
        if (moved_new_marker) remove_if_present(marker);
        if (moved_old_image) {
            std::error_code ec;
            std::filesystem::rename(backup, destination, ec);
        }
        if (moved_old_marker) {
            remove_if_present(marker);
            std::error_code ec;
            std::filesystem::rename(backup_marker, marker, ec);
        }
        throw;
    }
}

void copy_hfs_image(const std::filesystem::path& source,
                    const std::filesystem::path& destination) {
    RootFilesystemPreparer::read_volume_header(source);
    // No clonefile() on portable filesystems: a byte-for-byte copy instead.
    std::filesystem::copy_file(source, destination,
                               std::filesystem::copy_options::overwrite_existing);
    RootFilesystemPreparer::read_volume_header(destination);
}

}  // namespace

// ---------------------------------------------------------------------------
// Errors and phases
// ---------------------------------------------------------------------------

PreparationError::PreparationError(Kind kind, const std::string& detail)
    : FriendlyError(detail, detail), kind_(kind) {}

PreparationError PreparationError::wrong_firmware(const std::string& build) {
    return PreparationError(Kind::WrongFirmware,
        "root filesystem preparation only supports iOS 6.1.6 (10B500); this is " + build);
}

PreparationError PreparationError::missing_root_filesystem() {
    return PreparationError(Kind::MissingRootFilesystem,
                            "the IPSW has no root filesystem image");
}

PreparationError PreparationError::incomplete_decryption() {
    return PreparationError(Kind::IncompleteDecryption,
                            "the root filesystem image ended early");
}

PreparationError PreparationError::invalid_hfs_image(const std::string& detail) {
    return PreparationError(Kind::InvalidHFSImage, "invalid HFS+ disk image: " + detail);
}

const char* RootFilesystemPreparer::phase_name(Phase phase) {
    switch (phase) {
        case Phase::Extracting: return kPhaseExtracting;
        case Phase::Building: return kPhaseBuilding;
    }
    return kPhaseBuilding;
}

// ---------------------------------------------------------------------------
// Paths, markers and header validation
// ---------------------------------------------------------------------------

std::filesystem::path RootFilesystemPreparer::prepared_image_path(
    const std::filesystem::path& ipsw) {
    return append_extension(ipsw, "rootfs.hfs");
}

std::filesystem::path RootFilesystemPreparer::user_image_path() {
    return platform::application_support_directory() / "VirtualDevices" /
           ReferenceFirmware::device().identifier / ReferenceFirmware::build_version() /
           "user.hfs";
}

bool RootFilesystemPreparer::is_prepared(const std::filesystem::path& ipsw) {
    const std::filesystem::path image = prepared_image_path(ipsw);
    return std::filesystem::exists(image) && has_marker(image);
}

HFSPlusVolumeHeader RootFilesystemPreparer::read_volume_header(
    const std::filesystem::path& image) {
    const uint64_t size = std::filesystem::file_size(image);
    const uint64_t header_end = HFSPlusVolumeHeader::offset + HFSPlusVolumeHeader::byte_count;
    if (size < header_end)
        throw PreparationError::invalid_hfs_image("the file is shorter than its volume header");
    FileVolumeSource source(image);
    HFSPlusVolumeHeader header;
    try {
        header = HFSPlusVolumeHeader(source.readBytes(HFSPlusVolumeHeader::byte_count,
                                                      HFSPlusVolumeHeader::offset));
    } catch (const std::exception&) {
        throw PreparationError::invalid_hfs_image("couldn't read the volume header");
    }
    if (header.signature() != HFSPlusVolumeHeader::signature_hfs_plus &&
        header.signature() != HFSPlusVolumeHeader::signature_hfsx)
        throw PreparationError::invalid_hfs_image("the volume signature isn't HFS+ or HFSX");
    const uint64_t block_size = header.block_size();
    if (block_size < 512 || (block_size & (block_size - 1)) != 0 ||
        header.total_blocks() == 0 || header.free_blocks() > header.total_blocks())
        throw PreparationError::invalid_hfs_image("the allocation counts or block size are invalid");
    if (header.total_blocks() > UINT64_MAX / block_size)
        throw PreparationError::invalid_hfs_image("the volume size overflows");
    const uint64_t volume_size = block_size * header.total_blocks();
    if (volume_size < header_end || volume_size > size)
        throw PreparationError::invalid_hfs_image("the volume header extends beyond the disk image");
    return header;
}

// ---------------------------------------------------------------------------
// Extraction / build
// ---------------------------------------------------------------------------

void RootFilesystemPreparer::decrypt_root_filesystem(
    const std::filesystem::path& ipsw, const std::filesystem::path& decrypted,
    const std::function<void(double)>& progress) {
    platform::ZipArchiveReader zip(ipsw);
    const platform::ZipEntry* manifest_entry = zip.entry_named("BuildManifest.plist");
    if (!manifest_entry) throw PreparationError::missing_root_filesystem();
    const platform::PlistValue manifest = platform::parse_plist(zip.read(*manifest_entry));
    const std::string build = manifest["ProductBuildVersion"].as_string();
    if (build != reference_build) throw PreparationError::wrong_firmware(build);
    const std::string root_path = manifest["BuildIdentities"].at(0)["Manifest"]["OS"]["Info"]["Path"].as_string();
    if (root_path.empty()) throw PreparationError::missing_root_filesystem();
    const platform::ZipEntry* entry = zip.entry_named(root_path);
    if (!entry) throw PreparationError::missing_root_filesystem();

    const std::filesystem::path encrypted = append_extension(decrypted, "encrypted");
    const std::filesystem::path partial = append_extension(decrypted, "partial");
    TempPath encrypted_guard(encrypted);
    TempPath partial_guard(partial);
    remove_if_present(encrypted);
    zip.stream_to_file(*entry, encrypted, progress);

    std::ifstream input(encrypted, std::ios::binary);
    std::ofstream output(partial, std::ios::binary | std::ios::trunc);
    if (!input || !output)
        throw PreparationError::incomplete_decryption();

    std::vector<uint8_t> buffer;
    buffer.reserve(8 << 20);
    EncryptedDiskImageDecryptor decryptor(
        ReferenceFirmwareKeys::root_filesystem(),
        [&](const std::vector<uint8_t>& plain) {
            buffer.insert(buffer.end(), plain.begin(), plain.end());
            if (buffer.size() >= (8 << 20)) {
                output.write(reinterpret_cast<const char*>(buffer.data()),
                             static_cast<std::streamsize>(buffer.size()));
                buffer.clear();
            }
        });
    std::array<uint8_t, 1 << 20> chunk{};
    while (input) {
        input.read(reinterpret_cast<char*>(chunk.data()), static_cast<std::streamsize>(chunk.size()));
        const std::streamsize count = input.gcount();
        if (count > 0) decryptor.feed(chunk.data(), static_cast<size_t>(count));
    }
    if (!buffer.empty())
        output.write(reinterpret_cast<const char*>(buffer.data()),
                     static_cast<std::streamsize>(buffer.size()));
    output.close();
    input.close();
    if (!decryptor.is_complete()) throw PreparationError::incomplete_decryption();

    remove_if_present(decrypted);
    std::filesystem::rename(partial, decrypted);
    encrypted_guard.release();
    remove_if_present(encrypted);
}

std::filesystem::path RootFilesystemPreparer::build(
    const std::filesystem::path& decrypted, const std::filesystem::path& image,
    const std::filesystem::path& partial, const PrepareOptions& options,
    const ProgressCallback& progress) {
    if (progress) progress(phase_name(Phase::Building), 0.0);

    // `volume` borrows `disk`; both must outlive the builder and the write.
    UDIFDiskImage disk(decrypted);
    HFSPlusVolume volume(disk);
    RootFilesystemBuilder builder(volume);
    RootFilesystemRecipe::Options recipe_options;
    recipe_options.keybag_bootstrap = options.keybag_bootstrap;
    if (!options.sync_daemon.empty()) recipe_options.sync_daemon = options.sync_daemon;
    if (!options.first_boot_state.empty()) recipe_options.first_boot_state = options.first_boot_state;
    recipe_options.boot_read_files = options.boot_read_files;
    RootFilesystemRecipe::apply(builder, recipe_options);

    builder.write(partial, free_space, std::nullopt,
                  [&](const HFSPlusVolumeWriter::Progress& written) {
        if (progress) {
            progress(phase_name(Phase::Building),
                     double(written.bytes_written) / double(std::max<uint64_t>(written.total_bytes, 1)));
        }
    });

    const std::filesystem::path ready = append_extension(image, "ready");
    remove_if_present(ready);
    remove_if_present(marker_path(ready));
    std::filesystem::rename(partial, ready);
    write_marker(ready, version_string());
    safely_promote(ready, image, version_string());
    return image;
}

std::filesystem::path RootFilesystemPreparer::prepare_system_image(
    const std::filesystem::path& ipsw, const PrepareOptions& options,
    const ProgressCallback& progress) {
    const std::filesystem::path image = prepared_image_path(ipsw);
    recover_interrupted_replacement(image);
    if (is_prepared(ipsw)) return image;

    // Finish an image written successfully before a previous launch could
    // promote its atomic temporary into the normal prepared path.
    const std::filesystem::path ready = append_extension(image, "ready");
    if (std::filesystem::exists(ready) && has_marker(ready)) {
        safely_promote(ready, image, version_string());
        return image;
    }

    const std::filesystem::path decrypted =
        append_extension(ipsw, "rootfs-decrypted.dmg");
    const std::filesystem::path partial = append_extension(image, "partial");
    TempPath partial_guard(partial);
    const bool keep_decrypted = std::getenv("PODIUM_KEEP_DECRYPTED_ROOTFS") != nullptr;
    TempPath decrypted_guard(decrypted);
    if (keep_decrypted) decrypted_guard.release();

    if (keep_decrypted && std::filesystem::exists(decrypted)) {
        return build(decrypted, image, partial, options, progress);
    }
    decrypt_root_filesystem(ipsw, decrypted, [&](double fraction) {
        if (progress) progress(phase_name(Phase::Extracting), fraction);
    });
    return build(decrypted, image, partial, options, progress);
}

std::filesystem::path RootFilesystemPreparer::prepare_user_image(
    const std::filesystem::path& prepared, const std::filesystem::path& user) {
    recover_interrupted_replacement(user);
    if (std::filesystem::exists(user)) return user;
    if (!std::filesystem::exists(prepared))
        throw std::runtime_error("prepared root filesystem is missing: " + prepared.string());

    const std::filesystem::path temporary = append_extension(user, "creating");
    const std::filesystem::path marker = marker_path(temporary);
    remove_if_present(temporary);
    remove_if_present(marker);
    TempPath temporary_guard(temporary);
    TempPath marker_guard(marker);
    copy_hfs_image(prepared, temporary);
    safely_promote(temporary, user, version_string());
    return user;
}

std::filesystem::path RootFilesystemPreparer::prepare(
    const std::filesystem::path& ipsw, const PrepareOptions& options,
    const ProgressCallback& progress) {
    const std::filesystem::path user = user_image_path();
    std::filesystem::create_directories(user.parent_path());
    const std::filesystem::path image = prepare_system_image(ipsw, options, progress);
    return prepare_user_image(image, user);
}

}  // namespace firmware
}  // namespace podium
