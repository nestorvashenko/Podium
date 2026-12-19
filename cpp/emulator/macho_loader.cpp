#include "macho_loader.h"

#include <algorithm>
#include <limits>

namespace podium { namespace emulator {
namespace {
const uint32_t kMagic32 = 0xFEEDFACEu;
const uint32_t kCPUTypeARM = 12;
const uint32_t kSegmentCommand = 1;
const uint32_t kUnixThreadCommand = 5;
const uint32_t kARMThreadStateCount = 17;
const size_t kMachHeaderSize = 28;
const size_t kSegmentCommandSize = 56;

uint32_t read_le32(const std::vector<uint8_t>& data, size_t offset) {
    return static_cast<uint32_t>(data[offset]) | (static_cast<uint32_t>(data[offset + 1]) << 8) |
           (static_cast<uint32_t>(data[offset + 2]) << 16) | (static_cast<uint32_t>(data[offset + 3]) << 24);
}

uint32_t load_segment(const std::vector<uint8_t>& macho, size_t offset, MemoryBus& memory,
                      const MachOLoader::AddressMapper& mapper) {
    if (offset > macho.size() || macho.size() - offset < kSegmentCommandSize) return 0;
    const uint32_t vmaddr = read_le32(macho, offset + 24);
    const uint32_t physical = mapper(vmaddr);
    const uint32_t vm_size = read_le32(macho, offset + 28);
    const size_t file_offset = read_le32(macho, offset + 32);
    const size_t file_size = read_le32(macho, offset + 36);
    if (file_size > 0 && file_offset <= macho.size() && file_size <= macho.size() - file_offset) {
        try { memory.write_bytes(&macho[file_offset], file_size, physical); }
        catch (const MemoryAccessError& error) { throw MachOLoaderError(error); }
    }
    // Fresh guest memory is zero-filled, so the VM tail needs no writes.
    return physical + vm_size;
}

bool read_unix_thread(const std::vector<uint8_t>& macho, size_t offset, size_t command_size,
                      std::vector<uint32_t>& registers) {
    if (command_size < 16 || offset > macho.size() || command_size > macho.size() - offset) return false;
    const uint32_t count = read_le32(macho, offset + 12);
    if (count != kARMThreadStateCount || command_size < 16 + count * 4) return false;
    registers.assign(16, 0);
    const size_t registers_offset = offset + 16;
    for (size_t i = 0; i < 13; ++i) registers[i] = read_le32(macho, registers_offset + i * 4);
    registers[13] = read_le32(macho, registers_offset + 13 * 4);
    registers[14] = read_le32(macho, registers_offset + 14 * 4);
    registers[15] = read_le32(macho, registers_offset + 15 * 4);
    return true;
}
}

MachOLoaderError::MachOLoaderError(Kind kind)
    : std::runtime_error(kind == Kind::NotMachO ? "Missing 32-bit Mach-O magic." :
                         kind == Kind::Not32BitARM ? "Mach-O cputype is not ARM." :
                         kind == Kind::NoEntryPoint ? "No LC_UNIXTHREAD entry point." :
                         "Mach-O segment write failed."), kind_(kind),
      memory_error_(MemoryAccessError::Kind::UnmappedAddress, 0) {}

MachOLoaderError::MachOLoaderError(const MemoryAccessError& error)
    : std::runtime_error(error.what()), kind_(Kind::MemoryWriteFailed), memory_error_(error) {}

LoadedKernelImage MachOLoader::load(const std::vector<uint8_t>& macho, MemoryBus& memory,
                                    AddressMapper mapper) {
    if (!mapper) mapper = [](uint32_t address) { return address; };
    if (macho.size() < kMachHeaderSize || read_le32(macho, 0) != kMagic32)
        throw MachOLoaderError(MachOLoaderError::Kind::NotMachO);
    if (read_le32(macho, 4) != kCPUTypeARM)
        throw MachOLoaderError(MachOLoaderError::Kind::Not32BitARM);

    const uint32_t command_count = read_le32(macho, 16);
    size_t offset = kMachHeaderSize;
    std::vector<uint32_t> registers;
    bool found_entry = false;
    uint32_t highest = 0;
    for (uint32_t i = 0; i < command_count; ++i) {
        if (offset > macho.size() || macho.size() - offset < 8) break;
        const uint32_t command = read_le32(macho, offset);
        const size_t command_size = read_le32(macho, offset + 4);
        if (command_size < 8 || command_size > macho.size() - offset) break;
        if (command == kSegmentCommand) {
            highest = std::max(highest, load_segment(macho, offset, memory, mapper));
        } else if (command == kUnixThreadCommand) {
            found_entry = read_unix_thread(macho, offset, command_size, registers);
        }
        offset += command_size;
    }
    if (!found_entry) throw MachOLoaderError(MachOLoaderError::Kind::NoEntryPoint);
    registers[15] = mapper(registers[15]);
    LoadedKernelImage result = { registers, highest };
    return result;
}

} }
