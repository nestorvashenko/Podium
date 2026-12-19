#include "platform_paths.h"

#include <cerrno>
#include <cstring>
#include <fstream>
#include <iostream>

namespace podium {
namespace platform {

namespace {

std::filesystem::path g_executable_path;
std::filesystem::path g_executable_directory;
std::filesystem::path g_resources_directory;
std::filesystem::path g_documents_directory;
std::filesystem::path g_app_support_directory;
std::filesystem::path g_caches_directory;

std::filesystem::path home_directory() {
    const char* home = std::getenv("HOME");
    if (home && *home) return std::filesystem::path(home);
#ifdef _WIN32
    const char* profile = std::getenv("USERPROFILE");
    if (profile && *profile) return std::filesystem::path(profile);
#endif
    return std::filesystem::current_path();
}

} // namespace

void init(int, char** argv) {
    std::error_code ec;
    g_executable_path = std::filesystem::weakly_canonical(argv[0], ec);
    if (ec) g_executable_path = std::filesystem::absolute(argv[0], ec);
    g_executable_directory = g_executable_path.parent_path();

    // Resources may live in a Resources/ directory beside the binary
    // (a layout produced by the CMake install rules), or next to it during
    // development.
    auto candidate = g_executable_directory / "Resources";
    if (std::filesystem::is_directory(candidate, ec)) {
        g_resources_directory = candidate;
    } else {
        g_resources_directory = g_executable_directory;
    }

    // XDG-style locations on Linux/macOS; %APPDATA% on Windows.
    const char* xdg_data = std::getenv("XDG_DATA_HOME");
    std::filesystem::path data_root = (xdg_data && *xdg_data)
        ? std::filesystem::path(xdg_data)
        : home_directory() / ".local" / "share";
    const char* xdg_cache = std::getenv("XDG_CACHE_HOME");
    std::filesystem::path cache_root = (xdg_cache && *xdg_cache)
        ? std::filesystem::path(xdg_cache)
        : home_directory() / ".cache";
#ifdef _WIN32
    const char* appdata = std::getenv("APPDATA");
    if (appdata && *appdata) {
        data_root = std::filesystem::path(appdata);
        cache_root = std::filesystem::path(appdata);
    }
#endif
    g_documents_directory = data_root / "podium";
    g_app_support_directory = data_root / "podium";
    g_caches_directory = cache_root / "podium";
    podium::platform::create_directories(g_documents_directory);
    podium::platform::create_directories(g_app_support_directory);
    podium::platform::create_directories(g_caches_directory);
}

const std::filesystem::path& executable_path() { return g_executable_path; }
const std::filesystem::path& executable_directory() { return g_executable_directory; }
const std::filesystem::path& resources_directory() { return g_resources_directory; }
const std::filesystem::path& documents_directory() { return g_documents_directory; }
const std::filesystem::path& application_support_directory() { return g_app_support_directory; }
const std::filesystem::path& caches_directory() { return g_caches_directory; }

std::filesystem::path find_resource(const std::string& name) {
    std::error_code ec;
    std::filesystem::path relative(name);
    auto candidates = {
        g_resources_directory / relative,
        g_executable_directory / relative,
        std::filesystem::path(name),
    };
    for (const auto& path : candidates) {
        if (std::filesystem::exists(path, ec)) return path;
    }
    return {};
}

std::vector<uint8_t> read_file(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return {};
    in.seekg(0, std::ios::end);
    auto size = in.tellg();
    if (size < 0) return {};
    in.seekg(0, std::ios::beg);
    std::vector<uint8_t> bytes(static_cast<size_t>(size));
    if (!bytes.empty()) in.read(reinterpret_cast<char*>(bytes.data()), size);
    bytes.resize(static_cast<size_t>(in.gcount()));
    return bytes;
}

std::string read_file_as_string(const std::filesystem::path& path) {
    auto bytes = read_file(path);
    return std::string(reinterpret_cast<const char*>(bytes.data()), bytes.size());
}

bool write_file(const std::filesystem::path& path, const void* data, size_t length) {
    std::error_code ec;
    if (path.has_parent_path()) std::filesystem::create_directories(path.parent_path(), ec);
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) return false;
    if (length) out.write(static_cast<const char*>(data), static_cast<std::streamsize>(length));
    out.close();
    return static_cast<bool>(out);
}

bool file_exists(const std::filesystem::path& path) {
    std::error_code ec;
    return std::filesystem::exists(path, ec);
}

uint64_t file_size(const std::filesystem::path& path) {
    std::error_code ec;
    return std::filesystem::file_size(path, ec);
}

void create_directories(const std::filesystem::path& path) {
    std::error_code ec;
    std::filesystem::create_directories(path, ec);
}

std::string last_error_message() {
    return std::strerror(errno);
}

} // namespace platform
} // namespace podium
