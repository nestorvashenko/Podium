#include "build_manifest_plist.h"
#include "file_hasher.h"
#include "firmware_compatibility.h"
#include "imported_firmware.h"
#include "json.h"

#include <cassert>
#include <chrono>
#include <iostream>
#include <string>
#include <vector>

using namespace podium;
using namespace podium::firmware;

namespace {

std::vector<uint8_t> bytes_of(const std::string& text) {
    return std::vector<uint8_t>(text.begin(), text.end());
}

void test_build_manifest_parsing() {
    const std::string xml =
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>"
        "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" "
        "\"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">"
        "<plist version=\"1.0\"><dict>"
        "<key>ProductVersion</key><string>6.1.6</string>"
        "<key>ProductBuildVersion</key><string>10B500</string>"
        "<key>SupportedProductTypes</key><array><string>iPod4,1</string></array>"
        "<key>BuildIdentities</key><array><dict>"
        "<key>Manifest</key><dict>"
        "<key>KernelCache</key><dict><key>Info</key><dict>"
        "<key>Path</key><string>kernelcache.release.n81</string>"
        "</dict></dict>"
        "<key>DeviceTree</key><dict><key>Info</key><dict>"
        "<key>Path</key><string>Firmware/all_flash/DeviceTree.n81ap.img3</string>"
        "</dict></dict>"
        "</dict></dict></array>"
        "</dict></plist>";

    const BuildManifestPlist manifest = parse_build_manifest(bytes_of(xml));
    assert(manifest.product_version == "6.1.6");
    assert(manifest.product_build_version == "10B500");
    assert(manifest.supported_product_types.size() == 1);
    assert(manifest.supported_product_types.front() == "iPod4,1");
    assert(manifest.build_identities.size() == 1);
    assert(manifest.kernel_cache_path() &&
           *manifest.kernel_cache_path() == "kernelcache.release.n81");
    assert(manifest.device_tree_path() &&
           *manifest.device_tree_path() == "Firmware/all_flash/DeviceTree.n81ap.img3");
    assert(!manifest.root_filesystem_path());

    // BuildIdentities is optional on some manifest shapes.
    const std::string minimal_xml =
        "<plist version=\"1.0\"><dict>"
        "<key>ProductVersion</key><string>6.1.6</string>"
        "<key>ProductBuildVersion</key><string>10B500</string>"
        "<key>SupportedProductTypes</key><array><string>iPod4,1</string></array>"
        "</dict></plist>";
    const BuildManifestPlist minimal = parse_build_manifest(bytes_of(minimal_xml));
    assert(minimal.build_identities.empty());
    assert(!minimal.kernel_cache_path());

    bool rejected = false;
    try {
        parse_build_manifest(bytes_of("<plist version=\"1.0\"><dict/></plist>"));
    } catch (const std::runtime_error&) {
        rejected = true;
    }
    assert(rejected);
}

void test_json_round_trip() {
    ImportedFirmware record;
    record.id = "3f5a1f80-9c3d-4f11-8b76-2e5b7f8a0d42";
    record.metadata.supported_device_identifiers = {"iPod4,1"};
    record.metadata.product_version = "6.1.6";
    record.metadata.build_version = "10B500";
    record.metadata.file_size_bytes = 888894104;
    record.metadata.original_file_name = "iPod4,1_6.1.6_10B500_Restore.ipsw";
    record.metadata.kernel_cache_path = "kernelcache.release.n81";
    record.compatibility = FirmwareCompatibility::Compatible;
    record.imported_at = std::chrono::system_clock::from_time_t(1392000000);
    record.stored_file_name = record.id + ".ipsw";
    record.is_active = true;

    const std::string text = record.to_json().dump();
    const ImportedFirmware decoded = ImportedFirmware::from_json(platform::parse_json(text));

    assert(decoded.id == record.id);
    assert(decoded.metadata == record.metadata);
    assert(decoded.compatibility == FirmwareCompatibility::Compatible);
    assert(decoded.stored_file_name == record.stored_file_name);
    assert(decoded.is_active);
    assert(iso8601_string(decoded.imported_at) == iso8601_string(record.imported_at));
    assert(decoded.display_name() == "iPod touch 4");
}

void test_sha256_known_bytes() {
    const std::string abc = "abc";
    const std::string digest = sha256_hex(reinterpret_cast<const uint8_t*>(abc.data()), abc.size());
    assert(digest ==
           "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    assert(sha1_hex(reinterpret_cast<const uint8_t*>(abc.data()), abc.size()) ==
           "a9993e364706816aba3e25717850c26c9cd0d89d");
}

} // namespace

int main() {
    test_build_manifest_parsing();
    test_json_round_trip();
    test_sha256_known_bytes();
    std::cout << "Firmware library tests passed.\n";
    return 0;
}
