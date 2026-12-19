#ifndef PODIUM_PLATFORM_JSON_H
#define PODIUM_PLATFORM_JSON_H

#include <cstdint>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace podium {
namespace platform {

// A deliberately small JSON reader, sufficient for the ipsw.me API.  Keeps
// the project dependency-free (no third-party JSON vendor tree).
class JsonValue {
public:
    enum class Type { Null, Bool, Number, String, Array, Object };

    using Array = std::vector<JsonValue>;
    using Object = std::map<std::string, JsonValue>;

    JsonValue();
    explicit JsonValue(bool value);
    explicit JsonValue(double value);
    explicit JsonValue(std::string value);
    explicit JsonValue(Array value);
    explicit JsonValue(Object value);

    Type type() const { return type_; }
    bool is_null() const { return type_ == Type::Null; }

    bool as_bool(bool fallback = false) const;
    double as_double(double fallback = 0) const;
    int64_t as_int(int64_t fallback = 0) const;
    const std::string& as_string(const std::string& fallback = "") const;
    const Array& as_array() const;
    const Object& as_object() const;

    // Object/array access. Missing keys return a shared null value.
    const JsonValue& operator[](const std::string& key) const;
    const JsonValue& at(size_t index) const;
    size_t size() const;
    bool has(const std::string& key) const;

    std::string dump() const;

private:
    Type type_;
    bool bool_ = false;
    double number_ = 0;
    std::string string_;
    Array array_;
    Object object_;
};

class JsonParseError : public std::runtime_error {
public:
    explicit JsonParseError(const std::string& message) : std::runtime_error(message) {}
};

JsonValue parse_json(const std::string& text);

} // namespace platform
} // namespace podium

#endif
