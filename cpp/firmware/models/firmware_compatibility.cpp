#include "firmware_compatibility.h"

// was FirmwareCompatibility.swift

#include <algorithm>
#include <stdexcept>

namespace podium {
namespace firmware {

bool is_compatible(FirmwareCompatibility compatibility) {
    return compatibility == FirmwareCompatibility::Compatible;
}

const char* compatibility_summary(FirmwareCompatibility compatibility) {
    switch (compatibility) {
        case FirmwareCompatibility::Compatible:       return "Compatible";
        case FirmwareCompatibility::UnsupportedDevice: return "Unsupported device";
        case FirmwareCompatibility::UnsupportedVersion: return "Unsupported version";
    }
    return "Unknown";
}

std::string compatibility_to_string(FirmwareCompatibility compatibility) {
    switch (compatibility) {
        case FirmwareCompatibility::Compatible:       return "compatible";
        case FirmwareCompatibility::UnsupportedDevice: return "unsupportedDevice";
        case FirmwareCompatibility::UnsupportedVersion: return "unsupportedVersion";
    }
    return "unsupportedDevice";
}

FirmwareCompatibility compatibility_from_string(const std::string& value) {
    if (value == "compatible") return FirmwareCompatibility::Compatible;
    if (value == "unsupportedDevice") return FirmwareCompatibility::UnsupportedDevice;
    if (value == "unsupportedVersion") return FirmwareCompatibility::UnsupportedVersion;
    throw std::runtime_error("index.json: unknown compatibility value: " + value);
}

platform::JsonValue compatibility_to_json(FirmwareCompatibility compatibility) {
    return platform::JsonValue(compatibility_to_string(compatibility));
}

FirmwareCompatibility compatibility_from_json(const platform::JsonValue& json) {
    if (json.type() != platform::JsonValue::Type::String)
        throw std::runtime_error("index.json: invalid compatibility value");
    return compatibility_from_string(json.as_string());
}

FirmwareCompatibility FirmwareCompatibilityChecker::evaluate(const FirmwareMetadata& metadata) {
    const auto& supported = metadata.supported_device_identifiers;
    const auto it = std::find(supported.begin(), supported.end(),
                              ReferenceFirmware::device().identifier);
    if (it == supported.end()) return FirmwareCompatibility::UnsupportedDevice;

    if (metadata.product_version != ReferenceFirmware::product_version() ||
        metadata.build_version != ReferenceFirmware::build_version())
        return FirmwareCompatibility::UnsupportedVersion;

    return FirmwareCompatibility::Compatible;
}

} // namespace firmware
} // namespace podium
