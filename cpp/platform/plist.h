#ifndef PODIUM_PLATFORM_PLIST_H
#define PODIUM_PLATFORM_PLIST_H

#include <cstdint>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace podium {
namespace platform {

// A small property-list reader covering both XML and binary plists.  Only
// the value kinds Podium actually uses are represented; unknown objects are
// surfaced as Null rather than guessed at.
class PlistValue {
public:
    enum class Type { Null, Bool, Integer, Real, String, Data, Array, Dict };

    using Array = std::vector<PlistValue>;
    using Dict = std::map<std::string, PlistValue>;

    PlistValue();
    explicit PlistValue(bool value);
    explicit PlistValue(int64_t value);
    explicit PlistValue(double value);
    explicit PlistValue(std::string value);
    explicit PlistValue(std::vector<uint8_t> data);
    explicit PlistValue(Array value);
    explicit PlistValue(Dict value);

    Type type() const { return type_; }
    bool is_null() const { return type_ == Type::Null; }

    bool as_bool(bool fallback = false) const;
    int64_t as_int(int64_t fallback = 0) const;
    double as_double(double fallback = 0) const;
    const std::string& as_string(const std::string& fallback = "") const;
    const std::vector<uint8_t>& as_data() const;
    const Array& as_array() const;
    const Dict& as_dict() const;

    const PlistValue& operator[](const std::string& key) const;
    const PlistValue& at(size_t index) const;
    bool has(const std::string& key) const;

private:
    Type type_;
    bool bool_ = false;
    int64_t integer_ = 0;
    double real_ = 0;
    std::string string_;
    std::vector<uint8_t> data_;
    Array array_;
    Dict dict_;
};

class PlistParseError : public std::runtime_error {
public:
    explicit PlistParseError(const std::string& message) : std::runtime_error(message) {}
};

// Detects the format from the leading bytes ("<?xml" / "bplist00").
PlistValue parse_plist(const std::vector<uint8_t>& bytes);

} // namespace platform
} // namespace podium

#endif
