#ifndef PODIUM_FIRMWARE_PARSING_BUILD_MANIFEST_PLIST_H
#define PODIUM_FIRMWARE_PARSING_BUILD_MANIFEST_PLIST_H

// was BuildManifestPlist.swift

#include "plist.h"

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace podium {
namespace firmware {

/// Mirrors the subset of BuildManifest.plist Podium reads. Field presence
/// varies across iOS versions, so only the three fields the compatibility
/// check depends on are mandatory; missing optional fields degrade to
/// nullopt rather than being guessed at.
struct BuildManifestPlist {
    struct ComponentInfo {
        std::string path;
    };
    struct ManifestComponent {
        ComponentInfo info;
    };
    struct BuildIdentity {
        std::map<std::string, ManifestComponent> manifest;
    };

    std::string product_version;
    std::string product_build_version;
    std::vector<std::string> supported_product_types;
    std::vector<BuildIdentity> build_identities;  // absent in some manifests -> empty

    const BuildIdentity* first_build_identity() const {
        return build_identities.empty() ? nullptr : &build_identities.front();
    }

    /// The path (inside the IPSW) of the component in the first build
    /// identity. Manifests can list several identities (erase/update);
    /// Podium's one reference firmware only needs the first.
    std::optional<std::string> component_path(const std::string& component_name) const {
        const BuildIdentity* identity = first_build_identity();
        if (!identity) return std::nullopt;
        auto it = identity->manifest.find(component_name);
        if (it == identity->manifest.end()) return std::nullopt;
        return it->second.info.path;
    }

    std::optional<std::string> kernel_cache_path() const { return component_path("KernelCache"); }
    std::optional<std::string> root_filesystem_path() const { return component_path("OS"); }
    std::optional<std::string> device_tree_path() const { return component_path("DeviceTree"); }
};

/// Throws std::runtime_error with a technical description when a required
/// field is missing or has the wrong type (the caller wraps it in a
/// FirmwareParsingError.corruptPropertyList).
BuildManifestPlist parse_build_manifest(const std::vector<uint8_t>& bytes);

} // namespace firmware
} // namespace podium

#endif // PODIUM_FIRMWARE_PARSING_BUILD_MANIFEST_PLIST_H
