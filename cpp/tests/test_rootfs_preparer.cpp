// Standalone assert-based checks for the root filesystem recipe port.
#include "binary_plist.h"
#include "hfsplus_volume.h"
#include "plist.h"
#include "root_filesystem_builder.h"
#include "root_filesystem_preparer.h"
#include "uikit_artwork.h"

#include <algorithm>
#include <cassert>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

using namespace podium;
using namespace podium::firmware;

namespace {

void put_le32(std::vector<uint8_t>& bytes, uint32_t value, size_t offset) {
    for (size_t i = 0; i < 4; ++i) bytes[offset + i] = static_cast<uint8_t>(value >> (8 * i));
}

uint16_t le16_at(const std::vector<uint8_t>& bytes, size_t offset) {
    return uint16_t(bytes[offset]) | uint16_t(bytes[offset + 1]) << 8;
}

uint32_t le32_at(const std::vector<uint8_t>& bytes, size_t offset) {
    return uint32_t(le16_at(bytes, offset)) | uint32_t(le16_at(bytes, offset + 2)) << 16;
}

class MemoryVolumeSource : public VolumeByteSource {
public:
    explicit MemoryVolumeSource(std::vector<uint8_t> bytes) : bytes_(std::move(bytes)) {}
    std::vector<uint8_t> readBytes(size_t count, uint64_t offset) override {
        return std::vector<uint8_t>(bytes_.begin() + static_cast<std::ptrdiff_t>(offset),
                                    bytes_.begin() + static_cast<std::ptrdiff_t>(offset + count));
    }

private:
    std::vector<uint8_t> bytes_;
};

std::vector<uint8_t> artwork_file() {
    std::vector<uint8_t> bytes(48, 0);
    put_le32(bytes, 1, 0);   // image count
    put_le32(bytes, 12, 4);  // descriptors offset
    put_le32(bytes, 24, 8);  // name offset
    std::memcpy(bytes.data() + 24, "IMG.png\0", 8);
    put_le32(bytes, 0, 12);  // flags
    bytes[16] = 2; bytes[17] = 0;      // tile width
    bytes[18] = 2; bytes[19] = 0;      // tile height
    put_le32(bytes, 32, 20);           // pixels offset
    for (size_t i = 0; i < 16; ++i) bytes[32 + i] = static_cast<uint8_t>(i + 1);
    return bytes;
}

std::vector<uint8_t> make_volume() {
    constexpr size_t block = 512;
    constexpr size_t total_blocks = 64;
    std::vector<uint8_t> image(total_blocks * block, 0);

    HFSPlusCatalogRecord root;
    root.data.assign(88, 0);
    put_be16(root.data, HFSPlusCatalogRecord::folder_type, 0);
    put_be32(root.data, 2, 8);
    root.parent_id = 2;

    HFSPlusCatalogRecord file_a;
    file_a.data.assign(248, 0);
    put_be16(file_a.data, HFSPlusCatalogRecord::file_type, 0);
    put_be32(file_a.data, 16, 8);
    file_a.parent_id = 2;
    file_a.name = utf8_to_utf16("A");
    file_a.set_data_fork(HFSPlusForkData::contiguous(5, 20, 1));

    const std::vector<uint8_t> art = artwork_file();
    HFSPlusCatalogRecord art_record;
    art_record.data.assign(248, 0);
    put_be16(art_record.data, HFSPlusCatalogRecord::file_type, 0);
    put_be32(art_record.data, 17, 8);
    art_record.parent_id = 2;
    art_record.name = utf8_to_utf16("art");
    art_record.set_data_fork(HFSPlusForkData::contiguous(art.size(), 21, 1));

    std::vector<BTreeRecord> tree_records;
    for (const auto& record : {root, file_a, art_record})
        tree_records.push_back(BTreeRecord{record.key(), record.data});
    const BTreeHeader catalog_template(512, 266, 4096, 0, 0, 0x6);
    const BTreeHeader extents_template(512, 40, 4096, 0, 0, 0x4);
    const BTreeHeader attributes_template(512, 266, 4096, 0, 0, 0x6);
    const auto catalog = BTreeBuilder::build(tree_records, catalog_template,
                                             BTreeBuilder::nodes_needed(tree_records, 512));
    const auto extents = BTreeBuilder::build({}, extents_template, 1);
    const auto attributes = BTreeBuilder::build({}, attributes_template, 1);

    HFSPlusVolumeHeader header;
    put_be16(header.bytes, HFSPlusVolumeHeader::signature_hfsx, 0);
    put_be32(header.bytes, block, 40);
    put_be32(header.bytes, total_blocks, 44);
    put_be32(header.bytes, 100, 64);  // nextCatalogID, above the existing IDs
    HFSPlusForkData::contiguous(block, 4, 1).write_into(header.bytes, 112);
    HFSPlusForkData::contiguous(extents.size(), 5, 1).write_into(header.bytes, 192);
    HFSPlusForkData::contiguous(catalog.size(), 6, 4).write_into(header.bytes, 272);
    HFSPlusForkData::contiguous(attributes.size(), 10, 1).write_into(header.bytes, 352);
    std::copy(header.bytes.begin(), header.bytes.end(),
              image.begin() + static_cast<std::ptrdiff_t>(HFSPlusVolumeHeader::offset));
    auto place = [&image](const std::vector<uint8_t>& bytes, size_t start_block) {
        std::copy(bytes.begin(), bytes.end(), image.begin() + static_cast<std::ptrdiff_t>(start_block * 512));
    };
    place(extents, 5);
    place(catalog, 6);
    place(attributes, 10);
    const std::string data = "HELLO";
    std::copy(data.begin(), data.end(), image.begin() + static_cast<std::ptrdiff_t>(20 * block));
    std::copy(art.begin(), art.end(), image.begin() + static_cast<std::ptrdiff_t>(21 * block));
    return image;
}

void test_binary_plist_roundtrip() {
    platform::PlistValue::Dict dict;
    dict["A short key"] = platform::PlistValue(std::string("value"));
    dict["A very long dictionary key that needs an integer length object"] =
        platform::PlistValue(std::string("a string longer than fifteen bytes indeed"));
    dict["flag"] = platform::PlistValue(true);
    dict["number"] = platform::PlistValue(int64_t(-42));
    dict["data"] = platform::PlistValue(std::vector<uint8_t>{1, 2, 3, 4});
    dict["array"] = platform::PlistValue(platform::PlistValue::Array{
        platform::PlistValue(std::string("first")), platform::PlistValue(false)});

    const std::vector<uint8_t> bytes = write_binary_plist(platform::PlistValue(dict));
    assert(bytes.size() >= 8 && std::memcmp(bytes.data(), "bplist00", 8) == 0);
    const platform::PlistValue decoded = platform::parse_plist(bytes);
    assert(decoded.type() == platform::PlistValue::Type::Dict);
    assert(decoded["A short key"].as_string() == "value");
    assert(decoded["A very long dictionary key that needs an integer length object"].as_string() ==
           "a string longer than fifteen bytes indeed");
    assert(decoded["flag"].as_bool() == true);
    assert(decoded["number"].as_int() == -42);
    assert(decoded["data"].as_data() == std::vector<uint8_t>({1, 2, 3, 4}));
    assert(decoded["array"].as_array().size() == 2);
    assert(decoded["array"].at(0).as_string() == "first");
}

void test_recipe_helpers() {
    const auto files = RootFilesystemRecipe::file_list("# comment\n/one/two\n\n/three # not a comment\n");
    assert(files.size() == 2 && files[0] == "/one/two" && files[1] == "/three # not a comment");
    assert(std::string(RootFilesystemPreparer::phase_name(
               RootFilesystemPreparer::Phase::Extracting)) == "extracting");
    assert(std::string(RootFilesystemPreparer::phase_name(
               RootFilesystemPreparer::Phase::Building)) == "building");
}

void test_builder_and_artwork() {
    MemoryVolumeSource source(make_volume());
    HFSPlusVolume volume(source);
    RootFilesystemBuilder builder(volume);
    assert(builder.contains("/A") && builder.contains("/art"));
    const auto original = builder.contents_of("/A");
    assert(std::string(original.begin(), original.end()) == "HELLO");
    assert(builder.file_count() == 2);

    builder.add_folder("/dir", 501, 501, 0755);
    builder.add_file("/dir/hello.txt", std::vector<uint8_t>{'W', 'O', 'R', 'L', 'D'}, "/A");
    assert(builder.is_folder("/dir"));
    const auto added = builder.contents_of("/dir/hello.txt");
    assert(std::string(added.begin(), added.end()) == "WORLD");
    platform::PlistValue::Dict plist;
    plist["x"] = platform::PlistValue(true);
    builder.replace_contents("/A", write_binary_plist(platform::PlistValue(plist)));
    builder.edit_property_list("/A", [](platform::PlistValue& value) {
        auto dict = value.as_dict();
        dict["y"] = platform::PlistValue(std::string("z"));
        value = platform::PlistValue(std::move(dict));
    });
    const auto edited_plist = platform::parse_plist(builder.contents_of("/A"));
    assert(edited_plist["y"].as_string() == "z");
    builder.remove("/A");
    assert(!builder.contains("/A"));
    assert(builder.contains("/dir/hello.txt"));

    UIKitArtwork::tile("IMG.png", "/art", 640, 960, builder);
    const auto tiled = builder.contents_of("/art");
    assert(le32_at(tiled, 4) == 12);
    assert(le16_at(tiled, 16) == 640 && le16_at(tiled, 18) == 960);
    assert(le32_at(tiled, 20) == 48);
    assert(tiled.size() == 48 + 640 * 960 * 4);
    assert(tiled[48] == 1 && tiled[49] == 2 && tiled[50] == 3 && tiled[51] == 4);

    // A rebuild round-trips the edited catalog through the writer.
    const auto temporary = std::filesystem::temp_directory_path() / "podium_rootfs_test.hfs";
    builder.write(temporary, 0);
    HFSPlusVolume rewritten(temporary);
    bool removed_survived = false;
    try { rewritten.catalog_record_at_path("/A"); }
    catch (const HFSPlusError&) { removed_survived = true; }
    assert(removed_survived);
    auto hello = rewritten.catalog_record_at_path("/dir/hello.txt");
    assert(hello);
    const auto bytes = rewritten.read_whole_fork(hello->data_fork(), hello->catalog_node_id(), 0);
    assert(std::string(bytes.begin(), bytes.end()) == "WORLD");
    std::filesystem::remove(temporary);
}

}  // namespace

int main() {
    test_binary_plist_roundtrip();
    test_recipe_helpers();
    test_builder_and_artwork();
    std::cout << "root filesystem preparer tests passed\n";
    return 0;
}
