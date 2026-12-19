#ifndef PODIUM_PLATFORM_HTTP_CLIENT_H
#define PODIUM_PLATFORM_HTTP_CLIENT_H

#include <cstdint>
#include <functional>
#include <stdexcept>
#include <string>
#include <vector>

namespace podium {
namespace platform {

class HttpError : public std::runtime_error {
public:
    enum class Kind { Network, HttpStatus, Aborted, Unavailable };
    HttpError(Kind kind, const std::string& message, long status = 0);
    Kind kind() const { return kind_; }
    long status() const { return status_; }
private:
    Kind kind_;
    long status_;
};

struct HttpResponse {
    long status_code = 0;
    std::vector<uint8_t> body;
    std::string effective_url;
};

struct HttpRequest {
    std::string url;
    std::string user_agent = "Podium/0.1";
    // Receives (downloaded, total) in bytes; return false to abort.
    std::function<bool(uint64_t, uint64_t)> progress;
};

HttpResponse http_get(const HttpRequest& request);

// Downloads straight to disk, so a multi-hundred-megabyte IPSW never has to
// be held in memory.  An existing file is resumed with Range when possible.
void http_download_to_file(const HttpRequest& request, const std::string& path);

} // namespace platform
} // namespace podium

#endif
