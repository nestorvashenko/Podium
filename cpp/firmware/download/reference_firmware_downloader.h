#ifndef PODIUM_FIRMWARE_DOWNLOAD_REFERENCE_FIRMWARE_DOWNLOADER_H
#define PODIUM_FIRMWARE_DOWNLOAD_REFERENCE_FIRMWARE_DOWNLOADER_H

// was ReferenceFirmwareDownloader.swift

#include "firmware_download_phase.h"
#include "firmware_download_task.h"
#include "firmware_library.h"
#include "ipswme_api_client.h"

#include <functional>
#include <memory>
#include <mutex>

namespace podium {
namespace firmware {

/// Fetches Podium's one reference firmware from Apple's CDN (via ipsw.me's
/// index) straight into the firmware library. It never touches a
/// user-provided file: the download is verified against ipsw.me's published
/// SHA-256 before going through the same import path as a manual IPSW.
///
/// Swift's @Observable phase becomes an explicit callback; the run itself is
/// synchronous, so a caller that wants non-blocking behaviour can invoke
/// these methods on its own worker thread.
class ReferenceFirmwareDownloader {
public:
    using PhaseCallback = std::function<void(const FirmwareDownloadPhase&)>;

    explicit ReferenceFirmwareDownloader(IPSWMeAPIClient api_client = IPSWMeAPIClient(),
                                         PhaseCallback on_phase = {});

    ReferenceFirmwareDownloader(const ReferenceFirmwareDownloader&) = delete;
    ReferenceFirmwareDownloader& operator=(const ReferenceFirmwareDownloader&) = delete;

    FirmwareDownloadPhase phase() const;
    bool is_active() const;

    /// Starts a download only if nothing compatible is already imported.
    /// Safe to call every time the main screen appears.
    void download_if_needed(FirmwareLibrary& library);
    void retry(FirmwareLibrary& library);
    void cancel();

private:
    void set_phase(const FirmwareDownloadPhase& phase);
    void run(FirmwareLibrary& library);

    mutable std::mutex mutex_;
    IPSWMeAPIClient api_client_;
    PhaseCallback on_phase_;
    FirmwareDownloadPhase phase_;
    std::shared_ptr<FirmwareDownloadTask> active_task_;
};

} // namespace firmware
} // namespace podium

#endif // PODIUM_FIRMWARE_DOWNLOAD_REFERENCE_FIRMWARE_DOWNLOADER_H
