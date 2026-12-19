// was KernelcacheExtractor.swift
#include "kernelcache_extractor.h"

#include <memory>

#include "apple_lzss.h"
#include "firmware_decryption.h"
#include "img3_container.h"
#include "plist.h"
#include "podium_shared.h"
#include "reference_firmware_keys.h"
#include "zip_reader.h"

namespace podium {
namespace firmware {
namespace {

const char* const kKernelcacheUserMessage =
    "Podium couldn't extract the kernel from this firmware.";

FriendlyError no_path_declared() {
    return FriendlyError(kKernelcacheUserMessage,
                         "BuildManifest.plist didn't declare a KernelCache path.");
}

FriendlyError entry_not_found(const std::string& path) {
    return FriendlyError(kKernelcacheUserMessage,
                         "IPSW does not contain \"" + path + "\".");
}

FriendlyError unknown_key() {
    return FriendlyError("Podium doesn't have a decryption key for this firmware's kernel.",
                         "Encrypted kernelcache outside Podium's one known reference firmware.");
}

FriendlyError wrapped(const std::string& detail) {
    return FriendlyError(kKernelcacheUserMessage, detail);
}

/// Reads the subset of BuildManifest.plist the Swift importer relies on.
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
    return identity["Manifest"]["KernelCache"]["Info"]["Path"].as_string();
}

/// Mirrors FirmwareCompatibilityChecker.evaluate: the exact device and
/// version validated for Podium's single reference firmware.
bool is_reference_firmware(const platform::PlistValue& manifest) {
    bool supported_device = false;
    for (size_t i = 0; i < manifest["SupportedProductTypes"].as_array().size(); ++i) {
        if (manifest["SupportedProductTypes"].as_array()[i].as_string() ==
            ReferenceFirmware::device().identifier) {
            supported_device = true;
            break;
        }
    }
    return supported_device &&
           manifest["ProductVersion"].as_string() == ReferenceFirmware::product_version() &&
           manifest["ProductBuildVersion"].as_string() == ReferenceFirmware::build_version();
}

} // namespace

std::vector<uint8_t> KernelcacheExtractor::extract(const std::filesystem::path& ipsw) {
    platform::PlistValue manifest;
    if (!read_manifest(ipsw, manifest)) throw no_path_declared();
    const std::string path = declared_path(manifest);
    if (path.empty()) throw no_path_declared();
    return extract(ipsw, path, is_reference_firmware(manifest));
}

std::vector<uint8_t> KernelcacheExtractor::extract(const std::filesystem::path& ipsw,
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

    std::vector<uint8_t> payload = container->payload;
    if (container->is_encrypted) {
        if (!is_compatible) throw unknown_key();
        const ComponentKey& keys = ReferenceFirmwareKeys::kernelcache();
        payload = aes256_cbc_decrypt(payload, keys.key, keys.iv);
    }

    try {
        return apple_lzss_decompress(payload);
    } catch (const std::exception& e) {
        throw wrapped(e.what()); // underlying decompressionFailed
    }
}

} // namespace firmware
} // namespace podium
