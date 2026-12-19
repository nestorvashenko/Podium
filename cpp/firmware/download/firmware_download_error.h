#ifndef PODIUM_FIRMWARE_DOWNLOAD_FIRMWARE_DOWNLOAD_ERROR_H
#define PODIUM_FIRMWARE_DOWNLOAD_FIRMWARE_DOWNLOAD_ERROR_H

// was FirmwareDownloadError.swift

#include "podium_shared.h"

#include <exception>
#include <string>

namespace podium {
namespace firmware {

class FirmwareDownloadError : public FriendlyError {
public:
    enum class Kind { Network, NotFound, DecodingFailed, ChecksumMismatch };

    FirmwareDownloadError(Kind kind, const std::string& underlying)
        : FriendlyError(user_message_for(kind), developer_detail_for(kind, underlying)),
          kind_(kind) {}

    Kind kind() const { return kind_; }

    static FirmwareDownloadError network(const std::exception& underlying) {
        return FirmwareDownloadError(Kind::Network, describe(underlying));
    }
    static FirmwareDownloadError not_found() {
        return FirmwareDownloadError(Kind::NotFound, "");
    }
    static FirmwareDownloadError decoding_failed(const std::exception& underlying) {
        return FirmwareDownloadError(Kind::DecodingFailed, describe(underlying));
    }
    static FirmwareDownloadError checksum_mismatch() {
        return FirmwareDownloadError(Kind::ChecksumMismatch, "");
    }

private:
    static const char* user_message_for(Kind kind) {
        switch (kind) {
            case Kind::Network:          return "Podium couldn't reach ipsw.me to download the firmware.";
            case Kind::NotFound:         return "The reference firmware isn't available for download right now.";
            case Kind::DecodingFailed:   return "Podium got an unexpected response while looking up the firmware.";
            case Kind::ChecksumMismatch: return "The downloaded firmware didn't match its expected checksum.";
        }
        return "Podium couldn't download the firmware.";
    }

    static std::string developer_detail_for(Kind kind, const std::string& underlying) {
        switch (kind) {
            case Kind::Network:
            case Kind::DecodingFailed:
                return underlying;
            case Kind::NotFound:
                return "api.ipsw.me returned no firmware for " +
                       ReferenceFirmware::device().identifier + " / " +
                       ReferenceFirmware::build_version() + ".";
            case Kind::ChecksumMismatch:
                return "SHA-256 of the downloaded file did not match ipsw.me's reported sha256sum.";
        }
        return {};
    }

    static std::string describe(const std::exception& error) {
        const auto* friendly = dynamic_cast<const FriendlyError*>(&error);
        return friendly ? friendly->user_message() : std::string(error.what());
    }

    Kind kind_;
};

} // namespace firmware
} // namespace podium

#endif // PODIUM_FIRMWARE_DOWNLOAD_FIRMWARE_DOWNLOAD_ERROR_H
