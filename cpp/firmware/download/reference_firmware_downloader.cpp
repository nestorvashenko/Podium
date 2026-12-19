#include "reference_firmware_downloader.h"

// was ReferenceFirmwareDownloader.swift

#include "file_hasher.h"
#include "firmware_download_error.h"
#include "platform_paths.h"
#include "podium_shared.h"

#include <algorithm>
#include <cctype>
#include <exception>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace podium {
namespace firmware {

namespace {

bool case_insensitive_equal(const std::string& left, const std::string& right) {
    if (left.size() != right.size()) return false;
    for (size_t i = 0; i < left.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(left[i])) !=
            std::tolower(static_cast<unsigned char>(right[i])))
            return false;
    }
    return true;
}

void remove_temporary(const std::filesystem::path& path) {
    std::error_code error;
    std::filesystem::remove(path, error);
}

} // namespace

ReferenceFirmwareDownloader::ReferenceFirmwareDownloader(IPSWMeAPIClient api_client,
                                                         PhaseCallback on_phase)
    : api_client_(std::move(api_client)), on_phase_(std::move(on_phase)) {}

FirmwareDownloadPhase ReferenceFirmwareDownloader::phase() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return phase_;
}

bool ReferenceFirmwareDownloader::is_active() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return phase_.is_active();
}

void ReferenceFirmwareDownloader::set_phase(const FirmwareDownloadPhase& phase) {
    PhaseCallback callback;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        phase_ = phase;
        callback = on_phase_;
    }
    if (callback) callback(phase);
}

void ReferenceFirmwareDownloader::download_if_needed(FirmwareLibrary& library) {
    if (is_active()) return;
    for (const auto& firmware : library.firmwares()) {
        if (is_compatible(firmware.compatibility)) return;
    }
    run(library);
}

void ReferenceFirmwareDownloader::retry(FirmwareLibrary& library) {
    if (is_active()) return;
    run(library);
}

void ReferenceFirmwareDownloader::cancel() {
    std::shared_ptr<FirmwareDownloadTask> task;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        task = active_task_;
        active_task_.reset();
        phase_ = FirmwareDownloadPhase::idle();
    }
    if (task) task->cancel();
}

void ReferenceFirmwareDownloader::run(FirmwareLibrary& library) {
    set_phase(FirmwareDownloadPhase::checking_availability());
    try {
        const IPSWMeFirmwareInfo info = api_client_.fetch_reference_firmware_info();

        // Temporary directory in the Swift original; platform caches are the
        // portable equivalent.
        const std::filesystem::path temporary =
            platform::caches_directory() / ("podium-download-" + make_uuid() + ".ipsw");

        auto task = std::make_shared<FirmwareDownloadTask>(
            temporary, [this](int64_t written, int64_t total) {
                set_phase(FirmwareDownloadPhase::downloading(written, total));
                log_message(LogCategory::Firmware,
                            "Downloaded " + formatted_byte_count(written) + " of " +
                                formatted_byte_count(total));
            });
        {
            std::lock_guard<std::mutex> lock(mutex_);
            active_task_ = task;
        }
        set_phase(FirmwareDownloadPhase::downloading(0, info.filesize));

        task->download(info.url);
        {
            std::lock_guard<std::mutex> lock(mutex_);
            active_task_.reset();
        }

        set_phase(FirmwareDownloadPhase::verifying());
        const std::string checksum = sha256_file(temporary);
        if (!case_insensitive_equal(checksum, info.sha256sum)) {
            remove_temporary(temporary);
            set_phase(FirmwareDownloadPhase::failed(
                FirmwareDownloadError::checksum_mismatch().user_message()));
            return;
        }

        set_phase(FirmwareDownloadPhase::importing());
        const ImportedFirmware imported = library.import_firmware(temporary);
        library.set_active(imported);
        remove_temporary(temporary);

        set_phase(FirmwareDownloadPhase::completed());
    } catch (const FirmwareDownloadCancelled&) {
        set_phase(FirmwareDownloadPhase::idle());
    } catch (const FriendlyError& error) {
        set_phase(FirmwareDownloadPhase::failed(error.user_message()));
    } catch (const std::exception&) {
        set_phase(FirmwareDownloadPhase::failed(
            "Podium couldn't download the firmware. Check your connection and try again."));
    }
}

} // namespace firmware
} // namespace podium
