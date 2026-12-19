#include "img3_container.h"

namespace podium { namespace firmware {
namespace {
const size_t kHeaderSize = 20;
const size_t kTagHeaderSize = 12;

uint32_t read_le32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

std::string reversed_tag(const uint8_t* p, size_t size) {
    std::string value;
    value.reserve(size);
    while (size > 0) value.push_back(static_cast<char>(p[--size]));
    return value;
}
}

IMG3Error::IMG3Error(Kind kind)
    : std::runtime_error(kind == Kind::NotIMG3 ? "File does not start with IMG3 magic." :
                         kind == Kind::Truncated ? "File is shorter than a valid IMG3 header." :
                         "IMG3 container has no DATA tag."), kind_(kind) {}

IMG3Container::IMG3Container(const std::vector<uint8_t>& data)
    : is_encrypted(false), declared_data_length(0) {
    if (data.size() < kHeaderSize) throw IMG3Error(IMG3Error::Kind::Truncated);
    if (reversed_tag(&data[0], 4) != "Img3") throw IMG3Error(IMG3Error::Kind::NotIMG3);
    identifier = reversed_tag(&data[16], 4);

    bool found_data = false;
    size_t offset = kHeaderSize;
    while (offset <= data.size() && data.size() - offset >= kTagHeaderSize) {
        const std::string tag = reversed_tag(&data[offset], 4);
        const uint32_t total = read_le32(&data[offset + 4]);
        if (total < kTagHeaderSize || static_cast<size_t>(total) > data.size() - offset) break;
        if (tag == "KBAG") {
            is_encrypted = true;
        } else if (tag == "DATA") {
            declared_data_length = read_le32(&data[offset + 8]);
            const size_t payload_start = offset + kTagHeaderSize;
            const size_t payload_length = static_cast<size_t>(total) - kTagHeaderSize;
            payload.assign(data.begin() + payload_start, data.begin() + payload_start + payload_length);
            found_data = true;
        }
        offset += total;
    }
    if (!found_data) throw IMG3Error(IMG3Error::Kind::MissingDataTag);
}

} }
