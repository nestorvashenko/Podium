#ifndef PODIUM_FIRMWARE_DOWNLOAD_FIRMWARE_DOWNLOAD_PHASE_H
#define PODIUM_FIRMWARE_DOWNLOAD_FIRMWARE_DOWNLOAD_PHASE_H

// was FirmwareDownloadPhase.swift

#include <cstdint>
#include <string>

namespace podium {
namespace firmware {

/// Swift's enum-with-associated-values becomes a small value struct; the
/// case itself is `kind`, its payload the remaining fields.
struct FirmwareDownloadPhase {
    enum class Kind {
        Idle,
        CheckingAvailability,
        Downloading,
        Verifying,
        Importing,
        Completed,
        Failed,
    };

    Kind kind = Kind::Idle;
    int64_t bytes_written = 0;
    int64_t total_bytes = 0;
    std::string failure_message;

    static FirmwareDownloadPhase idle() { return FirmwareDownloadPhase{}; }
    static FirmwareDownloadPhase checking_availability() {
        FirmwareDownloadPhase phase;
        phase.kind = Kind::CheckingAvailability;
        return phase;
    }
    static FirmwareDownloadPhase downloading(int64_t written, int64_t total) {
        FirmwareDownloadPhase phase;
        phase.kind = Kind::Downloading;
        phase.bytes_written = written;
        phase.total_bytes = total;
        return phase;
    }
    static FirmwareDownloadPhase verifying() {
        FirmwareDownloadPhase phase;
        phase.kind = Kind::Verifying;
        return phase;
    }
    static FirmwareDownloadPhase importing() {
        FirmwareDownloadPhase phase;
        phase.kind = Kind::Importing;
        return phase;
    }
    static FirmwareDownloadPhase completed() {
        FirmwareDownloadPhase phase;
        phase.kind = Kind::Completed;
        return phase;
    }
    static FirmwareDownloadPhase failed(const std::string& message) {
        FirmwareDownloadPhase phase;
        phase.kind = Kind::Failed;
        phase.failure_message = message;
        return phase;
    }

    bool is_active() const {
        switch (kind) {
            case Kind::Idle:
            case Kind::Completed:
            case Kind::Failed:
                return false;
            case Kind::CheckingAvailability:
            case Kind::Downloading:
            case Kind::Verifying:
            case Kind::Importing:
                return true;
        }
        return false;
    }

    bool operator==(const FirmwareDownloadPhase& other) const {
        return kind == other.kind && bytes_written == other.bytes_written &&
               total_bytes == other.total_bytes && failure_message == other.failure_message;
    }
    bool operator!=(const FirmwareDownloadPhase& other) const { return !(*this == other); }
};

} // namespace firmware
} // namespace podium

#endif // PODIUM_FIRMWARE_DOWNLOAD_FIRMWARE_DOWNLOAD_PHASE_H
