#ifndef PODIUM_SHARED_H
#define PODIUM_SHARED_H

#include <cstdint>
#include <cstddef>
#include <string>
#include <vector>
#include <array>
#include <unordered_map>
#include <unordered_set>
#include <functional>
#include <memory>
#include <stdexcept>
#include <cstdio>

namespace podium {

//=============================================================================
// HexEncoding  (was HexEncoding.swift)
//=============================================================================

/// Two lowercase hex digits, zero-padded (0x05 -> "05").
inline std::string hex_string(uint8_t value) {
    static const char digits[] = "0123456789abcdef";
    std::string out(2, '0');
    out[0] = digits[(value >> 4) & 0xF];
    out[1] = digits[value & 0xF];
    return out;
}

/// Hex-encode a byte range as lowercase hex.
inline std::string hex_encoded_string(const uint8_t* data, size_t length) {
    std::string out;
    out.reserve(length * 2);
    for (size_t i = 0; i < length; ++i) {
        out += hex_string(data[i]);
    }
    return out;
}

/// 8 uppercase hex digits, zero-padded.
inline std::string hex_string8(uint32_t value) {
    std::array<uint8_t, 4> bytes = {
        static_cast<uint8_t>((value >> 24) & 0xFF),
        static_cast<uint8_t>((value >> 16) & 0xFF),
        static_cast<uint8_t>((value >> 8)  & 0xFF),
        static_cast<uint8_t>( value        & 0xFF),
    };
    std::string out = hex_encoded_string(bytes.data(), bytes.size());
    for (char& c : out) {
        if (c >= 'a' && c <= 'f') c = static_cast<char>(c - 'a' + 'A');
    }
    return out;
}

//=============================================================================
// DataByteReading  (was DataByteReading.swift)
//=============================================================================

/// A mutable byte buffer with little/big-endian readers/writers.
class ByteBuffer {
public:
    ByteBuffer() = default;
    explicit ByteBuffer(std::vector<uint8_t> data) : data_(std::move(data)) {}

    const uint8_t* data() const { return data_.data(); }
    uint8_t* mutable_data() { return data_.data(); }
    size_t size() const { return data_.size(); }

    uint8_t operator[](size_t i) const { return data_[i]; }
    uint8_t& operator[](size_t i) { return data_[i]; }

    void push_back(uint8_t b) { data_.push_back(b); }
    void resize(size_t n) { data_.resize(n); }
    void reserve(size_t n) { data_.reserve(n); }

    /// Read a 16-bit little-endian value at `offset`.
    uint16_t read_uint16_le(size_t offset) const {
        return static_cast<uint16_t>(data_[offset])
             | (static_cast<uint16_t>(data_[offset + 1]) << 8);
    }

    /// Read a 32-bit little-endian value at `offset`.
    uint32_t read_uint32_le(size_t offset) const {
        return static_cast<uint32_t>(data_[offset])
             | (static_cast<uint32_t>(data_[offset + 1]) << 8)
             | (static_cast<uint32_t>(data_[offset + 2]) << 16)
             | (static_cast<uint32_t>(data_[offset + 3]) << 24);
    }

    /// Write a 32-bit little-endian value at `offset`, growing the buffer
    /// if needed (mirrors Swift Data's mutable-index behaviour).
    void write_uint32_le(uint32_t value, size_t offset) {
        if (data_.size() < offset + 4) data_.resize(offset + 4, 0);
        data_[offset]     = static_cast<uint8_t>( value        & 0xFF);
        data_[offset + 1] = static_cast<uint8_t>((value >> 8)  & 0xFF);
        data_[offset + 2] = static_cast<uint8_t>((value >> 16) & 0xFF);
        data_[offset + 3] = static_cast<uint8_t>((value >> 24) & 0xFF);
    }

    /// Read a 32-bit big-endian value at `offset`.
    uint32_t read_uint32_be(size_t offset) const {
        return (static_cast<uint32_t>(data_[offset]) << 24)
             | (static_cast<uint32_t>(data_[offset + 1]) << 16)
             | (static_cast<uint32_t>(data_[offset + 2]) << 8)
             | static_cast<uint32_t>(data_[offset + 3]);
    }

    /// Read a fixed-width ASCII tag and reverse byte order.
    /// IMG3 stores every tag reversed on disk ("Img3" -> bytes read as "3gmI").
    std::string read_reversed_ascii_tag(size_t offset, size_t length) const {
        std::string out;
        out.reserve(length);
        for (size_t i = 0; i < length; ++i) {
            out.push_back(static_cast<char>(data_[offset + length - 1 - i]));
        }
        return out;
    }

    /// Decode a lowercase/uppercase hex string into bytes.
    /// Throws std::invalid_argument on malformed input (odd length or
    /// non-hex characters).
    static ByteBuffer from_hex(const std::string& hex);

    const std::vector<uint8_t>& vec() const { return data_; }

private:
    std::vector<uint8_t> data_;
};

//=============================================================================
// UInt32 bit helpers  (was UInt32+Bits.swift)
//=============================================================================

/// Extracts bits [high:low] (inclusive), right-aligned.
inline uint32_t bit_field(uint32_t value, int high, int low) {
    int width = high - low + 1;
    uint32_t mask = (width >= 32) ? 0xFFFFFFFFu : ((1u << width) - 1u);
    return (value >> low) & mask;
}

inline bool bit(uint32_t value, int index) {
    return ((value >> index) & 1u) != 0u;
}

//=============================================================================
// Logging  (was Logging.swift)
//=============================================================================

enum class LogCategory {
    Firmware,
    Emulator,
    UI,
};

/// Callback receiving log lines. Set via set_log_callback().
using LogCallback = std::function<void(LogCategory, const std::string&)>;

void set_log_callback(LogCallback cb);
void log_message(LogCategory category, const std::string& message);

//=============================================================================
// AppearanceOption  (was AppearanceOption.swift)
//=============================================================================

enum class AppearanceOption {
    System,
    Light,
    Dark,
};

inline const char* appearance_label(AppearanceOption o) {
    switch (o) {
        case AppearanceOption::System: return "System";
        case AppearanceOption::Light:  return "Light";
        case AppearanceOption::Dark:   return "Dark";
    }
    return "System";
}

inline AppearanceOption appearance_from_label(const std::string& label) {
    if (label == "Light") return AppearanceOption::Light;
    if (label == "Dark") return AppearanceOption::Dark;
    return AppearanceOption::System;
}

//=============================================================================
// SupportedDevice + DeviceCatalog  (was SupportedDevice.swift)
//=============================================================================

struct SupportedDevice {
    std::string identifier;      // e.g. "iPod4,1"
    std::string marketing_name;  // e.g. "iPod touch (4th generation)"
    std::string short_name;      // e.g. "iPod touch 4"

    bool operator==(const SupportedDevice& other) const {
        return identifier == other.identifier;
    }
    bool operator!=(const SupportedDevice& other) const {
        return !(*this == other);
    }
};

class DeviceCatalog {
public:
    static const SupportedDevice& ipod_touch_4();

    static std::vector<SupportedDevice> all();

    static const SupportedDevice* device_for_identifier(const std::string& identifier);
};

//=============================================================================
// ReferenceFirmware  (was SupportedDevice.swift)
//=============================================================================

struct ReferenceFirmware {
    static const SupportedDevice& device();
    static const std::string& product_version();  // "6.1.6"
    static const std::string& build_version();    // "10B500"
};

//=============================================================================
// FriendlyError  (was PodiumError.swift)
//=============================================================================

/// An error with a user-facing message plus optional technical detail.
class FriendlyError : public std::runtime_error {
public:
    FriendlyError(const std::string& user_message,
                  const std::string& developer_detail = "");
    const std::string& user_message() const { return user_message_; }
    const std::string& developer_detail() const { return developer_detail_; }

private:
    std::string user_message_;
    std::string developer_detail_;
};

//=============================================================================
// ByteCountFormatting  (was ByteCountFormatting.swift)
//=============================================================================

/// Human-readable file size, e.g. "742 MB".
std::string formatted_byte_count(int64_t bytes);

//=============================================================================
// AppStorageKeys  (was AppStorageKeys.swift)
//=============================================================================

namespace app_storage_keys {
extern const char* appearance;
extern const char* confirm_before_deleting_firmware;
extern const char* show_developer_settings;
extern const char* show_frame_rate;
}

} // namespace podium

#endif // PODIUM_SHARED_H
