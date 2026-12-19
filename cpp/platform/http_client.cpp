#include "http_client.h"

#include <algorithm>
#include <cstdio>
#include <fstream>

#ifdef PODIUM_HAVE_CURL
#include <curl/curl.h>
#endif

namespace podium {
namespace platform {

HttpError::HttpError(Kind kind, const std::string& message, long status)
    : std::runtime_error(message), kind_(kind), status_(status) {}

#ifndef PODIUM_HAVE_CURL

HttpResponse http_get(const HttpRequest&) {
    throw HttpError(HttpError::Kind::Unavailable,
                    "network support unavailable: rebuild with libcurl");
}

void http_download_to_file(const HttpRequest&, const std::string&) {
    throw HttpError(HttpError::Kind::Unavailable,
                    "network support unavailable: rebuild with libcurl");
}

#else

namespace {

struct CurlGlobal {
    CurlGlobal() { curl_global_init(CURL_GLOBAL_DEFAULT); }
    ~CurlGlobal() { curl_global_cleanup(); }
};

CurlGlobal& curl_global() {
    static CurlGlobal global;
    return global;
}

class CurlHandle {
public:
    CurlHandle() : handle_(curl_easy_init()) {
        if (!handle_) throw HttpError(HttpError::Kind::Network, "could not initialize libcurl");
        curl_easy_setopt(handle_, CURLOPT_USERAGENT, "Podium/0.1");
        curl_easy_setopt(handle_, CURLOPT_FOLLOWLOCATION, 1L);
        curl_easy_setopt(handle_, CURLOPT_FAILONERROR, 0L);
        curl_easy_setopt(handle_, CURLOPT_SSL_VERIFYPEER, 1L);
        curl_easy_setopt(handle_, CURLOPT_NOPROGRESS, 0L);
    }
    ~CurlHandle() { if (handle_) curl_easy_cleanup(handle_); }

    CURL* get() const { return handle_; }

private:
    CURL* handle_;
};

size_t append_body(char* data, size_t size, size_t count, void* userdata) {
    auto* body = static_cast<std::vector<uint8_t>*>(userdata);
    auto* bytes = reinterpret_cast<const uint8_t*>(data);
    body->insert(body->end(), bytes, bytes + size * count);
    return size * count;
}

int progress_callback(void* userdata, curl_off_t downloaded, curl_off_t total) {
    auto* progress = static_cast<std::function<bool(uint64_t, uint64_t)>*>(userdata);
    if (progress && *progress) {
        return (*progress)(static_cast<uint64_t>(downloaded), static_cast<uint64_t>(total)) ? 0 : 1;
    }
    return 0;
}

void check_curl(CURLcode code) {
    if (code == CURLE_OK) return;
    if (code == CURLE_ABORTED_BY_CALLBACK)
        throw HttpError(HttpError::Kind::Aborted, "download cancelled");
    throw HttpError(HttpError::Kind::Network, std::string("network error: ") + curl_easy_strerror(code));
}

} // namespace

HttpResponse http_get(const HttpRequest& request) {
    curl_global();
    CurlHandle curl;
    HttpResponse response;
    curl_easy_setopt(curl.get(), CURLOPT_URL, request.url.c_str());
    if (!request.user_agent.empty())
        curl_easy_setopt(curl.get(), CURLOPT_USERAGENT, request.user_agent.c_str());
    curl_easy_setopt(curl.get(), CURLOPT_WRITEFUNCTION, append_body);
    curl_easy_setopt(curl.get(), CURLOPT_WRITEDATA, &response.body);
    if (request.progress) {
        curl_easy_setopt(curl.get(), CURLOPT_XFERINFOFUNCTION, progress_callback);
        curl_easy_setopt(curl.get(), CURLOPT_XFERINFODATA, &request.progress);
    }
    check_curl(curl_easy_perform(curl.get()));
    curl_easy_getinfo(curl.get(), CURLINFO_RESPONSE_CODE, &response.status_code);
    char* effective_url = nullptr;
    if (curl_easy_getinfo(curl.get(), CURLINFO_EFFECTIVE_URL, &effective_url) == CURLE_OK && effective_url)
        response.effective_url = effective_url;
    if (response.status_code != 200)
        throw HttpError(HttpError::Kind::HttpStatus, "HTTP status " + std::to_string(response.status_code),
                        response.status_code);
    return response;
}

void http_download_to_file(const HttpRequest& request, const std::string& path) {
    curl_global();
    CurlHandle curl;

    uint64_t existing = 0;
    std::ifstream check(path, std::ios::binary | std::ios::ate);
    if (check) existing = static_cast<uint64_t>(check.tellg());
    check.close();

    FILE* file = nullptr;
    if (existing > 0) {
        file = std::fopen(path.c_str(), "ab");
        if (file) {
            std::string range = std::to_string(existing) + "-";
            curl_easy_setopt(curl.get(), CURLOPT_RANGE, range.c_str());
        }
    }
    if (!file) {
        file = std::fopen(path.c_str(), "wb");
        existing = 0;
    }
    if (!file) throw HttpError(HttpError::Kind::Network, "could not open download destination: " + path);

    struct FileWriter {
        FILE* file;
        static size_t write(char* data, size_t size, size_t count, void* userdata) {
            auto* self = static_cast<FileWriter*>(userdata);
            return std::fwrite(data, 1, size * count, self->file);
        }
    } writer{file};

    curl_easy_setopt(curl.get(), CURLOPT_URL, request.url.c_str());
    if (!request.user_agent.empty())
        curl_easy_setopt(curl.get(), CURLOPT_USERAGENT, request.user_agent.c_str());
    curl_easy_setopt(curl.get(), CURLOPT_WRITEFUNCTION, FileWriter::write);
    curl_easy_setopt(curl.get(), CURLOPT_WRITEDATA, &writer);
    if (request.progress) {
        // libcurl reports bytes for this transfer; add the resumed prefix.
        auto progress = [existing, user_progress = request.progress](uint64_t downloaded, uint64_t total) {
            return user_progress(existing + downloaded, existing + total);
        };
        curl_easy_setopt(curl.get(), CURLOPT_XFERINFOFUNCTION, progress_callback);
        curl_easy_setopt(curl.get(), CURLOPT_XFERINFODATA, &progress);
    }
    CURLcode code = curl_easy_perform(curl.get());
    long status = 0;
    curl_easy_getinfo(curl.get(), CURLINFO_RESPONSE_CODE, &status);
    std::fclose(file);
    check_curl(code);
    if (status != 200 && status != 206)
        throw HttpError(HttpError::Kind::HttpStatus, "HTTP status " + std::to_string(status), status);
}

#endif

} // namespace platform
} // namespace podium
