#include "ipswme_api_client.h"

// was IPSWMeAPIClient.swift and IPSWMeFirmwareInfo.swift

#include "firmware_download_error.h"
#include "http_client.h"
#include "json.h"

#include <exception>
#include <stdexcept>

namespace podium {
namespace firmware {

std::string IPSWMeAPIClient::reference_firmware_endpoint() {
    return "https://api.ipsw.me/v4/ipsw/" + ReferenceFirmware::device().identifier +
           "/" + ReferenceFirmware::build_version();
}

IPSWMeFirmwareInfo IPSWMeAPIClient::fetch_reference_firmware_info() const {
    platform::HttpResponse response;
    try {
        platform::HttpRequest request;
        request.url = reference_firmware_endpoint();
        response = platform::http_get(request);
    } catch (const platform::HttpError& error) {
        // URLSession's non-200 responses map to Swift's .notFound.
        if (error.kind() == platform::HttpError::Kind::HttpStatus)
            throw FirmwareDownloadError::not_found();
        throw FirmwareDownloadError::network(error);
    } catch (const std::exception& error) {
        throw FirmwareDownloadError::network(error);
    }

    if (response.status_code != 200) throw FirmwareDownloadError::not_found();

    try {
        const std::string text(response.body.begin(), response.body.end());
        const platform::JsonValue json = platform::parse_json(text);

        auto required_string = [&json](const char* key) -> std::string {
            const auto& value = json[key];
            if (value.type() != platform::JsonValue::Type::String)
                throw std::runtime_error(std::string("ipsw.me response: missing or invalid ") + key);
            return value.as_string();
        };

        IPSWMeFirmwareInfo info;
        info.identifier = required_string("identifier");
        info.version = required_string("version");
        info.buildid = required_string("buildid");
        info.sha256sum = required_string("sha256sum");
        info.url = required_string("url");
        if (info.url.empty())
            throw std::runtime_error("ipsw.me response: empty url");
        if (json["filesize"].type() != platform::JsonValue::Type::Number)
            throw std::runtime_error("ipsw.me response: missing or invalid filesize");
        info.filesize = json["filesize"].as_int();
        return info;
    } catch (const std::exception& error) {
        throw FirmwareDownloadError::decoding_failed(error);
    }
}

} // namespace firmware
} // namespace podium
