#include "podium_shared.h"
#include <cassert>
#include <iostream>
#include <cstring>

using namespace podium;

int main() {
    // --- HexEncoding ---
    assert(hex_string(0x05) == "05");
    assert(hex_string(0x0A) == "0a");
    assert(hex_string(0xFF) == "ff");

    uint8_t bytes[] = { 0xDE, 0xAD, 0xBE, 0xEF };
    assert(hex_encoded_string(bytes, 4) == "deadbeef");

    assert(hex_string8(0x12345678) == "12345678");
    assert(hex_string8(0x000000AB) == "000000AB");

    // --- DataByteReading / ByteBuffer ---
    ByteBuffer buf;
    buf.write_uint32_le(0x12345678, 0);
    assert(buf.read_uint32_le(0) == 0x12345678u);

    uint8_t raw[] = { 0x78, 0x56, 0x34, 0x12 };
    ByteBuffer buf2(std::vector<uint8_t>(raw, raw + 4));
    assert(buf2.read_uint32_le(0) == 0x12345678u);
    assert(buf2.read_uint16_le(0) == 0x5678u);

    buf2.write_uint32_le(0xAABBCCDD, 0);
    // LE-write 0xAABBCCDD -> bytes [DD, CC, BB, AA]; BE-read interprets as 0xDDCCBBAA.
    assert(buf2.read_uint32_be(0) == 0xDDCCBBAAu);

    // reversed ASCII tag: "Img3" on disk -> "3gmI"
    uint8_t tag[] = { '3', 'g', 'm', 'I' };
    ByteBuffer tag_buf(std::vector<uint8_t>(tag, tag + 4));
    assert(tag_buf.read_reversed_ascii_tag(0, 4) == "Img3");

    // from_hex
    ByteBuffer hb = ByteBuffer::from_hex("deadBEEF");
    assert(hb.size() == 4);
    assert(hb[0] == 0xDE && hb[1] == 0xAD && hb[2] == 0xBE && hb[3] == 0xEF);

    bool threw = false;
    try { ByteBuffer::from_hex("dea"); } // odd length
    catch (const std::invalid_argument&) { threw = true; }
    assert(threw);

    threw = false;
    try { ByteBuffer::from_hex("zz"); }
    catch (const std::invalid_argument&) { threw = true; }
    assert(threw);

    // --- bit_field / bit ---
    assert(bit_field(0b10110100, 5, 2) == 0b1101); // bits 5..2 = 1101
    assert(bit(0x80000000, 31) == true);
    assert(bit(0x80000000, 30) == false);

    // --- AppearanceOption ---
    assert(std::string(appearance_label(AppearanceOption::System)) == "System");
    assert(std::string(appearance_label(AppearanceOption::Light)) == "Light");
    assert(std::string(appearance_label(AppearanceOption::Dark)) == "Dark");

    // --- DeviceCatalog ---
    const SupportedDevice& d = DeviceCatalog::ipod_touch_4();
    assert(d.identifier == "iPod4,1");
    assert(d.marketing_name == "iPod touch (4th generation)");
    assert(d.short_name == "iPod touch 4");

    auto all = DeviceCatalog::all();
    assert(all.size() == 1);

    const SupportedDevice* found = DeviceCatalog::device_for_identifier("iPod4,1");
    assert(found != nullptr && found->identifier == "iPod4,1");
    assert(DeviceCatalog::device_for_identifier("nope") == nullptr);

    // --- ReferenceFirmware ---
    assert(ReferenceFirmware::product_version() == "6.1.6");
    assert(ReferenceFirmware::build_version() == "10B500");
    assert(&ReferenceFirmware::device() == &d);

    // --- FriendlyError ---
    FriendlyError e("user msg", "dev detail");
    assert(std::strcmp(e.what(), "user msg") == 0);
    assert(e.user_message() == "user msg");
    assert(e.developer_detail() == "dev detail");

    FriendlyError e2("only user");
    assert(e2.developer_detail() == "");

    // --- formatted_byte_count ---
    assert(formatted_byte_count(0) == "0 B");
    assert(formatted_byte_count(742 * 1024 * 1024) == "742 MB");
    assert(formatted_byte_count(1536) == "2 KB"); // 1.5 KB rounds to 2 KB

    // --- Logging callback ---
    bool called = false;
    set_log_callback([&](LogCategory cat, const std::string& msg) {
        called = true;
        assert(cat == LogCategory::Emulator);
        assert(msg == "test");
    });
    log_message(LogCategory::Emulator, "test");
    assert(called);
    set_log_callback(nullptr); // reset

    std::cout << "All shared tests passed." << std::endl;
    return 0;
}
