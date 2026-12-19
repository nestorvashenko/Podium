#ifndef PODIUM_EMULATOR_ARMV7_MMU_H
#define PODIUM_EMULATOR_ARMV7_MMU_H

#include <cstdint>
#include "cp15_state.h"
#include "memory.h"

namespace podium { namespace emulator {

class ARMv7MMU {
public:
    enum class Access { Read, Write, Execute };
    static uint32_t translate(uint32_t virtual_address, Access access,
                              const CP15State& cp15, MemoryBus& memory,
                              bool privileged = true);
};

} }
#endif
