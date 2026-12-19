#include "json.h"

#include <cmath>
#include <cstdlib>
#include <cstring>
#include <iomanip>
#include <sstream>

namespace podium {
namespace platform {

namespace {

const JsonValue& null_value() {
    static const JsonValue value;
    return value;
}

class Parser {
public:
    explicit Parser(const std::string& text) : text_(text) {}

    JsonValue parse() {
        skip_space();
        JsonValue value = parse_value();
        skip_space();
        if (pos_ != text_.size()) fail("trailing characters");
        return value;
    }

private:
    const std::string& text_;
    size_t pos_ = 0;

    [[noreturn]] void fail(const std::string& message) const {
        throw JsonParseError("JSON parse error at byte " + std::to_string(pos_) + ": " + message);
    }

    void skip_space() {
        while (pos_ < text_.size()) {
            char c = text_[pos_];
            if (c == ' ' || c == '\n' || c == '\r' || c == '\t') ++pos_;
            else break;
        }
    }

    char peek() const { return pos_ < text_.size() ? text_[pos_] : '\0'; }

    bool consume(char expected) {
        skip_space();
        if (peek() != expected) return false;
        ++pos_;
        return true;
    }

    JsonValue parse_value() {
        skip_space();
        char c = peek();
        switch (c) {
            case '{': return parse_object();
            case '[': return parse_array();
            case '"': return JsonValue(parse_string());
            case 't': expect_literal("true"); return JsonValue(true);
            case 'f': expect_literal("false"); return JsonValue(false);
            case 'n': expect_literal("null"); return JsonValue();
            default:
                if (c == '-' || (c >= '0' && c <= '9')) return parse_number();
                fail("unexpected character");
        }
    }

    void expect_literal(const char* literal) {
        size_t length = std::strlen(literal);
        if (text_.compare(pos_, length, literal) != 0) fail("invalid literal");
        pos_ += length;
    }

    std::string parse_string() {
        if (!consume('"')) fail("expected string");
        std::string result;
        while (pos_ < text_.size()) {
            char c = text_[pos_++];
            if (c == '"') return result;
            if (c != '\\') { result.push_back(c); continue; }
            if (pos_ >= text_.size()) fail("unterminated escape");
            char escape = text_[pos_++];
            switch (escape) {
                case '"': result.push_back('"'); break;
                case '\\': result.push_back('\\'); break;
                case '/': result.push_back('/'); break;
                case 'b': result.push_back('\b'); break;
                case 'f': result.push_back('\f'); break;
                case 'n': result.push_back('\n'); break;
                case 'r': result.push_back('\r'); break;
                case 't': result.push_back('\t'); break;
                case 'u': {
                    if (pos_ + 4 > text_.size()) fail("truncated unicode escape");
                    unsigned codepoint = 0;
                    for (int i = 0; i < 4; ++i) {
                        char digit = text_[pos_++];
                        codepoint <<= 4;
                        if (digit >= '0' && digit <= '9') codepoint += digit - '0';
                        else if (digit >= 'a' && digit <= 'f') codepoint += digit - 'a' + 10;
                        else if (digit >= 'A' && digit <= 'F') codepoint += digit - 'A' + 10;
                        else fail("invalid unicode escape");
                    }
                    // Encode as UTF-8 (surrogate pairs are not needed here).
                    if (codepoint < 0x80) result.push_back(static_cast<char>(codepoint));
                    else if (codepoint < 0x800) {
                        result.push_back(static_cast<char>(0xC0 | (codepoint >> 6)));
                        result.push_back(static_cast<char>(0x80 | (codepoint & 0x3F)));
                    } else {
                        result.push_back(static_cast<char>(0xE0 | (codepoint >> 12)));
                        result.push_back(static_cast<char>(0x80 | ((codepoint >> 6) & 0x3F)));
                        result.push_back(static_cast<char>(0x80 | (codepoint & 0x3F)));
                    }
                    break;
                }
                default: fail("invalid escape");
            }
        }
        fail("unterminated string");
    }

    JsonValue parse_number() {
        skip_space();
        size_t start = pos_;
        if (peek() == '-') ++pos_;
        while (pos_ < text_.size() && ((text_[pos_] >= '0' && text_[pos_] <= '9') ||
               text_[pos_] == '.' || text_[pos_] == 'e' || text_[pos_] == 'E' ||
               text_[pos_] == '+' || text_[pos_] == '-')) ++pos_;
        if (start == pos_) fail("invalid number");
        return JsonValue(std::strtod(text_.substr(start, pos_ - start).c_str(), nullptr));
    }

    JsonValue parse_array() {
        if (!consume('[')) fail("expected array");
        JsonValue::Array values;
        skip_space();
        if (consume(']')) return JsonValue(std::move(values));
        while (true) {
            values.push_back(parse_value());
            if (consume(']')) break;
            if (!consume(',')) fail("expected ',' or ']'");
        }
        return JsonValue(std::move(values));
    }

    JsonValue parse_object() {
        if (!consume('{')) fail("expected object");
        JsonValue::Object values;
        skip_space();
        if (consume('}')) return JsonValue(std::move(values));
        while (true) {
            skip_space();
            std::string key = parse_string();
            if (!consume(':')) fail("expected ':'");
            values[key] = parse_value();
            if (consume('}')) break;
            if (!consume(',')) fail("expected ',' or '}'");
        }
        return JsonValue(std::move(values));
    }
};

void dump_into(const JsonValue& value, std::ostream& out) {
    switch (value.type()) {
        case JsonValue::Type::Null: out << "null"; break;
        case JsonValue::Type::Bool: out << (value.as_bool() ? "true" : "false"); break;
        case JsonValue::Type::Number:
            out << std::setprecision(17) << value.as_double();
            break;
        case JsonValue::Type::String:
            out << '"';
            for (char c : value.as_string()) {
                if (c == '"' || c == '\\') out << '\\' << c;
                else if (c == '\n') out << "\\n";
                else out << c;
            }
            out << '"';
            break;
        case JsonValue::Type::Array: {
            out << '[';
            const auto& array = value.as_array();
            for (size_t i = 0; i < array.size(); ++i) {
                if (i) out << ',';
                dump_into(array[i], out);
            }
            out << ']';
            break;
        }
        case JsonValue::Type::Object: {
            out << '{';
            const auto& object = value.as_object();
            bool first = true;
            for (const auto& pair : object) {
                if (!first) out << ',';
                first = false;
                out << '"' << pair.first << "\":";
                dump_into(pair.second, out);
            }
            out << '}';
            break;
        }
    }
}

} // namespace

JsonValue::JsonValue() : type_(Type::Null) {}
JsonValue::JsonValue(bool value) : type_(Type::Bool), bool_(value) {}
JsonValue::JsonValue(double value) : type_(Type::Number), number_(value) {}
JsonValue::JsonValue(std::string value) : type_(Type::String), string_(std::move(value)) {}
JsonValue::JsonValue(Array value) : type_(Type::Array), array_(std::move(value)) {}
JsonValue::JsonValue(Object value) : type_(Type::Object), object_(std::move(value)) {}

bool JsonValue::as_bool(bool fallback) const { return type_ == Type::Bool ? bool_ : fallback; }
double JsonValue::as_double(double fallback) const { return type_ == Type::Number ? number_ : fallback; }
int64_t JsonValue::as_int(int64_t fallback) const {
    return type_ == Type::Number ? static_cast<int64_t>(number_) : fallback;
}
const std::string& JsonValue::as_string(const std::string& fallback) const {
    return type_ == Type::String ? string_ : fallback;
}
const JsonValue::Array& JsonValue::as_array() const { return array_; }
const JsonValue::Object& JsonValue::as_object() const { return object_; }
const JsonValue& JsonValue::operator[](const std::string& key) const {
    if (type_ != Type::Object) return null_value();
    auto it = object_.find(key);
    return it == object_.end() ? null_value() : it->second;
}
const JsonValue& JsonValue::at(size_t index) const {
    if (type_ == Type::Array && index < array_.size()) return array_[index];
    return null_value();
}
size_t JsonValue::size() const {
    switch (type_) {
        case Type::Array: return array_.size();
        case Type::Object: return object_.size();
        case Type::String: return string_.size();
        default: return 0;
    }
}
bool JsonValue::has(const std::string& key) const {
    return type_ == Type::Object && object_.find(key) != object_.end();
}
std::string JsonValue::dump() const {
    std::ostringstream out;
    dump_into(*this, out);
    return out.str();
}

JsonValue parse_json(const std::string& text) { return Parser(text).parse(); }

} // namespace platform
} // namespace podium
