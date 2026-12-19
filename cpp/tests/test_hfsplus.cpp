// Tests for the portable root-filesystem code (all ported from Swift).
// Standalone: assert-based, no test framework.  Build with the other tests.

#include "hfsplus_volume.h"
#include "hfsplus_writer.h"
#include "udif_disk_image.h"
#include "decmpfs.h"
#include "code_directory.h"

#if PODIUM_HAVE_OPENSSL
#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <openssl/sha.h>
#endif
#include "platform/portable_aes.h"
#include "platform/portable_hash.h"
#include <zlib.h>

#include <algorithm>
#include <cassert>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

using namespace podium;
using namespace podium::firmware;

namespace {

// SHA-1 via OpenSSL or the portable fallback.
inline void sha1_page(const std::vector<uint8_t>& binary, size_t start, size_t end,
                      uint8_t digest[20]) {
#if PODIUM_HAVE_OPENSSL
    SHA1(binary.data() + start, end - start, digest);
#else
    platform::SHA1 hash;
    hash.update(binary.data() + start, end - start);
    hash.finalize(digest);
#endif
}

void put_le32(std::vector<uint8_t>& bytes, uint32_t value, size_t offset) {
    if (bytes.size() < offset + 4) bytes.resize(offset + 4, 0);
    for (int i = 0; i < 4; ++i) bytes[offset + i] = static_cast<uint8_t>(value >> (8 * i));
}

void append_bytes(std::vector<uint8_t>& out, const std::string& text) {
    out.insert(out.end(), text.begin(), text.end());
}

std::vector<uint8_t> zlib_compress(const std::vector<uint8_t>& input) {
    uLongf length = compressBound(static_cast<uLong>(input.size()));
    std::vector<uint8_t> out(length);
    if (compress2(out.data(), &length, input.data(), static_cast<uLong>(input.size()), Z_BEST_COMPRESSION) != Z_OK) {
        throw std::runtime_error("zlib compress failed");
    }
    out.resize(length);
    return out;
}

std::vector<uint8_t> decmpfs_header(uint32_t type, uint64_t size,
                                    const std::vector<uint8_t>& payload) {
    std::vector<uint8_t> out;
    out.reserve(16 + payload.size());
    put_le32(out, 0x636D7066, 0);  // "cmpf"
    put_le32(out, type, 4);
    put_le32(out, static_cast<uint32_t>(size), 8);
    put_le32(out, static_cast<uint32_t>(size >> 32), 12);
    out.insert(out.end(), payload.begin(), payload.end());
    return out;
}

// ---------------------------------------------------------------------------

void test_byte_helpers_and_forks() {
    std::vector<uint8_t> bytes(16, 0);
    put_be16(bytes, 0x1234, 0);
    put_be32(bytes, 0xDEADBEEF, 2);
    put_be64(bytes, 0x0102030405060708ull, 6);
    assert(be16(bytes, 0) == 0x1234);
    assert(be32(bytes, 2) == 0xDEADBEEFu);
    assert(be64(bytes, 6) == 0x0102030405060708ull);
    assert(le32(bytes, 2) == 0xEFBEADDEu);

    std::vector<uint8_t> appended;
    append_be16(appended, 0xABCD);
    append_be32(appended, 0x12345678);
    assert(appended.size() == 6 && be16(appended, 0) == 0xABCD &&
           be32(appended, 2) == 0x12345678u);

    HFSPlusForkData fork = HFSPlusForkData::contiguous(100, 12, 3, 4096);
    assert(fork.logical_size == 100 && fork.total_blocks == 3 && fork.clump_size == 4096);
    assert(fork.extents[0] == HFSPlusExtent({12, 3}));
    assert(fork.extents[1] == HFSPlusExtent({0, 0}));

    std::vector<uint8_t> encoded(80, 0);
    fork.write_into(encoded, 0);
    HFSPlusForkData decoded(encoded, 0);
    assert(decoded == fork);

    assert(utf8_to_utf16("A") == std::vector<uint16_t>({0x41}));
    assert(utf8_to_utf16("\xC3\xA9") == std::vector<uint16_t>({0xE9}));       // e acute
    assert(utf8_to_utf16("\xF0\x9F\x98\x80") == std::vector<uint16_t>({0xD83D, 0xDE00}));
    bool threw = false;
    try { utf8_to_utf16("\xC3"); } catch (const std::invalid_argument&) { threw = true; }
    assert(threw);
}

void test_catalog_and_attribute_records() {
    HFSPlusCatalogRecord file;
    file.data.assign(248, 0);
    put_be16(file.data, HFSPlusCatalogRecord::file_type, 0);
    put_be32(file.data, 17, 8);  // CNID
    file.parent_id = 2;
    file.name = utf8_to_utf16("File");
    file.set_flags(0x0010);
    file.set_valence(3);
    file.set_folder_count(9);
    file.set_compressed(true);
    file.set_data_fork(HFSPlusForkData::contiguous(42, 8, 1));
    assert(file.is_file() && !file.is_folder() && !file.is_thread());
    assert(file.catalog_node_id() == 17 && file.flags() == 0x0010);
    assert(file.valence() == 3 && file.folder_count() == 9);
    assert(file.is_compressed());
    assert(file.data_fork().logical_size == 42);
    file.set_compressed(false);
    assert(!file.is_compressed());

    const std::vector<uint8_t> key = file.key();
    assert(be16(key, 0) == 14 && be32(key, 2) == 2 && be16(key, 6) == 4);
    assert(be16(key, 8) == 'F' && be16(key, 10) == 'i');
    const HFSPlusCatalogRecord thread = HFSPlusCatalogRecord::thread_for(file);
    assert(thread.parent_id == 17 && thread.is_thread());
    assert(be32(thread.data, 4) == 2 && be16(thread.data, 8) == 4);

    HFSPlusCatalogRecord a, b;
    a.parent_id = 2; a.name = utf8_to_utf16("A");
    b.parent_id = 2; b.name = utf8_to_utf16("B");
    assert(HFSPlusCatalogRecord::in_key_order(a, b));
    assert(!HFSPlusCatalogRecord::in_key_order(b, a));

    HFSPlusAttributeRecord attribute;
    attribute.file_id = 17;
    attribute.start_block = 0;
    attribute.name = utf8_to_utf16("com.apple.decmpfs");
    attribute.data.resize(20, 0);
    put_be32(attribute.data, HFSPlusAttributeRecord::inline_data_type, 0);
    // HFS+ attribute records are big-endian throughout, including attrSize.
    put_be32(attribute.data, 4, 12);
    attribute.data[16] = 1; attribute.data[17] = 2; attribute.data[18] = 3; attribute.data[19] = 4;
    assert(attribute.inline_data() && *attribute.inline_data() ==
           std::vector<uint8_t>({1, 2, 3, 4}));
    const std::vector<uint8_t> attr_key = attribute.key();
    assert(be16(attr_key, 0) == 12 + 17 * 2 && be32(attr_key, 4) == 17);
    assert(be16(attr_key, 12) == 17);
    assert(be16(attr_key, 14) == 'c');
}

void test_btree_builder() {
    const BTreeHeader header_template(512, 266, 4096, 0, 0,
                                      BTreeBuilder::variable_index_keys_attribute);
    assert(BTreeBuilder::map_capacity(512) == 2048);

    std::vector<BTreeRecord> records;
    for (char c : {'A', 'B', 'C'}) {
        BTreeRecord record;
        append_be16(record.key, 10);
        append_be32(record.key, 2);
        append_be16(record.key, 1);
        append_be16(record.key, c);
        record.data.assign(20, static_cast<uint8_t>(c));
        records.push_back(std::move(record));
    }
    const size_t needed = BTreeBuilder::nodes_needed(records, 512);
    assert(needed == 2);  // header node + one leaf
    const std::vector<uint8_t> tree = BTreeBuilder::build(records, header_template, needed);
    assert(tree.size() == needed * 512);
    assert(tree[8] == 1 && be16(tree, 10) == 3);           // header node
    assert(be16(tree, 14) == 1 && be32(tree, 16) == 1);     // depth, root
    assert(be32(tree, 20) == 3 && be32(tree, 24) == 1);     // records, first leaf
    assert((tree[248] & 0xC0) == 0xC0);                     // nodes 0 and 1 used
    assert(static_cast<int8_t>(tree[512 + 8]) == -1 && be16(tree, 512 + 10) == 3);
    const size_t first = be16(tree, 512 + 512 - 2);
    assert(be16(tree, 512 + first) == 10 && be16(tree, 512 + first + 8) == 'A');

    // Enough data to force two leaf nodes and one index node.
    std::vector<BTreeRecord> big;
    for (char c : {'A', 'B', 'C'}) {
        BTreeRecord record;
        append_be16(record.key, 10);
        append_be32(record.key, 2);
        append_be16(record.key, 1);
        append_be16(record.key, c);
        record.data.assign(210, static_cast<uint8_t>(c));
        big.push_back(std::move(record));
    }
    const size_t big_nodes = BTreeBuilder::nodes_needed(big, 512);
    assert(big_nodes == 4);  // header + two leaves + index
    const std::vector<uint8_t> big_tree = BTreeBuilder::build(big, header_template, big_nodes);
    assert(be16(big_tree, 14) == 2 && be32(big_tree, 16) == 3);
    assert(be32(big_tree, 20) == 3 && be32(big_tree, 24) == 1 && be32(big_tree, 28) == 2);
    assert(big_tree[3 * 512 + 8] == 0);  // index node
    assert(be32(big_tree, 512) == 2);  // first leaf's forward link
}

// A minimal in-memory HFSX volume: one root folder and two files.
class MemoryVolumeSource : public VolumeByteSource {
public:
    explicit MemoryVolumeSource(std::vector<uint8_t> bytes) : bytes_(std::move(bytes)) {}
    std::vector<uint8_t> readBytes(size_t count, uint64_t offset) override {
        if (offset > bytes_.size() || count > bytes_.size() - offset) {
            throw HFSPlusError::corrupt("test volume read out of range");
        }
        return std::vector<uint8_t>(bytes_.begin() + static_cast<std::ptrdiff_t>(offset),
                                    bytes_.begin() + static_cast<std::ptrdiff_t>(offset + count));
    }

private:
    std::vector<uint8_t> bytes_;
};

std::vector<uint8_t> make_test_volume(std::vector<HFSPlusCatalogRecord>& catalog_records_out) {
    constexpr size_t block = 512;
    constexpr size_t total_blocks = 32;
    std::vector<uint8_t> image(total_blocks * block, 0);

    HFSPlusCatalogRecord root;
    root.data.assign(88, 0);
    put_be16(root.data, HFSPlusCatalogRecord::folder_type, 0);
    put_be32(root.data, 2, 8);  // root folder CNID
    root.parent_id = 1;

    HFSPlusCatalogRecord file_a;
    file_a.data.assign(248, 0);
    put_be16(file_a.data, HFSPlusCatalogRecord::file_type, 0);
    put_be32(file_a.data, 16, 8);
    file_a.parent_id = 2;
    file_a.name = utf8_to_utf16("A");
    file_a.set_data_fork(HFSPlusForkData::contiguous(5, 20, 1));

    HFSPlusCatalogRecord file_b;
    file_b.data.assign(248, 0);
    put_be16(file_b.data, HFSPlusCatalogRecord::file_type, 0);
    put_be32(file_b.data, 17, 8);
    file_b.parent_id = 2;
    file_b.name = utf8_to_utf16("B");
    file_b.set_data_fork(HFSPlusForkData::contiguous(3, 21, 1));

    catalog_records_out = {root, file_a, file_b};
    std::vector<BTreeRecord> tree_records;
    for (const HFSPlusCatalogRecord& record : catalog_records_out) {
        tree_records.push_back(BTreeRecord{record.key(), record.data});
    }

    const BTreeHeader catalog_template(512, 266, 4096, 0, 0, 0x6);
    const BTreeHeader extents_template(512, 40, 4096, 0, 0, 0x4);
    const BTreeHeader attributes_template(512, 266, 4096, 0, 0, 0x6);
    const std::vector<uint8_t> catalog_tree = BTreeBuilder::build(
        tree_records, catalog_template, BTreeBuilder::nodes_needed(tree_records, 512));
    const std::vector<uint8_t> extents_tree =
        BTreeBuilder::build({}, extents_template, 1);
    const std::vector<uint8_t> attributes_tree =
        BTreeBuilder::build({}, attributes_template, 1);
    assert(catalog_tree.size() == 4 * block);

    HFSPlusVolumeHeader header;
    put_be16(header.bytes, HFSPlusVolumeHeader::signature_hfsx, 0);
    put_be32(header.bytes, block, 40);
    put_be32(header.bytes, total_blocks, 44);
    HFSPlusForkData::contiguous(block, 4, 1).write_into(header.bytes, 112);
    HFSPlusForkData::contiguous(extents_tree.size(), 5, 1).write_into(header.bytes, 192);
    HFSPlusForkData::contiguous(catalog_tree.size(), 6, 4).write_into(header.bytes, 272);
    HFSPlusForkData::contiguous(attributes_tree.size(), 10, 1).write_into(header.bytes, 352);
    std::copy(header.bytes.begin(), header.bytes.end(),
              image.begin() + static_cast<std::ptrdiff_t>(HFSPlusVolumeHeader::offset));
    auto place = [&image](const std::vector<uint8_t>& bytes, size_t start_block) {
        std::copy(bytes.begin(), bytes.end(),
                  image.begin() + static_cast<std::ptrdiff_t>(start_block * block));
    };
    place(extents_tree, 5);
    place(catalog_tree, 6);
    place(attributes_tree, 10);
    const std::string data_a = "HELLO";
    const std::string data_b = "XYZ";
    std::copy(data_a.begin(), data_a.end(), image.begin() + static_cast<std::ptrdiff_t>(20 * block));
    std::copy(data_b.begin(), data_b.end(), image.begin() + static_cast<std::ptrdiff_t>(21 * block));
    return image;
}

void test_volume_reads() {
    std::vector<HFSPlusCatalogRecord> expected_catalog;
    MemoryVolumeSource source(make_test_volume(expected_catalog));
    HFSPlusVolume volume(source);
    assert(volume.header().signature() == HFSPlusVolumeHeader::signature_hfsx);
    assert(volume.block_size() == 512);

    const std::vector<HFSPlusCatalogRecord> records = volume.catalog_records();
    assert(records.size() == 3);
    assert(records[0].is_folder() && records[0].catalog_node_id() == 2);
    assert(records[1].name == utf8_to_utf16("A") && records[1].catalog_node_id() == 16);
    assert(records[2].name == utf8_to_utf16("B"));
    assert(volume.attribute_records().empty());

    const auto file_a = volume.catalog_record_at_path("/A");
    assert(file_a && file_a->catalog_node_id() == 16);
    const std::vector<uint8_t> fork = volume.read_whole_fork(file_a->data_fork(), 16, 0);
    assert(std::string(fork.begin(), fork.end()) == "HELLO");
    const auto file_b = volume.catalog_record_named(2, utf8_to_utf16("B"));
    assert(file_b && file_b->catalog_node_id() == 17);
    const std::vector<uint8_t> fork_b = volume.read_whole_fork(file_b->data_fork(), 17, 0);
    assert(std::string(fork_b.begin(), fork_b.end()) == "XYZ");
    bool threw = false;
    try { volume.catalog_record_at_path("/MISSING"); }
    catch (const HFSPlusError& e) { threw = e.kind() == HFSPlusError::Kind::MissingPath; }
    assert(threw);

    // The rebuilt catalog tree is readable through the B-tree traversal too.
    const auto btree = volume.btree_header_of(volume.header().catalog_file(), 4);
    assert(btree && btree->leaf_records == 3 && btree->total_nodes == 4);
    const std::vector<BTreeRecord> leaves =
        volume.leaf_records_of_special_fork(volume.header().catalog_file(), 4);
    assert(leaves.size() == 3);
}

void test_writer_roundtrip() {
    std::vector<HFSPlusCatalogRecord> expected_catalog;
    MemoryVolumeSource source(make_test_volume(expected_catalog));
    HFSPlusVolume original(source);
    const std::vector<HFSPlusCatalogRecord> catalog = original.catalog_records();

    HFSPlusVolumeWriter::ContentMap content;
    content[16].data = HFSPlusForkContent::from_bytes({'N', 'E', 'W'});
    content[17].data = HFSPlusForkContent::source_fork(
        original.catalog_records()[2].data_fork(), 17, 0);

    const std::filesystem::path path =
        std::filesystem::temp_directory_path() / "podium_hfsplus_writer_test.img";
    std::error_code ec;
    std::filesystem::remove(path, ec);
    HFSPlusVolumeWriter writer(original);
    writer.write(catalog, {}, content, 18, 4096, path);
    assert(std::filesystem::file_size(path) > 1024);

    HFSPlusVolume rewritten(path);
    const std::vector<HFSPlusCatalogRecord> records = rewritten.catalog_records();
    assert(records.size() == 3);
    assert(rewritten.header().next_catalog_id() == 18);
    const auto file_a = rewritten.catalog_record_at_path("/A");
    assert(file_a && file_a->data_fork().logical_size == 3);
    const std::vector<uint8_t> fork_a = rewritten.read_whole_fork(file_a->data_fork(), 16, 0);
    assert(std::string(fork_a.begin(), fork_a.end()) == "NEW");
    const auto file_b = rewritten.catalog_record_named(2, utf8_to_utf16("B"));
    assert(file_b && file_b->data_fork().logical_size == 3);
    const std::vector<uint8_t> fork_b = rewritten.read_whole_fork(file_b->data_fork(), 17, 0);
    assert(std::string(fork_b.begin(), fork_b.end()) == "XYZ");
    std::filesystem::remove(path, ec);
}

void test_writer_layout() {
    // Writer's own layout maths, through the B-tree helpers it uses.
    std::vector<BTreeRecord> records;
    for (int i = 0; i < 20; ++i) {
        BTreeRecord record;
        append_be16(record.key, 10);
        append_be32(record.key, 2);
        append_be16(record.key, 1);
        append_be16(record.key, static_cast<uint16_t>('A' + i));
        record.data.assign(8, 0);
        records.push_back(std::move(record));
    }
    const size_t nodes = BTreeBuilder::nodes_needed(records, 512);
    assert(nodes >= 2 && nodes <= BTreeBuilder::map_capacity(512));
    const std::vector<size_t> sizes = BTreeBuilder::packed_sizes({250, 250, 250}, 512);
    assert(sizes.size() == 3 && sizes[0] == 1 && sizes[1] == 1 && sizes[2] == 1);
}

void test_decmpfs() {
    const std::vector<uint8_t> inline_attr = decmpfs_header(1, 3, {1, 2, 3});
    assert(decmpfs::decompress(inline_attr, [] { return std::vector<uint8_t>(); }) ==
           std::vector<uint8_t>({1, 2, 3}));

    const std::string payload = "decmpfs zlib payload, decmpfs zlib payload";
    const std::vector<uint8_t> compressed = zlib_compress(
        std::vector<uint8_t>(payload.begin(), payload.end()));
    const std::vector<uint8_t> zlib_attr = decmpfs_header(3, payload.size(), compressed);
    assert(decmpfs::decompress(zlib_attr, [] { return std::vector<uint8_t>(); }) ==
           std::vector<uint8_t>(payload.begin(), payload.end()));

    // A 0xFF-marked block is stored verbatim rather than compressed.
    std::vector<uint8_t> stored_payload = {0xFF, 'R', 'A', 'W'};
    const std::vector<uint8_t> stored_attr = decmpfs_header(3, 3, stored_payload);
    assert(decmpfs::decompress(stored_attr, [] { return std::vector<uint8_t>(); }) ==
           std::vector<uint8_t>({'R', 'A', 'W'}));

    // Type 4: resource fork holds a block table relative to dataStart.
    const std::string block_text = "BLOCKDATA";
    const std::vector<uint8_t> block_compressed = zlib_compress(
        std::vector<uint8_t>(block_text.begin(), block_text.end()));
    std::vector<uint8_t> fork(0x108, 0);
    put_be32(fork, 256, 0);  // dataStart = 260
    put_le32(fork, 1, 260);  // one block
    put_le32(fork, 12, 264); // block data at dataStart + 12 = 272
    put_le32(fork, static_cast<uint32_t>(block_compressed.size()), 268);
    fork.resize(272 + block_compressed.size());
    std::copy(block_compressed.begin(), block_compressed.end(), fork.begin() + 272);
    const std::vector<uint8_t> type4_attr = decmpfs_header(4, block_text.size(), {});
    assert(decmpfs::decompress(type4_attr, [&fork] { return fork; }) ==
           std::vector<uint8_t>(block_text.begin(), block_text.end()));

    bool threw = false;
    try {
        decmpfs::decompress(decmpfs_header(2, 0, {}), [] { return std::vector<uint8_t>(); });
    } catch (const HFSPlusError&) { threw = true; }
    assert(threw);
}

void test_code_directory() {
    constexpr size_t page_size = 512;
    constexpr size_t code_limit = 2 * page_size;
    std::vector<uint8_t> binary(2048, 0xCC);
    for (size_t i = 0; i < code_limit; ++i) binary[i] = static_cast<uint8_t>(i * 7 + 3);
    put_le32(binary, 0xFEEDFACE, 0);
    put_le32(binary, 1, 16);  // ncmds

    constexpr size_t command = 28;
    put_le32(binary, CodeDirectory::load_command_code_signature, command);
    put_le32(binary, 16, command + 4);
    put_le32(binary, code_limit, command + 8);  // dataoff
    put_le32(binary, 512, command + 12);

    constexpr size_t superblob = code_limit;
    put_be32(binary, 0xFADE0CC0, superblob);
    put_be32(binary, 1, superblob + 8);
    put_be32(binary, 0, superblob + 12);         // slot 0
    put_be32(binary, 44, superblob + 16);        // directory at +44

    constexpr size_t directory = superblob + 44;
    put_be32(binary, 0xFADE0C02, directory);
    put_be32(binary, 52, directory + 16);        // hashOffset
    put_be32(binary, 2, directory + 28);         // nCodeSlots
    put_be32(binary, code_limit, directory + 32);
    binary[directory + 36] = 20;
    binary[directory + 37] = 1;                  // SHA-1
    binary[directory + 39] = 9;                  // log2(512)

    CodeDirectory::update_page_hashes(binary);

    unsigned char digest[20];
    sha1_page(binary, 0, page_size, digest);
    assert(std::equal(digest, digest + 20,
                      binary.begin() + static_cast<std::ptrdiff_t>(directory + 52)));
    sha1_page(binary, page_size, page_size * 2, digest);
    assert(std::equal(digest, digest + 20,
                      binary.begin() + static_cast<std::ptrdiff_t>(directory + 72)));

    binary[100] ^= 0xFF;  // patch a page and recompute
    CodeDirectory::update_page_hashes(binary);
    sha1_page(binary, 0, page_size, digest);
    assert(std::equal(digest, digest + 20,
                      binary.begin() + static_cast<std::ptrdiff_t>(directory + 52)));

    std::vector<uint8_t> unsigned_binary(28, 0);
    put_le32(unsigned_binary, 0xFEEDFACE, 0);
    bool threw = false;
    try { CodeDirectory::update_page_hashes(unsigned_binary); }
    catch (const CodeDirectoryError& e) { threw = e.kind() == CodeDirectoryError::Kind::Unsigned; }
    assert(threw);
}

std::string base64_encode(const std::vector<uint8_t>& bytes) {
    static const char* alphabet =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    for (size_t i = 0; i < bytes.size(); i += 3) {
        const uint32_t group = (static_cast<uint32_t>(bytes[i]) << 16) |
                               ((i + 1 < bytes.size() ? static_cast<uint32_t>(bytes[i + 1]) : 0) << 8) |
                               (i + 2 < bytes.size() ? static_cast<uint32_t>(bytes[i + 2]) : 0);
        out.push_back(alphabet[(group >> 18) & 0x3F]);
        out.push_back(alphabet[(group >> 12) & 0x3F]);
        out.push_back(i + 1 < bytes.size() ? alphabet[(group >> 6) & 0x3F] : '=');
        out.push_back(i + 2 < bytes.size() ? alphabet[group & 0x3F] : '=');
    }
    return out;
}

void test_udif_reads() {
    std::vector<uint8_t> raw(512);
    for (size_t i = 0; i < raw.size(); ++i) raw[i] = static_cast<uint8_t>(i);
    const std::vector<uint8_t> compressed = zlib_compress(raw);

    std::vector<uint8_t> mish(204 + 3 * 40, 0);
    std::memcpy(mish.data(), "mish", 4);
    put_be64(mish, 3, 16);   // partition sectors
    put_be64(mish, 0, 24);   // chunk data offset within the data fork
    put_be32(mish, 3, 200);  // chunk count
    auto add_chunk = [&mish](size_t index, uint32_t type, uint64_t sector, uint64_t count,
                             uint64_t data_offset, uint64_t data_length) {
        const size_t o = 204 + index * 40;
        put_be32(mish, type, o);
        put_be64(mish, sector, o + 8);
        put_be64(mish, count, o + 16);
        put_be64(mish, data_offset, o + 24);
        put_be64(mish, data_length, o + 32);
    };
    add_chunk(0, UDIFDiskImage::raw_chunk, 0, 1, 0, raw.size());
    add_chunk(1, 0, 1, 1, 0, 0);  // zero-filled
    add_chunk(2, UDIFDiskImage::zlib_chunk, 2, 1, 512, compressed.size());

    const std::string xml =
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?><plist version=\"1.0\"><dict>"
        "<key>resource-fork</key><dict><key>blkx</key><array><dict>"
        "<key>Name</key><string>Apple_HFS_test</string>"
        "<key>Data</key><data>" + base64_encode(mish) + "</data>"
        "</dict></array></dict></dict></plist>";

    std::vector<uint8_t> dmg = raw;
    dmg.insert(dmg.end(), compressed.begin(), compressed.end());
    const uint64_t xml_offset = dmg.size();
    dmg.insert(dmg.end(), xml.begin(), xml.end());
    const uint64_t trailer_offset = dmg.size();
    dmg.resize(static_cast<size_t>(trailer_offset) + 512, 0);
    std::memcpy(dmg.data() + trailer_offset, "koly", 4);
    put_be64(dmg, 0, trailer_offset + 24);  // data fork offset
    put_be64(dmg, xml_offset, trailer_offset + 0xD8);
    put_be64(dmg, xml.size(), trailer_offset + 0xE0);

    const std::filesystem::path path =
        std::filesystem::temp_directory_path() / "podium_udif_reader_test.dmg";
    std::error_code ec;
    std::filesystem::remove(path, ec);
    {
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        out.write(reinterpret_cast<const char*>(dmg.data()), static_cast<std::streamsize>(dmg.size()));
    }
    UDIFDiskImage image(path);
    assert(image.partition_name().find("Apple_HFS") != std::string::npos);
    assert(image.length() == 3 * 512 && image.chunks().size() == 3);
    assert(image.readBytes(512, 0) == raw);
    assert(image.readBytes(512, 512) == std::vector<uint8_t>(512, 0));
    assert(image.readBytes(512, 1024) == raw);
    const std::vector<uint8_t> first_two = image.readBytes(1024, 0);
    assert(std::equal(first_two.begin(), first_two.begin() + 512, raw.begin()));
    assert(std::all_of(first_two.begin() + 512, first_two.end(),
                       [](uint8_t byte) { return byte == 0; }));
    std::filesystem::remove(path, ec);
}

void test_encrypted_disk_image() {
    std::vector<uint8_t> key(36);
    for (size_t i = 0; i < key.size(); ++i) key[i] = static_cast<uint8_t>(i + 1);
    const std::string plaintext = "0123456789abcdef";
    const uint8_t number[4] = {0, 0, 0, 0};
    std::vector<uint8_t> mac(20);
#if PODIUM_HAVE_OPENSSL
    unsigned int mac_length = 0;
    assert(HMAC(EVP_sha1(), key.data() + 16, 20, number, 4, mac.data(), &mac_length) != nullptr);
    mac.resize(20);
#else
    const auto digest = platform::hmac_sha1(
        std::vector<uint8_t>(key.begin() + 16, key.end()),
        std::vector<uint8_t>(number, number + 4));
    mac = std::vector<uint8_t>(digest.begin(), digest.end());
#endif

    std::vector<uint8_t> cipher;
#if PODIUM_HAVE_OPENSSL
    cipher.resize(16);
    EVP_CIPHER_CTX* ctx = EVP_CIPHER_CTX_new();
    assert(ctx != nullptr);
    int produced = 0, final_produced = 0;
    assert(EVP_EncryptInit_ex(ctx, EVP_aes_128_cbc(), nullptr, key.data(), mac.data()) == 1);
    assert(EVP_CIPHER_CTX_set_padding(ctx, 0) == 1);
    assert(EVP_EncryptUpdate(ctx, cipher.data(), &produced,
                             reinterpret_cast<const unsigned char*>(plaintext.data()), 16) == 1);
    assert(EVP_EncryptFinal_ex(ctx, cipher.data() + produced, &final_produced) == 1);
    EVP_CIPHER_CTX_free(ctx);
#else
    cipher = platform::aes_cbc_encrypt(
        std::vector<uint8_t>(plaintext.begin(), plaintext.end()),
        std::vector<uint8_t>(key.begin(), key.begin() + 16), mac);
#endif

    std::vector<uint8_t> image(72 + cipher.size(), 0);
    std::memcpy(image.data(), "encrcdsa", 8);
    put_be32(image, 16, 52);
    put_be64(image, cipher.size(), 56);
    put_be64(image, 72, 64);  // encrypted payload starts after the header
    std::copy(cipher.begin(), cipher.end(), image.begin() + 72);

    std::vector<uint8_t> decrypted;
    EncryptedDiskImageDecryptor decryptor(key, [&decrypted](const std::vector<uint8_t>& chunk) {
        decrypted.insert(decrypted.end(), chunk.begin(), chunk.end());
    });
    decryptor.feed(image.data(), 40);            // split header across feeds
    decryptor.feed(image.data() + 40, image.size() - 40);
    assert(decrypted == std::vector<uint8_t>(plaintext.begin(), plaintext.end()));
    assert(decryptor.is_complete());

    assert(UDIFDiskImage::sector_size == 512);
    assert(UDIFDiskImage::zlib_chunk == 0x80000005);
    assert(UDIFDiskImage::is_zero_chunk(0) && UDIFDiskImage::is_zero_chunk(2) &&
           !UDIFDiskImage::is_zero_chunk(1));
}

}  // namespace

int main() {
    test_byte_helpers_and_forks();
    test_catalog_and_attribute_records();
    test_btree_builder();
    test_volume_reads();
    test_writer_roundtrip();
    test_writer_layout();
    test_decmpfs();
    test_code_directory();
    test_udif_reads();
    test_encrypted_disk_image();
    std::cout << "all rootfs tests passed\n";
    return 0;
}
