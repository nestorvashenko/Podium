#include "firmware_download_task.h"

// was FirmwareDownloadTask.swift

#include "firmware_download_error.h"
#include "http_client.h"

#include <cerrno>
#include <system_error>
#include <utility>

namespace podium {
namespace firmware {

namespace {

struct RunningGuard {
    std::atomic<bool>& flag;
    explicit RunningGuard(std::atomic<bool>& value) : flag(value) { flag.store(true); }
    ~RunningGuard() { flag.store(false); }
};

void remove_partial_file(const std::filesystem::path& path) {
    std::error_code error;
    std::filesystem::remove(path, error);
}

} // namespace

FirmwareDownloadTask::FirmwareDownloadTask(std::filesystem::path destination,
                                           ProgressCallback on_progress)
    : destination_(std::move(destination)), on_progress_(std::move(on_progress)) {}

FirmwareDownloadTask::~FirmwareDownloadTask() {
    cancel();
    wait();
}

void FirmwareDownloadTask::download(const std::string& url) {
    RunningGuard guard(running_);

    platform::HttpRequest request;
    request.url = url;
    request.progress = [this](uint64_t written, uint64_t total) {
        if (cancelled_.load()) return false;
        if (on_progress_)
            on_progress_(static_cast<int64_t>(written), static_cast<int64_t>(total));
        return !cancelled_.load();
    };

    try {
        // The libcurl wrapper writes directly to `destination`, which is the
        // equivalent of URLSession's move from its temporary file.
        platform::http_download_to_file(request, destination_.string());
    } catch (const platform::HttpError& error) {
        if (cancelled_.load() || error.kind() == platform::HttpError::Kind::Aborted) {
            remove_partial_file(destination_);
            throw FirmwareDownloadCancelled();
        }
        throw FirmwareDownloadError::network(error);
    } catch (const std::exception& error) {
        throw FirmwareDownloadError::network(error);
    }
}

void FirmwareDownloadTask::download_async(const std::string& url, Completion completion) {
    wait(); // a task represents a single download, as in the Swift original
    worker_ = std::thread([this, url, completion]() {
        std::exception_ptr failure;
        try {
            download(url);
        } catch (...) {
            failure = std::current_exception();
        }
        if (completion) completion(failure);
    });
}

void FirmwareDownloadTask::cancel() {
    cancelled_.store(true);
}

void FirmwareDownloadTask::wait() {
    if (worker_.joinable()) worker_.join();
}

} // namespace firmware
} // namespace podium
