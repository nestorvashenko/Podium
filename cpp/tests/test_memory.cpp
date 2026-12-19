#include "memory.h"
#include <cassert>
#include <iostream>
#include <cstring>

using namespace podium::emulator;

// A simple MMIO device that records the last written value per register.
class TestDevice : public MMIODevice {
public:
    uint32_t regs[16] = {0};
    uint32_t last_offset = 0;
    uint32_t last_value = 0;
    int write_count = 0;

    uint32_t read_register(uint32_t offset) override {
        return regs[offset / 4];
    }
    void write_register(uint32_t value, uint32_t offset) override {
        last_offset = offset;
        last_value = value;
        regs[offset / 4] = value;
        write_count++;
    }
};

int main() {
    // --- FlatPhysicalMemory basic ---
    FlatPhysicalMemory ram(4096, 0x10000);
    assert(ram.length() == 4096);

    ram.write_word32(0xDEADBEEFu, 0x10000);
    assert(ram.read_word32(0x10000) == 0xDEADBEEFu);
    assert(ram.read_word16(0x10000) == 0xBEEFu);
    assert(ram.read_byte(0x10000) == 0xEFu);
    assert(ram.read_byte(0x10003) == 0xDEu);

    // out of bounds (address inside region, read past end)
    bool threw = false;
    try { ram.read_word32(0x10FFD); }
    catch (const MemoryAccessError& e) {
        threw = true;
        assert(e.kind() == MemoryAccessError::Kind::OutOfBounds);
    }
    assert(threw);

    // unmapped (below base)
    threw = false;
    try { ram.read_word32(0x0000); }
    catch (const MemoryAccessError& e) {
        threw = true;
        assert(e.kind() == MemoryAccessError::Kind::UnmappedAddress);
    }
    assert(threw);

    // write_bytes / read_bytes bulk
    uint8_t payload[8] = {1,2,3,4,5,6,7,8};
    ram.write_bytes(payload, 8, 0x10010);
    uint8_t back[8] = {0};
    ram.read_bytes(back, 8, 0x10010);
    assert(std::memcmp(payload, back, 8) == 0);

    // --- Fast path ---
    auto fp = ram.fast_path_region(0x10020);
    assert(fp.pointer != nullptr);
    assert(fp.region_base_address == 0x10000);
    assert(fp.region_length == 4096);
    fp.pointer[0] = 0x42;
    assert(ram.read_byte(0x10020) == 0x42);

    auto fp2 = ram.fast_path_region(0x0000);
    assert(fp2.pointer == nullptr);

    // --- MMIORegion ---
    TestDevice dev;
    MMIORegion mmio(&dev, 0xA0000000, 0x1000);
    assert(mmio.read_word32(0xA0000000) == 0);
    mmio.write_word32(0x12345678u, 0xA0000010);
    assert(dev.write_count == 1);
    assert(dev.last_offset == 0x10);
    assert(dev.last_value == 0x12345678u);
    assert(mmio.read_word32(0xA0000010) == 0x12345678u);

    // unaligned byte write merges into register
    mmio.write_byte(0xFFu, 0xA0000011);
    assert((dev.regs[4] & 0xFF00) == 0xFF00);  // byte at offset 1 -> bits 8..15

    // --- SegmentedMemoryBus ---
    auto ram_shared = std::make_shared<FlatPhysicalMemory>(4096, 0x0000);
    auto mmio_shared = std::make_shared<MMIORegion>(&dev, 0xA0000000, 0x1000);

    SegmentedMemoryBus bus({ ram_shared, mmio_shared });

    // RAM access (base 0, length 4096 -> valid addresses 0..4095)
    bus.write_word32(0xAAAA5555u, 0x100);
    assert(bus.read_word32(0x100) == 0xAAAA5555u);

    // MMIO access
    bus.write_word32(0x5555AAAAu, 0xA0000020);
    assert(dev.regs[8] == 0x5555AAAAu);
    assert(bus.read_word32(0xA0000020) == 0x5555AAAAu);

    // Unmapped address between regions
    threw = false;
    try { bus.read_word32(0x5000); }
    catch (const MemoryAccessError& e) {
        threw = true;
        assert(e.kind() == MemoryAccessError::Kind::UnmappedAddress);
    }
    assert(threw);

    // add_region after construction
    auto ram2 = std::make_shared<FlatPhysicalMemory>(4096, 0x20000);
    bus.add_region(ram2);
    ram2->write_word32(0xDEAD0000u, 0x20000);
    assert(bus.read_word32(0x20000) == 0xDEAD0000u);

    // --- MemoryBus default write_bytes/read_bytes through bus ---
    uint8_t w[4] = {0x11, 0x22, 0x33, 0x44};
    bus.write_bytes(w, 4, 0x200);
    uint8_t r[4] = {0};
    bus.read_bytes(r, 4, 0x200);
    assert(std::memcmp(w, r, 4) == 0);

    std::cout << "All memory tests passed." << std::endl;
    return 0;
}
