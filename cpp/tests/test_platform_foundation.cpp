#include <cassert>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "platform/json.h"
#include "platform/platform_paths.h"
#include "platform/plist.h"
#include "platform/zip_reader.h"

using namespace podium::platform;

namespace {

std::vector<uint8_t> make_stored_zip(const std::string& name, const std::string& contents) {
    std::vector<uint8_t> out;
    auto append_u16 = [&out](uint16_t value) {
        out.push_back(static_cast<uint8_t>(value));
        out.push_back(static_cast<uint8_t>(value >> 8));
    };
    auto append_u32 = [&out](uint32_t value) {
        for (int i = 0; i < 4; ++i) out.push_back(static_cast<uint8_t>(value >> (8 * i)));
    };
    uint32_t crc = 0;
    for (unsigned char c : contents) {
        crc ^= c;
        for (int i = 0; i < 8; ++i) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    crc = ~crc;

    // Local file header.
    append_u32(0x04034b50);
    append_u16(20); append_u16(0); append_u16(0); // version, flags, stored
    append_u16(0); append_u16(0);                 // time, date
    append_u32(crc); append_u32(contents.size()); append_u32(contents.size());
    append_u16(static_cast<uint16_t>(name.size())); append_u16(0);
    out.insert(out.end(), name.begin(), name.end());
    out.insert(out.end(), contents.begin(), contents.end());

    uint32_t central_offset = static_cast<uint32_t>(out.size());
    // Central directory header.
    append_u32(0x02014b50);
    append_u16(20); append_u16(20); append_u16(0); append_u16(0);
    append_u16(0); append_u16(0);
    append_u32(crc); append_u32(contents.size()); append_u32(contents.size());
    append_u16(static_cast<uint16_t>(name.size())); append_u16(0); append_u16(0);
    append_u16(0); append_u16(0); append_u32(0); append_u32(0);
    out.insert(out.end(), name.begin(), name.end());

    uint32_t central_size = static_cast<uint32_t>(out.size()) - central_offset;
    // End of central directory.
    append_u32(0x06054b50);
    append_u16(0); append_u16(0); append_u16(1); append_u16(1);
    append_u32(central_size); append_u32(central_offset); append_u16(0);
    return out;
}

std::vector<uint8_t> make_binary_plist_string(const std::string& value) {
    std::vector<uint8_t> bytes;
    const char header[] = "bplist00";
    bytes.insert(bytes.end(), header, header + 8);
    bytes.push_back(static_cast<uint8_t>(0x50 | value.size()));
    bytes.insert(bytes.end(), value.begin(), value.end());
    uint8_t offset_table = static_cast<uint8_t>(bytes.size());
    bytes.push_back(8); // object 0 starts at byte 8
    const uint8_t trailer[] = {
        0, 0, 0, 0, 0, 0, 1, 1,       // unused, offsetIntSize, objectRefSize
        0, 0, 0, 0, 0, 0, 0, 1,       // object count
        0, 0, 0, 0, 0, 0, 0, 0,       // top object
        0, 0, 0, 0, 0, 0, 0, offset_table, // offset table offset
    };
    bytes.insert(bytes.end(), trailer, trailer + 32);
    return bytes;
}

} // namespace

int main() {
    // JSON: nested object/array access.
    auto json = parse_json(R"({"identifier":"iPod4,1","versions":[{"build":"10B500","size":742000000}],"ok":true})");
    assert(json["identifier"].as_string() == "iPod4,1");
    assert(json["versions"].at(0)["build"].as_string() == "10B500");
    assert(json["versions"].at(0)["size"].as_int() == 742000000);
    assert(json["ok"].as_bool());
    assert(json["missing"].is_null());
    assert(parse_json(json.dump())["identifier"].as_string() == "iPod4,1");

    // XML plist: dict/array/integer/data.
    const char* xml =
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>"
        "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">"
        "<plist version=\"1.0\"><dict>"
        "<key>ProductVersion</key><string>6.1.6</string>"
        "<key>SupportedProductTypes</key><array><string>iPod4,1</string></array>"
        "<key>Count</key><integer>42</integer>"
        "<key>Blob</key><data>AQID</data>"
        "<key>Flag</key><true/>"
        "</dict></plist>";
    std::vector<uint8_t> xml_bytes(xml, xml + std::strlen(xml));
    auto plist = parse_plist(xml_bytes);
    assert(plist["ProductVersion"].as_string() == "6.1.6");
    assert(plist["SupportedProductTypes"].at(0).as_string() == "iPod4,1");
    assert(plist["Count"].as_int() == 42);
    assert(plist["Blob"].as_data().size() == 3);
    assert(plist["Flag"].as_bool());

    // Binary plist: root object is an ASCII string.
    auto binary = parse_plist(make_binary_plist_string("hello"));
    assert(binary.as_string() == "hello");

    // ZIP: a stored entry read through the central directory.
    auto zip_bytes = make_stored_zip("BuildManifest.plist", "manifest");
    std::filesystem::path zip_path = std::filesystem::temp_directory_path() / "podium_test_foundation.zip";
    std::ofstream out(zip_path, std::ios::binary);
    out.write(reinterpret_cast<const char*>(zip_bytes.data()), zip_bytes.size());
    out.close();
    ZipArchiveReader archive(zip_path);
    assert(archive.entries().size() == 1);
    const ZipEntry* entry = archive.entry_named("BuildManifest.plist");
    assert(entry != nullptr);
    auto data = archive.read(*entry);
    assert(std::string(data.begin(), data.end()) == "manifest");
    std::filesystem::remove(zip_path);

    // Paths are initialised even when init() was not called (empty is fine).
    assert(file_exists(zip_path) == false);

    return 0;
}
