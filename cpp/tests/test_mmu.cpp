#include "armv7_mmu.h"
#include <cassert>
#include <iostream>

using namespace podium::emulator;

int main() {
    FlatPhysicalMemory memory(0x10000);
    CP15State cp15;
    cp15.ttbr0 = 0x4000;
    cp15.dacr = 1; // Domain 0 is a client.

    // 1 MB section: VA 0x00123456 maps to PA 0x00823456, AP=RW.
    const uint32_t section_va = 0x00123456;
    const uint32_t section_index = section_va >> 20;
    memory.write_word32(0x00800000u | (3u << 10) | 2u,
                        cp15.ttbr0 + section_index * 4);
    assert(ARMv7MMU::translate(section_va, ARMv7MMU::Access::Read, cp15, memory) == 0x00823456u);
    assert(ARMv7MMU::translate(section_va, ARMv7MMU::Access::Write, cp15, memory) == 0x00823456u);

    // Coarse table and small page mapping.
    const uint32_t page_va = 0x12345067;
    const uint32_t l1_address = cp15.ttbr0 + ((page_va >> 20) * 4);
    memory.write_word32(0x5000u | 1u | (0u << 5), l1_address);
    const uint32_t l2_address = 0x5000u + (((page_va >> 12) & 0xFFu) * 4);
    memory.write_word32(0x9000u | (3u << 4) | 2u, l2_address);
    assert(ARMv7MMU::translate(page_va, ARMv7MMU::Access::Execute, cp15, memory) == 0x9067u);

    // Permission and translation faults retain their architected reason.
    memory.write_word32(0x00800000u | (1u << 10) | 2u,
                        cp15.ttbr0 + section_index * 4); // privileged RW, user none
    bool permission_fault = false;
    try { ARMv7MMU::translate(section_va, ARMv7MMU::Access::Read, cp15, memory, false); }
    catch (const MemoryAccessError& error) {
        permission_fault = error.kind() == MemoryAccessError::Kind::TranslationFault &&
                           error.reason() == TranslationFaultReason::PermissionFaultSection;
    }
    assert(permission_fault);

    CP15State registers;
    registers.write(15, 0, 1, 0, 0, 0x1001);
    registers.write(15, 0, 2, 0, 1, 0x2000);
    registers.write(15, 0, 13, 0, 3, 0xCAFE);
    assert(registers.read(15, 0, 1, 0, 0) == 0x1001);
    assert(registers.read(15, 0, 2, 0, 1) == 0x2000);
    assert(registers.read(15, 0, 13, 0, 3) == 0xCAFE);
    assert(CP15State::is_cache_maintenance(15, 0, 7, 10));

    std::cout << "MMU and CP15 tests passed.\n";
    return 0;
}
