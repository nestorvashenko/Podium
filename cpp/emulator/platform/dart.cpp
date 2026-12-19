// was S5L8930XDART.swift

#include "dart.h"

namespace podium::emulator {

uint32_t S5L8930XDART::read_register(uint32_t offset) {
    size_t index = offset / 4;
    return index < registers_.size() ? registers_[index] : 0;
}

void S5L8930XDART::write_register(uint32_t value, uint32_t offset) {
    size_t index = offset / 4;
    if (index >= registers_.size()) return;
    registers_[index] = value;
    if (offset != 0) return;

    size_t stream = (value >> 8) & 3u;
    size_t segment = (value >> 22) & 0x3Fu;
    size_t entry = stream * static_cast<size_t>(segment_count()) + segment;
    switch (value & 7u) {
        case 4: registers_[2] = segment_table_[entry]; break;  // read STE
        case 5: segment_table_[entry] = registers_[2]; break;  // write STE
        default: break; // flushes and everything else need no modelling
    }
}

bool S5L8930XDART::has_segments(int stream) const {
    if (stream < 0 || stream >= stream_count()) return false;
    size_t begin = static_cast<size_t>(stream) * segment_count();
    for (size_t i = begin; i < begin + static_cast<size_t>(segment_count()); ++i) {
        if ((segment_table_[i] & 1u) != 0) return true;
    }
    return false;
}

std::optional<uint32_t> S5L8930XDART::translate(uint32_t device_address,
                                                int stream,
                                                MemoryBus& memory) const {
    if (stream < 0 || stream >= stream_count()) return std::nullopt;
    size_t entry = static_cast<size_t>(stream) * segment_count()
        + ((device_address >> 22) & 0x3Fu);
    uint32_t ste = segment_table_[entry];
    if ((ste & 1u) == 0) return std::nullopt;

    uint32_t pte_address = (ste & ~0xFFFu)
        + ((device_address >> 12) & 0x3FFu) * 4u;
    uint32_t page;
    try {
        page = memory.read_word32(pte_address);
    } catch (...) {
        // Swift's `try?`: an unmapped page table is simply not a translation.
        return std::nullopt;
    }
    if ((page & 1u) == 0) return std::nullopt;
    return (page & ~0xFFFu) | (device_address & 0xFFFu);
}

} // namespace podium::emulator
