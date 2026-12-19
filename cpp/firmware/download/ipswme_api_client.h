#ifndef PODIUM_FIRMWARE_DOWNLOAD_IPSWME_API_CLIENT_H
#define PODIUM_FIRMWARE_DOWNLOAD_IPSWME_API_CLIENT_H

// was IPSWMeAPIClient.swift and IPSWMeFirmwareInfo.swift

#include "podium_shared.h"

#include <cstdint>
#include <string>

namespace podium {
namespace firmware {

/// A single firmware entry from api.ipsw.me's
/// /v4/ipsw/{identifier}/{buildid} endpoint. ipsw.me does not host the file:
/// `url` resolves straight to Apple's CDN.
struct IPSWMeFirmwareInfo {
    std::string identifier;
    std::string version;
    std::string buildid;
    std::string sha256sum;
    int64_t filesize = 0;
    std::string url;
};

struct IPSWMeAPIClient {
    /// https://api.ipsw.me/v4/ipsw/iPod4,1/10B500
    static std::string reference_firmware_endpoint();

    /// Throws FirmwareDownloadError on network/status/decoding failures.
    IPSWMeFirmwareInfo fetch_reference_firmware_info() const;
};

} // namespace firmware
} // namespace podium

#endif // PODIUM_FIRMWARE_DOWNLOAD_IPSWME_API_CLIENT_H
