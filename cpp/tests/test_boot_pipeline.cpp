// was KernelcachePatcher.swift + ReferenceFirmwareKeys.swift (assert-based port checks)
#include "guest_accommodations.h"
#include "kernelcache_patcher.h"
#include "podium_shared.h"
#include "reference_firmware_keys.h"

#include <cassert>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>

using podium::firmware::ComponentKey;
using podium::firmware::KernelcachePatcher;
using podium::firmware::ReferenceFirmwareKeys;
using podium::hex_encoded_string;

static std::vector<uint8_t> to_bytes(const std::string& text) {
    return std::vector<uint8_t>(text.begin(), text.end());
}

static std::string to_string(const std::vector<uint8_t>& bytes) {
    return std::string(bytes.begin(), bytes.end());
}

static void test_reference_key_constants() {
    assert(std::strlen(podium::firmware::kKernelcacheKeyHex) == 64);
    assert(std::strlen(podium::firmware::kKernelcacheIVHex) == 32);
    assert(std::strlen(podium::firmware::kDeviceTreeKeyHex) == 64);
    assert(std::strlen(podium::firmware::kDeviceTreeIVHex) == 32);
    // 16-byte AES key + 20-byte HMAC-SHA1 key = 36 bytes.
    assert(std::strlen(podium::firmware::kRootFilesystemKeyHex) == 72);
    assert(std::string(podium::firmware::kKernelcacheKeyHex) ==
           "9ad44a5686bfb9604cf9a519fd6b6ad3e443184d00052fc2291d442363f94863");
    assert(std::string(podium::firmware::kKernelcacheIVHex) ==
           "d8ab4ff8b9e5c9af89b7c77842eb80bb");
    assert(std::string(podium::firmware::kDeviceTreeKeyHex) ==
           "fd12079909ae24b2f8140720854608d12c066def4dc07b66f142259d2970426c");
    assert(std::string(podium::firmware::kDeviceTreeIVHex) ==
           "830c518baddc2e82ad27de186a56e451");

    const ReferenceFirmwareKeys::KeyStrings kernel_hex = ReferenceFirmwareKeys::kernelcache_hex();
    assert(std::string(kernel_hex.first) == podium::firmware::kKernelcacheKeyHex);
    assert(std::string(kernel_hex.second) == podium::firmware::kKernelcacheIVHex);
    const ReferenceFirmwareKeys::KeyStrings tree_hex = ReferenceFirmwareKeys::device_tree_hex();
    assert(std::string(tree_hex.first) == podium::firmware::kDeviceTreeKeyHex);
    assert(std::string(tree_hex.second) == podium::firmware::kDeviceTreeIVHex);

    const ComponentKey& kernel = ReferenceFirmwareKeys::kernelcache();
    assert(kernel.key.size() == 32 && kernel.iv.size() == 16);
    assert(hex_encoded_string(kernel.key.data(), kernel.key.size()) == kernel_hex.first);
    assert(hex_encoded_string(kernel.iv.data(), kernel.iv.size()) == kernel_hex.second);
    assert(&ReferenceFirmwareKeys::kernelcache() == &kernel); // accessors are cached

    const ComponentKey& tree = ReferenceFirmwareKeys::device_tree();
    assert(tree.key.size() == 32 && tree.iv.size() == 16);
    assert(hex_encoded_string(tree.key.data(), tree.key.size()) == tree_hex.first);
    assert(hex_encoded_string(tree.iv.data(), tree.iv.size()) == tree_hex.second);

    const std::vector<uint8_t>& root = ReferenceFirmwareKeys::root_filesystem();
    assert(root.size() == 36);
    assert(hex_encoded_string(root.data(), root.size()) ==
           std::string(podium::firmware::kRootFilesystemKeyHex));
}

static void test_backlight_patch() {
    const std::string old_key = KernelcachePatcher::backlight_matching_key();
    const std::string new_key = KernelcachePatcher::no_backlight_search_key();
    assert(old_key.size() == new_key.size());
    assert(old_key != new_key);

    const std::string personality = KernelcachePatcher::backlight_personality();
    const std::string needle = personality + old_key;
    const std::string replacement = personality + new_key;
    assert(needle.find("__PRELINK_INFO") == std::string::npos); // the plist lives in that segment
    assert(needle.find("<key>AppleCLCD-8930X</key>") != std::string::npos);

    std::vector<uint8_t> macho = to_bytes("header" + needle + "tail" + needle);
    const size_t original_size = macho.size();
    KernelcachePatcher::skip_backlight_search(macho);
    assert(macho.size() == original_size);
    const std::string patched = to_string(macho);
    assert(patched == "header" + replacement + "tail" + needle); // only the first match
    assert(patched.find(new_key) != std::string::npos);

    // A kernel without the personality is left byte-for-byte alone.
    std::vector<uint8_t> untouched = to_bytes("<key>OtherKext</key><key>BacklightMatching</key>");
    const std::vector<uint8_t> copy = untouched;
    KernelcachePatcher::skip_backlight_search(untouched);
    assert(untouched == copy);
}

static void test_guest_accommodations_classification() {
    using podium::emulator::GuestAccommodations;
    assert(GuestAccommodations::is_fcntl_set_protection_class(92, 64));
    assert(!GuestAccommodations::is_fcntl_set_protection_class(92, 3));
    assert(!GuestAccommodations::is_fcntl_set_protection_class(91, 64));
}

int main() {
    test_reference_key_constants();
    test_backlight_patch();
    test_guest_accommodations_classification();
    std::cout << "boot pipeline tests passed\n";
    return 0;
}
