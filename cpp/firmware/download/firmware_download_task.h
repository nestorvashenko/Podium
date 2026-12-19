#ifndef PODIUM_FIRMWARE_DOWNLOAD_FIRMWARE_DOWNLOAD_TASK_H
#define PODIUM_FIRMWARE_DOWNLOAD_FIRMWARE_DOWNLOAD_TASK_H

// was FirmwareDownloadTask.swift

#include <atomic>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <functional>
#include <stdexcept>
#include <string>
#include <thread>

namespace podium {
namespace firmware {

/// Raised when cancel() aborts an in-flight download. The downloader treats
/// it like Swift's URLError.cancelled: the phase returns to idle.
class FirmwareDownloadCancelled : public std::runtime_error {
public:
    FirmwareDownloadCancelled() : std::runtime_error("download cancelled") {}
};

/// Downloads one URL straight to a destination file, reporting progress.
/// URLSession's delegate/continuation pair becomes a plain callback plus a
/// synchronous worker thread; `download_async()` wraps that in a completion.
class FirmwareDownloadTask {
public:
    using ProgressCallback = std::function<void(int64_t written, int64_t total)>;
    using Completion = std::function<void(const std::exception_ptr& error)>;

    FirmwareDownloadTask(std::filesystem::path destination, ProgressCallback on_progress);

    FirmwareDownloadTask(const FirmwareDownloadTask&) = delete;
    FirmwareDownloadTask& operator=(const FirmwareDownloadTask&) = delete;

    ~FirmwareDownloadTask();

    /// Blocking download; throws FirmwareDownloadError / FirmwareDownloadCancelled.
    void download(const std::string& url);

    /// Starts `download()` on a worker thread; completion receives the
    /// exception (if any) instead of throwing across the thread boundary.
    void download_async(const std::string& url, Completion completion = {});

    void cancel();
    bool is_cancelled() const { return cancelled_.load(); }
    bool is_running() const { return running_.load(); }

    /// Joins a download started with download_async().
    void wait();

    const std::filesystem::path& destination() const { return destination_; }

private:
    std::filesystem::path destination_;
    ProgressCallback on_progress_;
    std::atomic<bool> cancelled_{false};
    std::atomic<bool> running_{false};
    std::thread worker_;
};

} // namespace firmware
} // namespace podium

#endif // PODIUM_FIRMWARE_DOWNLOAD_FIRMWARE_DOWNLOAD_TASK_H
