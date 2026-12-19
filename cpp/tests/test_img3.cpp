#include "img3_container.h"
#include <cassert>
#include <iostream>

using namespace podium::firmware;

static void append_reversed(std::vector<uint8_t>& out, const char* text) {
    for (int i = 3; i >= 0; --i) out.push_back(static_cast<uint8_t>(text[i]));
}

static void append_le32(std::vector<uint8_t>& out, uint32_t value) {
    out.push_back(static_cast<uint8_t>(value));
    out.push_back(static_cast<uint8_t>(value >> 8));
    out.push_back(static_cast<uint8_t>(value >> 16));
    out.push_back(static_cast<uint8_t>(value >> 24));
}

static void append_tag(std::vector<uint8_t>& out, const char* tag,
                       const std::vector<uint8_t>& payload, uint32_t declared) {
    append_reversed(out, tag);
    append_le32(out, static_cast<uint32_t>(12 + payload.size()));
    append_le32(out, declared);
    out.insert(out.end(), payload.begin(), payload.end());
}

static std::vector<uint8_t> make_img3(bool encrypted, uint32_t declared) {
    std::vector<uint8_t> tags;
    if (encrypted) append_tag(tags, "KBAG", std::vector<uint8_t>(), 0);
    const std::vector<uint8_t> payload(32, 0xCD);
    append_tag(tags, "DATA", payload, declared);
    std::vector<uint8_t> data;
    append_reversed(data, "Img3");
    append_le32(data, static_cast<uint32_t>(20 + tags.size()));
    append_le32(data, static_cast<uint32_t>(tags.size()));
    append_le32(data, static_cast<uint32_t>(tags.size()));
    append_reversed(data, "krnl");
    data.insert(data.end(), tags.begin(), tags.end());
    return data;
}

int main() {
    IMG3Container plain(make_img3(false, 28));
    assert(plain.identifier == "krnl");
    assert(!plain.is_encrypted && plain.payload.size() == 32);
    assert(plain.declared_data_length == 28);

    IMG3Container encrypted(make_img3(true, 32));
    assert(encrypted.is_encrypted);

    bool truncated = false;
    try { IMG3Container(std::vector<uint8_t>(10, 0)); }
    catch (const IMG3Error& error) { truncated = error.kind() == IMG3Error::Kind::Truncated; }
    assert(truncated);

    bool not_img3 = false;
    try { IMG3Container(std::vector<uint8_t>(20, 0)); }
    catch (const IMG3Error& error) { not_img3 = error.kind() == IMG3Error::Kind::NotIMG3; }
    assert(not_img3);

    std::vector<uint8_t> missing;
    append_reversed(missing, "Img3");
    append_le32(missing, 20); append_le32(missing, 0); append_le32(missing, 0);
    append_reversed(missing, "krnl");
    bool no_data_tag = false;
    try { const IMG3Container invalid(missing); (void)invalid; }
    catch (const IMG3Error& error) { no_data_tag = error.kind() == IMG3Error::Kind::MissingDataTag; }
    assert(no_data_tag);

    std::cout << "IMG3 tests passed.\n";
    return 0;
}
