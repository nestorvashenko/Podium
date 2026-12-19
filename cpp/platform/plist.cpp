#include "plist.h"

#include <algorithm>
#include <cctype>
#include <cstring>

namespace podium {
namespace platform {

namespace {

const PlistValue& null_value() {
    static const PlistValue value;
    return value;
}

// ---------------------------------------------------------------------------
// XML plist
// ---------------------------------------------------------------------------

std::string xml_unescape(const std::string& text) {
    std::string out;
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] != '&') { out.push_back(text[i]); continue; }
        size_t end = text.find(';', i);
        if (end == std::string::npos) { out.push_back(text[i]); continue; }
        std::string entity = text.substr(i + 1, end - i - 1);
        if (entity == "amp") out.push_back('&');
        else if (entity == "lt") out.push_back('<');
        else if (entity == "gt") out.push_back('>');
        else if (entity == "quot") out.push_back('"');
        else if (entity == "apos") out.push_back('\'');
        else if (!entity.empty() && entity[0] == '#') {
            unsigned codepoint = 0;
            if (entity.size() > 2 && (entity[1] == 'x' || entity[1] == 'X')) {
                codepoint = static_cast<unsigned>(std::strtoul(entity.c_str() + 2, nullptr, 16));
            } else {
                codepoint = static_cast<unsigned>(std::strtoul(entity.c_str() + 1, nullptr, 10));
            }
            if (codepoint < 0x80) out.push_back(static_cast<char>(codepoint));
            else if (codepoint < 0x800) {
                out.push_back(static_cast<char>(0xC0 | (codepoint >> 6)));
                out.push_back(static_cast<char>(0x80 | (codepoint & 0x3F)));
            } else {
                out.push_back(static_cast<char>(0xE0 | (codepoint >> 12)));
                out.push_back(static_cast<char>(0x80 | ((codepoint >> 6) & 0x3F)));
                out.push_back(static_cast<char>(0x80 | (codepoint & 0x3F)));
            }
        } else {
            out.append("&").append(entity).append(";");
        }
        i = end;
    }
    return out;
}

std::vector<uint8_t> base64_decode(const std::string& text) {
    static const std::string alphabet =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::vector<uint8_t> out;
    uint32_t buffer = 0;
    int bits = 0;
    for (char c : text) {
        if (std::isspace(static_cast<unsigned char>(c))) continue;
        if (c == '=') break;
        size_t value = alphabet.find(c);
        if (value == std::string::npos) continue;
        buffer = (buffer << 6) | static_cast<uint32_t>(value);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out.push_back(static_cast<uint8_t>((buffer >> bits) & 0xFF));
        }
    }
    return out;
}

class XmlPlistParser {
public:
    explicit XmlPlistParser(const std::string& text) : text_(text) {}

    PlistValue parse() {
        skip_misc();
        auto tag = read_open_tag();
        if (tag.first == "plist") {
            PlistValue value = parse_value();
            if (!tag.second) skip_close_tag("plist");
            return value;
        }
        // A bare <dict>/<array> root is accepted too (useful for snippets).
        pending_tag_ = tag;
        has_pending_tag_ = true;
        return parse_value();
    }

private:
    const std::string& text_;
    size_t pos_ = 0;
    std::pair<std::string, bool> pending_tag_;
    bool has_pending_tag_ = false;

    std::string parse_error(const std::string& what) const {
        return "XML plist error at byte " + std::to_string(pos_) + ": " + what;
    }

    void skip_misc() {
        while (pos_ < text_.size()) {
            if (std::isspace(static_cast<unsigned char>(text_[pos_]))) { ++pos_; continue; }
            if (text_.compare(pos_, 2, "<?") == 0) { skip_until("?>"); pos_ += 2; continue; }
            if (text_.compare(pos_, 4, "<!--") == 0) { skip_until("-->"); pos_ += 3; continue; }
            if (text_.compare(pos_, 9, "<!DOCTYPE") == 0) { skip_until(">"); ++pos_; continue; }
            break;
        }
    }

    void skip_until(const std::string& marker) {
        size_t end = text_.find(marker, pos_);
        pos_ = end == std::string::npos ? text_.size() : end;
    }

    // Reads the next open tag; returns its name and whether it is self-closing.
    std::pair<std::string, bool> read_open_tag() {
        skip_misc();
        if (pos_ >= text_.size() || text_[pos_] != '<') throw PlistParseError(parse_error("expected tag"));
        size_t end = text_.find('>', pos_);
        if (end == std::string::npos) throw PlistParseError(parse_error("unterminated tag"));
        std::string tag = text_.substr(pos_ + 1, end - pos_ - 1);
        pos_ = end + 1;
        bool self_closing = false;
        if (!tag.empty() && tag.back() == '/') { tag.pop_back(); self_closing = true; }
        size_t space = tag.find(' ');
        if (space != std::string::npos) tag.resize(space);
        return {tag, self_closing};
    }

    void skip_close_tag(const std::string& name) {
        skip_misc();
        std::string expected = "</" + name + ">";
        if (text_.compare(pos_, expected.size(), expected) != 0)
            throw PlistParseError(parse_error("expected closing tag " + expected));
        pos_ += expected.size();
    }

    std::string read_text_until_close(const std::string& name) {
        std::string close = "</" + name + ">";
        size_t end = text_.find(close, pos_);
        if (end == std::string::npos) throw PlistParseError(parse_error("unterminated " + name));
        std::string result = text_.substr(pos_, end - pos_);
        pos_ = end + close.size();
        return result;
    }

    PlistValue parse_value() {
        std::pair<std::string, bool> tag;
        if (has_pending_tag_) {
            tag = pending_tag_;
            has_pending_tag_ = false;
        } else {
            tag = read_open_tag();
        }
        const std::string& name = tag.first;
        if (name == "dict" || name == "array") {
            PlistValue::Dict dict;
            PlistValue::Array array;
            if (!tag.second) {
                while (true) {
                    skip_misc();
                    if (text_.compare(pos_, 2, "</") == 0) break;
                    if (name == "dict") {
                        auto key_tag = read_open_tag();
                        if (key_tag.first != "key") throw PlistParseError(parse_error("expected key"));
                        std::string key = xml_unescape(read_text_until_close("key"));
                        dict[key] = parse_value();
                    } else {
                        array.push_back(parse_value());
                    }
                }
                skip_close_tag(name);
            }
            return name == "dict" ? PlistValue(std::move(dict)) : PlistValue(std::move(array));
        }
        if (name == "true") return PlistValue(true);
        if (name == "false") return PlistValue(false);
        std::string body = tag.second ? std::string() : xml_unescape(read_text_until_close(name));
        if (name == "string") return PlistValue(body);
        if (name == "integer") return PlistValue(static_cast<int64_t>(std::strtoll(body.c_str(), nullptr, 0)));
        if (name == "real") return PlistValue(std::strtod(body.c_str(), nullptr));
        if (name == "data") return PlistValue(base64_decode(body));
        if (name == "date") return PlistValue(body);
        throw PlistParseError(parse_error("unsupported tag <" + name + ">"));
    }
};

// ---------------------------------------------------------------------------
// Binary plist
// ---------------------------------------------------------------------------

class BinaryPlistParser {
public:
    explicit BinaryPlistParser(const std::vector<uint8_t>& bytes) : bytes_(bytes) {}

    PlistValue parse() {
        if (bytes_.size() < 40) throw PlistParseError("binary plist too short");
        if (std::memcmp(bytes_.data(), "bplist00", 8) != 0) throw PlistParseError("bad binary plist header");
        const uint8_t* trailer = bytes_.data() + bytes_.size() - 32;
        offset_int_size_ = trailer[6];
        object_ref_size_ = trailer[7];
        object_count_ = read_be(trailer + 8, 8);
        top_object_ = read_be(trailer + 16, 8);
        offset_table_ = read_be(trailer + 24, 8);
        if (offset_int_size_ == 0 || object_ref_size_ == 0 || object_count_ == 0 ||
            offset_table_ > bytes_.size() || top_object_ >= object_count_)
            throw PlistParseError("invalid binary plist trailer");
        cache_.resize(object_count_);
        return object_at(top_object_);
    }

private:
    const std::vector<uint8_t>& bytes_;
    size_t offset_int_size_ = 1, object_ref_size_ = 1, object_count_ = 0, top_object_ = 0, offset_table_ = 0;
    std::vector<std::unique_ptr<PlistValue>> cache_;

    uint64_t read_be(const uint8_t* p, size_t length) const {
        uint64_t value = 0;
        for (size_t i = 0; i < length; ++i) value = (value << 8) | p[i];
        return value;
    }

    uint64_t offset_for(size_t index) const {
        return read_be(bytes_.data() + offset_table_ + index * offset_int_size_, offset_int_size_);
    }

    uint64_t length_after_marker(uint8_t marker, size_t& pos) const {
        uint64_t length = marker & 0x0F;
        if (length == 0x0F) {
            uint8_t length_marker = bytes_[pos++];
            if ((length_marker & 0xF0) != 0x10) throw PlistParseError("invalid length object");
            size_t bytes_count = static_cast<size_t>(1) << (length_marker & 0x0F);
            length = read_be(bytes_.data() + pos, bytes_count);
            pos += bytes_count;
        }
        return length;
    }

    uint64_t reference_at(size_t& pos) const {
        uint64_t value = read_be(bytes_.data() + pos, object_ref_size_);
        pos += object_ref_size_;
        return value;
    }

    PlistValue object_at(size_t index) {
        if (index >= object_count_) throw PlistParseError("binary plist object index out of range");
        if (cache_[index]) return *cache_[index];
        size_t offset = static_cast<size_t>(offset_for(index));
        if (offset >= bytes_.size()) throw PlistParseError("binary plist offset out of range");
        uint8_t marker = bytes_[offset++];
        uint8_t kind = marker >> 4;
        PlistValue value;
        switch (kind) {
            case 0x0:
                if ((marker & 0x0F) == 0x08) value = PlistValue(false);
                else if ((marker & 0x0F) == 0x09) value = PlistValue(true);
                break;
            case 0x1: {
                size_t width = static_cast<size_t>(1) << (marker & 0x0F);
                uint64_t raw = read_be(bytes_.data() + offset, width);
                int64_t signed_value = static_cast<int64_t>(raw);
                if (width < 8 && (raw & (1ull << (width * 8 - 1))))
                    signed_value = static_cast<int64_t>(raw) - (1ll << (width * 8));
                value = PlistValue(signed_value);
                break;
            }
            case 0x2: {
                size_t width = static_cast<size_t>(1) << (marker & 0x0F);
                if (width == 4) {
                    uint32_t bits = static_cast<uint32_t>(read_be(bytes_.data() + offset, 4));
                    float f;
                    std::memcpy(&f, &bits, 4);
                    value = PlistValue(static_cast<double>(f));
                } else {
                    uint64_t bits = read_be(bytes_.data() + offset, 8);
                    double d;
                    std::memcpy(&d, &bits, 8);
                    value = PlistValue(d);
                }
                break;
            }
            case 0x3: {
                uint64_t bits = read_be(bytes_.data() + offset, 8);
                value = PlistValue(static_cast<int64_t>(bits));
                break;
            }
            case 0x4:
            case 0x5:
            case 0x6: {
                uint64_t length = length_after_marker(marker, offset);
                if (length > bytes_.size()) throw PlistParseError("invalid plist string length");
                if (kind == 0x4) {
                    value = PlistValue(std::vector<uint8_t>(bytes_.begin() + offset,
                                                             bytes_.begin() + offset + length));
                } else if (kind == 0x5) {
                    value = PlistValue(std::string(reinterpret_cast<const char*>(bytes_.data() + offset), length));
                } else {
                    std::string utf8;
                    for (uint64_t i = 0; i + 1 < length; i += 2) {
                        uint16_t code = static_cast<uint16_t>(read_be(bytes_.data() + offset + i, 2));
                        if (code < 0x80) utf8.push_back(static_cast<char>(code));
                        else if (code < 0x800) {
                            utf8.push_back(static_cast<char>(0xC0 | (code >> 6)));
                            utf8.push_back(static_cast<char>(0x80 | (code & 0x3F)));
                        } else {
                            utf8.push_back(static_cast<char>(0xE0 | (code >> 12)));
                            utf8.push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3F)));
                            utf8.push_back(static_cast<char>(0x80 | (code & 0x3F)));
                        }
                    }
                    value = PlistValue(std::move(utf8));
                }
                break;
            }
            case 0xA: {
                uint64_t count = length_after_marker(marker, offset);
                PlistValue::Array array;
                for (uint64_t i = 0; i < count; ++i) array.push_back(object_at(static_cast<size_t>(reference_at(offset))));
                value = PlistValue(std::move(array));
                break;
            }
            case 0xD: {
                uint64_t count = length_after_marker(marker, offset);
                std::vector<uint64_t> keys(count), values(count);
                for (uint64_t i = 0; i < count; ++i) keys[i] = reference_at(offset);
                for (uint64_t i = 0; i < count; ++i) values[i] = reference_at(offset);
                PlistValue::Dict dict;
                for (uint64_t i = 0; i < count; ++i) {
                    dict[object_at(static_cast<size_t>(keys[i])).as_string()] =
                        object_at(static_cast<size_t>(values[i]));
                }
                value = PlistValue(std::move(dict));
                break;
            }
            default:
                throw PlistParseError("unsupported binary plist object kind");
        }
        cache_[index].reset(new PlistValue(std::move(value)));
        return *cache_[index];
    }
};

} // namespace

PlistValue::PlistValue() : type_(Type::Null) {}
PlistValue::PlistValue(bool value) : type_(Type::Bool), bool_(value) {}
PlistValue::PlistValue(int64_t value) : type_(Type::Integer), integer_(value) {}
PlistValue::PlistValue(double value) : type_(Type::Real), real_(value) {}
PlistValue::PlistValue(std::string value) : type_(Type::String), string_(std::move(value)) {}
PlistValue::PlistValue(std::vector<uint8_t> data) : type_(Type::Data), data_(std::move(data)) {}
PlistValue::PlistValue(Array value) : type_(Type::Array), array_(std::move(value)) {}
PlistValue::PlistValue(Dict value) : type_(Type::Dict), dict_(std::move(value)) {}

bool PlistValue::as_bool(bool fallback) const { return type_ == Type::Bool ? bool_ : fallback; }
int64_t PlistValue::as_int(int64_t fallback) const { return type_ == Type::Integer ? integer_ : fallback; }
double PlistValue::as_double(double fallback) const {
    if (type_ == Type::Real) return real_;
    if (type_ == Type::Integer) return static_cast<double>(integer_);
    return fallback;
}
const std::string& PlistValue::as_string(const std::string& fallback) const {
    return type_ == Type::String ? string_ : fallback;
}
const std::vector<uint8_t>& PlistValue::as_data() const { return data_; }
const PlistValue::Array& PlistValue::as_array() const { return array_; }
const PlistValue::Dict& PlistValue::as_dict() const { return dict_; }
const PlistValue& PlistValue::operator[](const std::string& key) const {
    if (type_ != Type::Dict) return null_value();
    auto it = dict_.find(key);
    return it == dict_.end() ? null_value() : it->second;
}
const PlistValue& PlistValue::at(size_t index) const {
    return (type_ == Type::Array && index < array_.size()) ? array_[index] : null_value();
}
bool PlistValue::has(const std::string& key) const {
    return type_ == Type::Dict && dict_.find(key) != dict_.end();
}

PlistValue parse_plist(const std::vector<uint8_t>& bytes) {
    if (bytes.size() >= 8 && std::memcmp(bytes.data(), "bplist00", 8) == 0)
        return BinaryPlistParser(bytes).parse();
    std::string text(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    return XmlPlistParser(text).parse();
}

} // namespace platform
} // namespace podium
