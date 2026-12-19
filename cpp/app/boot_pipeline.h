#ifndef PODIUM_APP_BOOT_PIPELINE_H
#define PODIUM_APP_BOOT_PIPELINE_H

#include <cstddef>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace podium {
namespace app {

struct PreparedBoot {
    std::vector<uint8_t> kernel;
    std::vector<uint8_t> device_tree;
    std::filesystem::path root_filesystem;
    std::string display_name;
    bool persistent_storage = true;
};

struct BootProgress {
    std::string phase;
    double fraction = 0;
};

// First-launch root filesystem preparation plus kernel/device-tree extraction
// from an IPSW.  (was the first half of EmulatorCore.boot + RootFilesystemPreparer)
bool prepare_boot(const std::filesystem::path& ipsw,
                  const std::function<void(const BootProgress&)>& progress,
                  PreparedBoot* result,
                  std::string* error);

} // namespace app
} // namespace podium

#endif
