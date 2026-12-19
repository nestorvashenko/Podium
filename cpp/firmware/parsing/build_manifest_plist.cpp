#include "build_manifest_plist.h"

// was BuildManifestPlist.swift

#include <stdexcept>

namespace podium {
namespace firmware {

namespace {

std::string require_string(const platform::PlistValue& value, const char* key) {
    if (!value.has(key) || value[key].type() != platform::PlistValue::Type::String)
        throw std::runtime_error(std::string("BuildManifest.plist: missing or invalid ") + key);
    return value[key].as_string();
}

std::vector<std::string> require_string_array(const platform::PlistValue& value, const char* key) {
    if (!value.has(key) || value[key].type() != platform::PlistValue::Type::Array)
        throw std::runtime_error(std::string("BuildManifest.plist: missing or invalid ") + key);

    std::vector<std::string> result;
    const auto& array = value[key].as_array();
    result.reserve(array.size());
    for (const auto& item : array) {
        if (item.type() != platform::PlistValue::Type::String)
            throw std::runtime_error(std::string("BuildManifest.plist: invalid entry in ") + key);
        result.push_back(item.as_string());
    }
    return result;
}

BuildManifestPlist::BuildIdentity decode_identity(const platform::PlistValue& value) {
    BuildManifestPlist::BuildIdentity identity;
    const auto& manifest = value["Manifest"];
    if (manifest.type() != platform::PlistValue::Type::Dict)
        throw std::runtime_error("BuildManifest.plist: BuildIdentities entry has no Manifest dictionary");

    for (const auto& component : manifest.as_dict()) {
        const auto& info = component.second["Info"];
        if (info.type() != platform::PlistValue::Type::Dict ||
            !info.has("Path") || info["Path"].type() != platform::PlistValue::Type::String)
            throw std::runtime_error("BuildManifest.plist: component " + component.first +
                                     " has no Info/Path");
        BuildManifestPlist::ManifestComponent decoded;
        decoded.info.path = info["Path"].as_string();
        identity.manifest[component.first] = std::move(decoded);
    }
    return identity;
}

} // namespace

BuildManifestPlist parse_build_manifest(const std::vector<uint8_t>& bytes) {
    // Real manifests are wrapped in <plist>...</plist>, which the shared XML
    // reader does not treat as a value tag. Strip just that outer wrapper
    // (binary plists are unaffected) before handing the bytes over.
    std::string xml;
    if (!bytes.empty())
        xml.assign(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    const size_t open = xml.find("<plist");
    if (open != std::string::npos) {
        const size_t open_end = xml.find('>', open);
        if (open_end == std::string::npos)
            throw std::runtime_error("BuildManifest.plist: truncated <plist> tag");
        xml.erase(open, open_end - open + 1);
        const size_t close = xml.rfind("</plist>");
        if (close != std::string::npos) xml.erase(close, std::string("</plist>").size());
    }

    const std::vector<uint8_t> payload(xml.begin(), xml.end());
    const platform::PlistValue root = platform::parse_plist(payload);
    if (root.type() != platform::PlistValue::Type::Dict)
        throw std::runtime_error("BuildManifest.plist: root is not a dictionary");

    BuildManifestPlist manifest;
    manifest.product_version = require_string(root, "ProductVersion");
    manifest.product_build_version = require_string(root, "ProductBuildVersion");
    manifest.supported_product_types = require_string_array(root, "SupportedProductTypes");

    // Optional: absent entirely on some manifest shapes Podium has seen.
    if (root.has("BuildIdentities")) {
        const auto& identities = root["BuildIdentities"];
        if (identities.type() != platform::PlistValue::Type::Array)
            throw std::runtime_error("BuildManifest.plist: invalid BuildIdentities");
        manifest.build_identities.reserve(identities.as_array().size());
        for (const auto& identity : identities.as_array())
            manifest.build_identities.push_back(decode_identity(identity));
    }
    return manifest;
}

} // namespace firmware
} // namespace podium
