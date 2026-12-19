#ifndef PODIUM_PLATFORM_PATHS_H
#define PODIUM_PLATFORM_PATHS_H

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace podium {
namespace platform {

// Replacements for Foundation's Bundle/FileManager/URL, portable across
// macOS, Linux and Windows.  Call init() once from main() so that resource
// lookup can find files shipped next to the executable.

void init(int argc, char** argv);

const std::filesystem::path& executable_path();
const std::filesystem::path& executable_directory();
const std::filesystem::path& resources_directory();
const std::filesystem::path& documents_directory();
const std::filesystem::path& application_support_directory();
const std::filesystem::path& caches_directory();

// Looks in resources_directory(), then next to the executable, then in the
// current working directory.  Returns an empty path when not found.
std::filesystem::path find_resource(const std::string& name);

std::vector<uint8_t> read_file(const std::filesystem::path& path);
std::string read_file_as_string(const std::filesystem::path& path);
bool write_file(const std::filesystem::path& path, const void* data, size_t length);
bool file_exists(const std::filesystem::path& path);
uint64_t file_size(const std::filesystem::path& path);
void create_directories(const std::filesystem::path& path);

std::string last_error_message();

} // namespace platform
} // namespace podium

#endif
