#ifndef PODIUM_FIRMWARE_MODELS_IMPORTED_FIRMWARE_H
#define PODIUM_FIRMWARE_MODELS_IMPORTED_FIRMWARE_H

// was ImportedFirmware.swift

#include "firmware_compatibility.h"
#include "firmware_metadata.h"
#include "json.h"

#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <iomanip>
#include <random>
#include <sstream>
#include <stdexcept>
#include <string>

namespace podium {
namespace firmware {

/// RFC 4122 version-4 UUID, lowercase with dashes (Swift UUID().uuidString).
inline std::string make_uuid() {
    std::random_device device;
    std::mt19937_64 engine(device());
    std::uniform_int_distribution<uint64_t> distribution;
    uint8_t bytes[16];
    for (int i = 0; i < 2; ++i) {
        const uint64_t value = distribution(engine);
        for (int j = 0; j < 8; ++j) bytes[i * 8 + j] = static_cast<uint8_t>(value >> (j * 8));
    }
    bytes[6] = static_cast<uint8_t>((bytes[6] & 0x0F) | 0x40); // version 4
    bytes[8] = static_cast<uint8_t>((bytes[8] & 0x3F) | 0x80); // variant 10

    char buffer[37];
    std::snprintf(buffer, sizeof(buffer),
                  "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x",
                  bytes[0], bytes[1], bytes[2], bytes[3], bytes[4], bytes[5],
                  bytes[6], bytes[7], bytes[8], bytes[9], bytes[10], bytes[11],
                  bytes[12], bytes[13], bytes[14], bytes[15]);
    return buffer;
}

/// Swift's JSONEncoder/JSONDecoder with .iso8601 dates.
inline std::string iso8601_string(std::chrono::system_clock::time_point time_point) {
    std::time_t seconds = std::chrono::system_clock::to_time_t(time_point);
    std::tm utc{};
#ifdef _WIN32
    gmtime_s(&utc, &seconds);
#else
    gmtime_r(&seconds, &utc);
#endif
    char buffer[32];
    std::strftime(buffer, sizeof(buffer), "%Y-%m-%dT%H:%M:%SZ", &utc);
    return buffer;
}

inline std::chrono::system_clock::time_point time_point_from_iso8601(const std::string& text) {
    std::tm calendar{};
    std::istringstream stream(text);
    stream >> std::get_time(&calendar, "%Y-%m-%dT%H:%M:%S");
    if (stream.fail()) throw std::runtime_error("index.json: invalid importedAt date");

    // Swift may write fractional seconds; keep them for exact round-trips.
    long long microseconds = 0;
    std::string tail;
    std::getline(stream, tail);
    if (!tail.empty() && tail.front() == '.') {
        int multiplier = 100000;
        for (size_t i = 1; i < tail.size() && multiplier > 0; ++i) {
            if (!std::isdigit(static_cast<unsigned char>(tail[i]))) break;
            microseconds += (tail[i] - '0') * multiplier;
            multiplier /= 10;
        }
    }

    // The parsed fields describe UTC, but mktime() interprets them as local
    // time. Compensate with the local offset at that instant (time_t itself
    // is always UTC seconds since the epoch).
    std::time_t as_local = std::mktime(&calendar);
    std::time_t as_utc = as_local;
    std::tm* utc_fields = std::gmtime(&as_local);
    if (utc_fields) {
        std::tm copy = *utc_fields;
        std::time_t reinterpreted = std::mktime(&copy);
        as_utc = as_local - (reinterpreted - as_local);
    }
    return std::chrono::system_clock::from_time_t(as_utc)
         + std::chrono::microseconds(microseconds);
}

/// A firmware image Podium has imported into its own storage, plus the
/// bookkeeping needed to manage it.
struct ImportedFirmware {
    std::string id;                                  // UUID string
    FirmwareMetadata metadata;
    FirmwareCompatibility compatibility = FirmwareCompatibility::UnsupportedDevice;
    std::chrono::system_clock::time_point imported_at{};
    std::string stored_file_name;                    // "<uuid>.ipsw"
    bool is_active = false;

    std::string display_name() const {
        if (const SupportedDevice* device = metadata.primary_device()) return device->short_name;
        auto identifier = metadata.primary_device_identifier();
        return identifier ? *identifier : std::string("Unknown device");
    }

    platform::JsonValue to_json() const {
        platform::JsonValue::Object object;
        object["id"] = platform::JsonValue(id);
        object["metadata"] = metadata.to_json();
        object["compatibility"] = compatibility_to_json(compatibility);
        object["importedAt"] = platform::JsonValue(iso8601_string(imported_at));
        object["storedFileName"] = platform::JsonValue(stored_file_name);
        object["isActive"] = platform::JsonValue(is_active);
        return platform::JsonValue(std::move(object));
    }

    static ImportedFirmware from_json(const platform::JsonValue& json) {
        ImportedFirmware record;
        if (json["id"].type() != platform::JsonValue::Type::String ||
            json["metadata"].type() != platform::JsonValue::Type::Object ||
            json["importedAt"].type() != platform::JsonValue::Type::String ||
            json["storedFileName"].type() != platform::JsonValue::Type::String ||
            json["isActive"].type() != platform::JsonValue::Type::Bool)
            throw std::runtime_error("index.json: invalid firmware record");

        record.id = json["id"].as_string();
        record.metadata = FirmwareMetadata::from_json(json["metadata"]);
        record.compatibility = compatibility_from_json(json["compatibility"]);
        record.imported_at = time_point_from_iso8601(json["importedAt"].as_string());
        record.stored_file_name = json["storedFileName"].as_string();
        record.is_active = json["isActive"].as_bool();
        return record;
    }
};

} // namespace firmware
} // namespace podium

#endif // PODIUM_FIRMWARE_MODELS_IMPORTED_FIRMWARE_H
