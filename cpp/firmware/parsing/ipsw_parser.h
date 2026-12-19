#ifndef PODIUM_FIRMWARE_PARSING_IPSW_PARSER_H
#define PODIUM_FIRMWARE_PARSING_IPSW_PARSER_H

// was IPSWParser.swift

#include "firmware_compatibility.h"
#include "firmware_metadata.h"

#include <filesystem>
#include <string>

namespace podium {
namespace firmware {

/// The result of successfully parsing an IPSW: what it is, plus whether
/// Podium currently supports it.
struct ParsedFirmware {
    FirmwareMetadata metadata;
    FirmwareCompatibility compatibility = FirmwareCompatibility::UnsupportedDevice;
};

/// Reads an IPSW file and determines what firmware it contains by inspecting
/// the actual ZIP central directory and BuildManifest.plist, never the file
/// name.
struct IPSWParser {
    static constexpr const char* build_manifest_entry_name = "BuildManifest.plist";

    static ParsedFirmware parse(const std::filesystem::path& file_url);
};

} // namespace firmware
} // namespace podium

#endif // PODIUM_FIRMWARE_PARSING_IPSW_PARSER_H
