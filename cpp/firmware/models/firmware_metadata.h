#ifndef PODIUM_FIRMWARE_MODELS_FIRMWARE_METADATA_H
#define PODIUM_FIRMWARE_MODELS_FIRMWARE_METADATA_H

// was FirmwareMetadata.swift

#include "json.h"
#include "podium_shared.h"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace podium {
namespace firmware {

/// Firmware facts read directly out of an IPSW's BuildManifest.plist,
/// independent of whether Podium considers the firmware compatible.
///
/// Swift's optional strings are represented with std::optional: an absent
/// kernel/device-tree declaration is nullopt, not an empty path.
struct FirmwareMetadata {
    std::vector<std::string> supported_device_identifiers;
    std::string product_version;           // e.g. "6.1.6"
    std::string build_version;             // e.g. "10B500"
    int64_t file_size_bytes = 0;           // size of the original IPSW on disk
    std::string original_file_name;        // display only
    std::optional<std::string> kernel_cache_path;
    std::optional<std::string> device_tree_path;

    bool operator==(const FirmwareMetadata& other) const {
        return supported_device_identifiers == other.supported_device_identifiers
            && product_version == other.product_version
            && build_version == other.build_version
            && file_size_bytes == other.file_size_bytes
            && original_file_name == other.original_file_name
            && kernel_cache_path == other.kernel_cache_path
            && device_tree_path == other.device_tree_path;
    }
    bool operator!=(const FirmwareMetadata& other) const { return !(*this == other); }

    /// The primary device this firmware targets — the first supported
    /// identifier, or nullopt when the manifest listed none.
    std::optional<std::string> primary_device_identifier() const {
        if (supported_device_identifiers.empty()) return std::nullopt;
        return supported_device_identifiers.front();
    }

    const SupportedDevice* primary_device() const {
        auto identifier = primary_device_identifier();
        if (!identifier) return nullptr;
        return DeviceCatalog::device_for_identifier(*identifier);
    }

    // Codable (Swift) equivalents. Keys match the Swift property names so
    // index.json stays compatible with records written by the Swift app.
    platform::JsonValue to_json() const {
        platform::JsonValue::Array identifiers;
        identifiers.reserve(supported_device_identifiers.size());
        for (const auto& identifier : supported_device_identifiers)
            identifiers.push_back(platform::JsonValue(identifier));

        platform::JsonValue::Object object;
        object["supportedDeviceIdentifiers"] = platform::JsonValue(std::move(identifiers));
        object["productVersion"] = platform::JsonValue(product_version);
        object["buildVersion"] = platform::JsonValue(build_version);
        // platform::JsonValue stores numbers as double and dump() prints them
        // with default precision, which would round multi-hundred-MB sizes.
        // Persist exact byte counts as decimal strings; numeric values (as
        // written by the Swift app) are still accepted by from_json().
        object["fileSizeBytes"] = platform::JsonValue(std::to_string(file_size_bytes));
        object["originalFileName"] = platform::JsonValue(original_file_name);
        object["kernelCachePath"] = optional_to_json(kernel_cache_path);
        object["deviceTreePath"] = optional_to_json(device_tree_path);
        return platform::JsonValue(std::move(object));
    }

    static FirmwareMetadata from_json(const platform::JsonValue& json) {
        FirmwareMetadata metadata;
        const auto& identifiers = json["supportedDeviceIdentifiers"];
        if (identifiers.type() != platform::JsonValue::Type::Array)
            throw std::runtime_error("index.json: invalid supportedDeviceIdentifiers");
        for (size_t i = 0; i < identifiers.size(); ++i) {
            if (identifiers.at(i).type() != platform::JsonValue::Type::String)
                throw std::runtime_error("index.json: invalid device identifier");
            metadata.supported_device_identifiers.push_back(identifiers.at(i).as_string());
        }
        metadata.product_version = require_string(json, "productVersion");
        metadata.build_version = require_string(json, "buildVersion");
        const auto& size = json["fileSizeBytes"];
        if (size.type() == platform::JsonValue::Type::Number) {
            metadata.file_size_bytes = size.as_int();
        } else if (size.type() == platform::JsonValue::Type::String) {
            metadata.file_size_bytes = std::stoll(size.as_string());
        } else {
            throw std::runtime_error("index.json: invalid fileSizeBytes");
        }
        metadata.original_file_name = require_string(json, "originalFileName");
        metadata.kernel_cache_path = optional_from_json(json, "kernelCachePath");
        metadata.device_tree_path = optional_from_json(json, "deviceTreePath");
        return metadata;
    }

private:
    static platform::JsonValue optional_to_json(const std::optional<std::string>& value) {
        if (!value) return platform::JsonValue();
        return platform::JsonValue(*value);
    }

    static std::string require_string(const platform::JsonValue& json, const char* key) {
        const auto& value = json[key];
        if (value.type() != platform::JsonValue::Type::String)
            throw std::runtime_error(std::string("index.json: missing or invalid ") + key);
        return value.as_string();
    }

    static std::optional<std::string> optional_from_json(const platform::JsonValue& json,
                                                         const char* key) {
        const auto& value = json[key];
        if (value.is_null()) return std::nullopt;
        if (value.type() != platform::JsonValue::Type::String)
            throw std::runtime_error(std::string("index.json: invalid ") + key);
        return value.as_string();
    }
};

} // namespace firmware
} // namespace podium

#endif // PODIUM_FIRMWARE_MODELS_FIRMWARE_METADATA_H
