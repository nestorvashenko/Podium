#ifndef PODIUM_FIRMWARE_MODELS_FIRMWARE_COMPATIBILITY_H
#define PODIUM_FIRMWARE_MODELS_FIRMWARE_COMPATIBILITY_H

// was FirmwareCompatibility.swift

#include "firmware_metadata.h"

#include <string>

namespace podium {
namespace firmware {

/// Whether Podium can use a given firmware as an emulator target, and why.
enum class FirmwareCompatibility {
    Compatible,
    UnsupportedDevice,
    UnsupportedVersion,
};

bool is_compatible(FirmwareCompatibility compatibility);
const char* compatibility_summary(FirmwareCompatibility compatibility);

/// Swift Codable encodes the enum as its case name.
std::string compatibility_to_string(FirmwareCompatibility compatibility);
FirmwareCompatibility compatibility_from_string(const std::string& value);

platform::JsonValue compatibility_to_json(FirmwareCompatibility compatibility);
FirmwareCompatibility compatibility_from_json(const platform::JsonValue& json);

/// Decides compatibility for parsed firmware metadata.
///
/// Podium's initial supported target is intentionally exact: one device,
/// one iOS version, one build. This is a strict match against what has been
/// validated, not a general "does Podium probably work" heuristic.
struct FirmwareCompatibilityChecker {
    static FirmwareCompatibility evaluate(const FirmwareMetadata& metadata);
};

} // namespace firmware
} // namespace podium

#endif // PODIUM_FIRMWARE_MODELS_FIRMWARE_COMPATIBILITY_H
