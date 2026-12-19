// was the PropertyListSerialization(binary) calls in RootFilesystemBuilder.swift
#include "binary_plist.h"

#include <algorithm>
#include <cstring>
#include <memory>
#include <unordered_map>

namespace podium {
namespace firmware {

namespace {

using platform::PlistValue;

size_t integer_width(uint64_t value) {
    if (value <= 0xFFull) return 1;
    if (value <= 0xFFFFull) return 2;
    if (value <= 0xFFFFFFFFull) return 4;
    return 8;
}

void append_be(std::vector<uint8_t>& out, uint64_t value, size_t width) {
    for (size_t i = 0; i < width; ++i)
        out.push_back(static_cast<uint8_t>(value >> (8 * (width - 1 - i))));
}

/// Writes a data/string/array/dict marker. A length that doesn't fit in the
/// nibble is stored as an integer *inline* after the 0x?F marker, as bplist
/// requires (it is not a separate object with its own offset-table entry).
void length_marker(uint8_t kind, uint64_t length, std::vector<uint8_t>& object) {
    if (length < 15) {
        object.push_back(static_cast<uint8_t>(kind | length));
        return;
    }
    object.push_back(static_cast<uint8_t>(kind | 0x0F));
    const size_t width = integer_width(length);
    object.push_back(static_cast<uint8_t>(0x10 | (width == 1 ? 0 : width == 2 ? 1 : width == 4 ? 2 : 3)));
    append_be(object, length, width);
}

class Encoder {
public:
    std::vector<uint8_t> encode(const PlistValue& root) {
        const uint64_t top = add(root);
        const size_t count = objects_.size();

        // Four-byte references for every object: the width must be fixed
        // before the first array/dict is encoded, and these plists are small.
        const size_t ref_width = 4;

        std::vector<uint8_t> out;
        out.insert(out.end(), {'b', 'p', 'l', 'i', 's', 't', '0', '0'});
        std::vector<uint64_t> offsets(count);
        for (size_t i = 0; i < count; ++i) {
            offsets[i] = out.size();
            out.insert(out.end(), objects_[i].begin(), objects_[i].end());
        }
        const uint64_t offset_table = out.size();

        size_t offset_width = 1;
        if (offset_table + count > 0xFFull) offset_width = 2;
        if (offset_table + count > 0xFFFFull) offset_width = 4;
        if (offset_table + count > 0xFFFFFFFFull) offset_width = 8;
        for (uint64_t offset : offsets) append_be(out, offset, offset_width);

        // 32-byte trailer: 5 unused, sortVersion, offsetIntSize,
        // objectRefSize, objectCount, topObject, offsetTableOffset.
        out.insert(out.end(), 6, 0);
        out.push_back(static_cast<uint8_t>(offset_width));
        out.push_back(static_cast<uint8_t>(ref_width));
        append_be(out, count, 8);
        append_be(out, top, 8);
        append_be(out, offset_table, 8);
        return out;
    }

private:
    std::vector<std::vector<uint8_t>> objects_;
    std::unordered_map<const PlistValue*, uint64_t> refs_;
    /// Dictionary keys are synthesized while encoding; keep them alive until
    /// encoding finishes so the pointer-keyed cache stays valid.
    std::vector<std::unique_ptr<PlistValue>> owned_;

    uint64_t add(const PlistValue& value) {
        auto found = refs_.find(&value);
        if (found != refs_.end()) return found->second;
        const uint64_t index = objects_.size();
        refs_[&value] = index;
        objects_.emplace_back();
        objects_[index] = encode_object(value);
        return index;
    }

    void add_ref(std::vector<uint8_t>& object, const PlistValue& value) {
        const uint64_t index = add(value);
        const size_t width = ref_width();
        append_be(object, index, width);
    }

    static constexpr size_t ref_width() { return 4; }

    std::vector<uint8_t> encode_object(const PlistValue& value) {
        std::vector<uint8_t> out;
        switch (value.type()) {
            case PlistValue::Type::Null:
                out.push_back(0x00);
                break;
            case PlistValue::Type::Bool:
                out.push_back(value.as_bool() ? 0x09 : 0x08);
                break;
            case PlistValue::Type::Integer: {
                const int64_t number = value.as_int();
                if (number >= 0) {
                    const uint64_t magnitude = static_cast<uint64_t>(number);
                    const size_t width = integer_width(magnitude);
                    out.push_back(static_cast<uint8_t>(0x10 | (width == 1 ? 0 : width == 2 ? 1 : width == 4 ? 2 : 3)));
                    append_be(out, magnitude, width);
                } else {
                    out.push_back(0x13);
                    append_be(out, static_cast<uint64_t>(number), 8);
                }
                break;
            }
            case PlistValue::Type::Real: {
                out.push_back(0x23);
                uint64_t bits = 0;
                const double number = value.as_double();
                std::memcpy(&bits, &number, sizeof(bits));
                append_be(out, bits, 8);
                break;
            }
            case PlistValue::Type::Data: {
                const auto& data = value.as_data();
                length_marker(0x40, data.size(), out);
                out.insert(out.end(), data.begin(), data.end());
                break;
            }
            case PlistValue::Type::String: {
                const std::string& text = value.as_string();
                bool ascii = true;
                for (unsigned char c : text) {
                    if (c >= 0x80) { ascii = false; break; }
                }
                if (ascii) {
                    length_marker(0x50, text.size(), out);
                    out.insert(out.end(), text.begin(), text.end());
                } else {
                    std::vector<uint16_t> units;
                    for (size_t i = 0; i < text.size();) {
                        const unsigned char c = static_cast<unsigned char>(text[i]);
                        uint32_t code = c;
                        size_t width = 1;
                        if (c >= 0xF0 && i + 3 < text.size()) {
                            code = ((c & 0x07u) << 18) |
                                   ((static_cast<unsigned char>(text[i + 1]) & 0x3Fu) << 12) |
                                   ((static_cast<unsigned char>(text[i + 2]) & 0x3Fu) << 6) |
                                   (static_cast<unsigned char>(text[i + 3]) & 0x3Fu);
                            width = 4;
                        } else if (c >= 0xE0 && i + 2 < text.size()) {
                            code = ((c & 0x0Fu) << 12) |
                                   ((static_cast<unsigned char>(text[i + 1]) & 0x3Fu) << 6) |
                                   (static_cast<unsigned char>(text[i + 2]) & 0x3Fu);
                            width = 3;
                        } else if (c >= 0xC0 && i + 1 < text.size()) {
                            code = ((c & 0x1Fu) << 6) | (static_cast<unsigned char>(text[i + 1]) & 0x3Fu);
                            width = 2;
                        }
                        i += width;
                        if (code < 0x10000) {
                            units.push_back(static_cast<uint16_t>(code));
                        } else {
                            code -= 0x10000;
                            units.push_back(static_cast<uint16_t>(0xD800 + (code >> 10)));
                            units.push_back(static_cast<uint16_t>(0xDC00 + (code & 0x3FF)));
                        }
                    }
                    length_marker(0x60, units.size(), out);
                    for (uint16_t unit : units) append_be(out, unit, 2);
                }
                break;
            }
            case PlistValue::Type::Array: {
                const auto& array = value.as_array();
                length_marker(0xA0, array.size(), out);
                for (const auto& item : array) add_ref(out, item);
                break;
            }
            case PlistValue::Type::Dict: {
                const auto& dict = value.as_dict();
                length_marker(0xD0, dict.size(), out);
                for (const auto& entry : dict) add_ref(out, *owned_.emplace_back(new PlistValue(entry.first)));
                for (const auto& entry : dict) add_ref(out, entry.second);
                break;
            }
        }
        return out;
    }
};

}  // namespace

std::vector<uint8_t> write_binary_plist(const PlistValue& value) {
    return Encoder().encode(value);
}

}  // namespace firmware
}  // namespace podium
