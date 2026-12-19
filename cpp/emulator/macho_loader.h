#ifndef PODIUM_EMULATOR_MACHO_LOADER_H
#define PODIUM_EMULATOR_MACHO_LOADER_H

#include "memory.h"
#include <cstdint>
#include <functional>
#include <stdexcept>
#include <string>
#include <vector>

namespace podium { namespace emulator {

class MachOLoaderError : public std::runtime_error {
public:
    enum class Kind { NotMachO, Not32BitARM, NoEntryPoint, MemoryWriteFailed };
    explicit MachOLoaderError(Kind kind);
    explicit MachOLoaderError(const MemoryAccessError& error);
    Kind kind() const { return kind_; }
    const MemoryAccessError& memory_error() const { return memory_error_; }
private:
    Kind kind_;
    MemoryAccessError memory_error_;
};

struct LoadedKernelImage {
    std::vector<uint32_t> initial_registers;
    uint32_t highest_address_used;
    uint32_t entry_point_pc() const { return initial_registers[15]; }
};

class MachOLoader {
public:
    typedef std::function<uint32_t(uint32_t)> AddressMapper;
    static LoadedKernelImage load(const std::vector<uint8_t>& macho, MemoryBus& memory,
                                  AddressMapper mapper = AddressMapper());
};

} }
#endif
