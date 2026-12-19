// was DeviceTreeExtractor.swift
#include "device_tree_extractor.h"

#include "firmware_decryption.h"
#include "img3_container.h"
#include "plist.h"
#include "podium_shared.h"
#include "reference_firmware_keys.h"
#include "zip_reader.h"

#include <algorithm>
#include <memory>
#include <utility>

namespace podium {
namespace firmware {
namespace {

const char* const kDeviceTreeUserMessage =
    "Podium couldn't extract the device tree from this firmware.";

FriendlyError no_path_declared() {
    return FriendlyError(kDeviceTreeUserMessage,
                         "BuildManifest.plist didn't declare a DeviceTree path.");
}

FriendlyError entry_not_found(const std::string& path) {
    return FriendlyError(kDeviceTreeUserMessage,
                         "IPSW does not contain \"" + path + "\".");
}

FriendlyError unknown_key() {
    return FriendlyError("Podium doesn't have a decryption key for this firmware's device tree.",
                         "Encrypted device tree outside Podium's one known reference firmware.");
}

FriendlyError wrapped(const std::string& detail) {
    return FriendlyError(kDeviceTreeUserMessage, detail);
}

bool read_manifest(const std::filesystem::path& ipsw, platform::PlistValue& out) {
    platform::ZipArchiveReader zip(ipsw);
    const platform::ZipEntry* entry = zip.entry_named("BuildManifest.plist");
    if (!entry) return false;
    try {
        out = platform::parse_plist(zip.read(*entry));
    } catch (const std::exception&) {
        return false;
    }
    return true;
}

std::string declared_path(const platform::PlistValue& manifest) {
    const platform::PlistValue& identity = manifest["BuildIdentities"].at(0);
    return identity["Manifest"]["DeviceTree"]["Info"]["Path"].as_string();
}

bool is_reference_firmware(const platform::PlistValue& manifest) {
    bool supported_device = false;
    const platform::PlistValue::Array& devices = manifest["SupportedProductTypes"].as_array();
    for (size_t i = 0; i < devices.size(); ++i) {
        if (devices[i].as_string() == ReferenceFirmware::device().identifier) {
            supported_device = true;
            break;
        }
    }
    return supported_device &&
           manifest["ProductVersion"].as_string() == ReferenceFirmware::product_version() &&
           manifest["ProductBuildVersion"].as_string() == ReferenceFirmware::build_version();
}

/// Swift's `prefix(Int(container.declaredDataLength))` clamps to the buffer.
std::vector<uint8_t> trim_to_declared_length(std::vector<uint8_t> bytes, uint32_t length) {
    bytes.resize(std::min<size_t>(bytes.size(), static_cast<size_t>(length)));
    return bytes;
}

} // namespace

std::vector<uint8_t> DeviceTreeExtractor::extract(const std::filesystem::path& ipsw) {
    platform::PlistValue manifest;
    if (!read_manifest(ipsw, manifest)) throw no_path_declared();
    const std::string path = declared_path(manifest);
    if (path.empty()) throw no_path_declared();
    return extract(ipsw, path, is_reference_firmware(manifest));
}

std::vector<uint8_t> DeviceTreeExtractor::extract(const std::filesystem::path& ipsw,
                                                  const std::string& entry_name,
                                                  bool is_compatible) {
    std::vector<uint8_t> raw;
    try {
        platform::ZipArchiveReader zip(ipsw);
        const platform::ZipEntry* entry = zip.entry_named(entry_name);
        if (!entry) throw entry_not_found(entry_name);
        raw = zip.read(*entry);
    } catch (const FriendlyError&) {
        throw;
    } catch (const std::exception& e) {
        throw wrapped(e.what());
    }

    std::unique_ptr<IMG3Container> container;
    try {
        container.reset(new IMG3Container(raw));
    } catch (const std::exception& e) {
        throw wrapped(e.what()); // underlying containerParsingFailed
    }

    if (!container->is_encrypted) {
        return trim_to_declared_length(container->payload, container->declared_data_length);
    }
    if (!is_compatible) throw unknown_key();

    const ComponentKey& keys = ReferenceFirmwareKeys::device_tree();
    std::vector<uint8_t> decrypted = aes256_cbc_decrypt(container->payload, keys.key, keys.iv);
    // Device trees aren't compressed, so no decompressor stops at the real
    // end: trim the AES block padding using the container's declared length.
    return trim_to_declared_length(std::move(decrypted), container->declared_data_length);
}

} // namespace firmware
} // namespace podium
