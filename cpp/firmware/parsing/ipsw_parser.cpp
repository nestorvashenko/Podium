#include "ipsw_parser.h"

// was IPSWParser.swift

#include "build_manifest_plist.h"
#include "firmware_parsing_error.h"
#include "platform_paths.h"
#include "zip_reader.h"

#include <cstdint>
#include <memory>
#include <stdexcept>
#include <string>

namespace podium {
namespace firmware {

namespace {

[[noreturn]] void rethrow_zip_error(const platform::ZipError& error) {
    const std::string detail = error.what();
    if (detail.find("not supported") != std::string::npos ||
        detail.find("ZIP64") != std::string::npos)
        throw FirmwareParsingError::unsupported_zip_feature(detail);
    throw FirmwareParsingError::not_a_zip_archive();
}

} // namespace

ParsedFirmware IPSWParser::parse(const std::filesystem::path& file_url) {
    std::unique_ptr<platform::ZipArchiveReader> reader;
    try {
        reader.reset(new platform::ZipArchiveReader(file_url));
    } catch (const platform::ZipError& error) {
        rethrow_zip_error(error);
    }

    const platform::ZipEntry* manifest_entry =
        reader->entry_named(build_manifest_entry_name);
    if (!manifest_entry)
        throw FirmwareParsingError::missing_entry(build_manifest_entry_name);

    std::vector<uint8_t> manifest_bytes;
    try {
        manifest_bytes = reader->read(*manifest_entry);
    } catch (const platform::ZipError& error) {
        rethrow_zip_error(error);
    }

    BuildManifestPlist manifest;
    try {
        manifest = parse_build_manifest(manifest_bytes);
    } catch (const std::exception& error) {
        throw FirmwareParsingError::corrupt_property_list(build_manifest_entry_name, error);
    }

    if (!platform::file_exists(file_url))
        throw FirmwareParsingError::unreadable_file(
            std::runtime_error("file does not exist: " + file_url.string()));

    const uint64_t size = platform::file_size(file_url);
    if (size > static_cast<uint64_t>(INT64_MAX))
        throw FirmwareParsingError::unreadable_file(
            std::runtime_error("file size exceeds Int64 range"));

    FirmwareMetadata metadata;
    metadata.supported_device_identifiers = manifest.supported_product_types;
    metadata.product_version = manifest.product_version;
    metadata.build_version = manifest.product_build_version;
    metadata.file_size_bytes = static_cast<int64_t>(size);
    metadata.original_file_name = file_url.filename().string();
    metadata.kernel_cache_path = manifest.kernel_cache_path();
    metadata.device_tree_path = manifest.device_tree_path();

    ParsedFirmware parsed;
    parsed.metadata = std::move(metadata);
    parsed.compatibility = FirmwareCompatibilityChecker::evaluate(parsed.metadata);
    return parsed;
}

} // namespace firmware
} // namespace podium
