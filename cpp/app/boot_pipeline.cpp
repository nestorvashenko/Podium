// was the first half of EmulatorCore.boot + RootFilesystemPreparer
#include "boot_pipeline.h"

#include "firmware/boot/device_tree_extractor.h"
#include "firmware/boot/kernelcache_extractor.h"
#include "firmware/rootfs/root_filesystem_preparer.h"
#include "platform/platform_paths.h"
#include "shared/podium_shared.h"

#include <cstddef>
#include <filesystem>
#include <string>
#include <vector>

namespace podium {
namespace app {

namespace {

std::vector<uint8_t> bundled_bytes(const std::string& name, bool required,
                                   std::string* error) {
    const std::filesystem::path path = platform::find_resource(name);
    if (path.empty()) {
        if (required && error)
            *error = name + " is missing from the app resources";
        return {};
    }
    return platform::read_file(path);
}

std::vector<std::string> bundled_file_list(const std::string& name) {
    const std::filesystem::path path = platform::find_resource(name);
    if (path.empty()) return {};
    return firmware::RootFilesystemRecipe::file_list(platform::read_file_as_string(path));
}

/// Overall progress: filesystem preparation first (as in Swift), then the
/// kernel and device tree, and finally the session is made by the caller.
double rootfs_fraction(const std::string& phase, double fraction) {
    if (phase == firmware::RootFilesystemPreparer::kPhaseExtracting)
        return 0.05 + 0.20 * fraction;
    if (phase == firmware::RootFilesystemPreparer::kPhaseBuilding)
        return 0.25 + 0.50 * fraction;
    return 0.75;
}

}  // namespace

bool prepare_boot(const std::filesystem::path& ipsw,
                  const std::function<void(const BootProgress&)>& progress,
                  PreparedBoot* result,
                  std::string* error) {
    auto fail = [error](const std::string& message) {
        if (error) *error = message;
        return false;
    };

    if (!result) return fail("No boot result was provided.");
    if (!std::filesystem::exists(ipsw)) return fail("Firmware file not found: " + ipsw.string());

    firmware::RootFilesystemPreparer::PrepareOptions options;
    std::string resource_error;
    options.keybag_bootstrap = bundled_bytes("keybag_bootstrap.bin", true, &resource_error);
    if (!resource_error.empty()) return fail(resource_error);
    options.sync_daemon = bundled_bytes("podium_syncd.bin", false, &resource_error);
    options.first_boot_state = bundled_bytes("first_boot_state.plist", false, &resource_error);
    options.boot_read_files = bundled_file_list("boot_read_files.txt");

    if (progress) progress({"Preparing root filesystem", 0.05});
    try {
        result->root_filesystem = firmware::RootFilesystemPreparer::prepare(
            ipsw, options, [&](const std::string& phase, double fraction) {
                if (progress) progress({"Preparing root filesystem", rootfs_fraction(phase, fraction)});
            });

        if (progress) progress({"Extracting kernelcache", 0.78});
        result->kernel = firmware::KernelcacheExtractor::extract(ipsw);
        if (progress) progress({"Extracting device tree", 0.92});
        result->device_tree = firmware::DeviceTreeExtractor::extract(ipsw);
    } catch (const FriendlyError& exception) {
        std::string message = exception.user_message();
        if (!exception.developer_detail().empty() &&
            exception.developer_detail() != message) {
            message += " (" + exception.developer_detail() + ")";
        }
        return fail(message);
    } catch (const std::exception& exception) {
        return fail(exception.what());
    }

    result->persistent_storage = true;
    result->display_name = ipsw.filename().string();

    if (progress) progress({"Ready", 1.0});
    return true;
}

}  // namespace app
}  // namespace podium
