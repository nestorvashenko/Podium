// was ReferenceFirmwareKeys.swift
#include "reference_firmware_keys.h"

#include "podium_shared.h"

namespace podium {
namespace firmware {

const char* const kKernelcacheKeyHex =
    "9ad44a5686bfb9604cf9a519fd6b6ad3e443184d00052fc2291d442363f94863";
const char* const kKernelcacheIVHex = "d8ab4ff8b9e5c9af89b7c77842eb80bb";

const char* const kDeviceTreeKeyHex =
    "fd12079909ae24b2f8140720854608d12c066def4dc07b66f142259d2970426c";
const char* const kDeviceTreeIVHex = "830c518baddc2e82ad27de186a56e451";

const char* const kRootFilesystemKeyHex =
    "7fc7156c452e9c6d05983c5286c2ffd51a305c4bd61a7a5161a567b3b5ef88e1ff786ee9";

ReferenceFirmwareKeys::KeyStrings ReferenceFirmwareKeys::kernelcache_hex() {
    return KeyStrings(kKernelcacheKeyHex, kKernelcacheIVHex);
}

ReferenceFirmwareKeys::KeyStrings ReferenceFirmwareKeys::device_tree_hex() {
    return KeyStrings(kDeviceTreeKeyHex, kDeviceTreeIVHex);
}

const ComponentKey& ReferenceFirmwareKeys::kernelcache() {
    static const ComponentKey key = {
        ByteBuffer::from_hex(kKernelcacheKeyHex).vec(),
        ByteBuffer::from_hex(kKernelcacheIVHex).vec(),
    };
    return key;
}

const ComponentKey& ReferenceFirmwareKeys::device_tree() {
    static const ComponentKey key = {
        ByteBuffer::from_hex(kDeviceTreeKeyHex).vec(),
        ByteBuffer::from_hex(kDeviceTreeIVHex).vec(),
    };
    return key;
}

const std::vector<uint8_t>& ReferenceFirmwareKeys::root_filesystem() {
    static const std::vector<uint8_t> key = ByteBuffer::from_hex(kRootFilesystemKeyHex).vec();
    return key;
}

} // namespace firmware
} // namespace podium
