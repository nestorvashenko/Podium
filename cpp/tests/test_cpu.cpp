#include "memory.h"
#include "cpu.h"
#include <cassert>
#include <cstring>
#include <iostream>

using namespace podium::emulator;

int main() {
    // --- ALU (ported from ALUTests.swift) ---

    AluAddResult r = ALU::add(5, 3);
    assert(r.value == 8);
    assert(!r.carry_out);
    assert(!r.overflow);

    r = ALU::add(0xFFFFFFFFu, 1u);
    assert(r.value == 0);
    assert(r.carry_out);
    assert(!r.overflow);

    r = ALU::add(0x7FFFFFFFu, 1u);
    assert(r.value == 0x80000000u);
    assert(!r.carry_out);
    assert(r.overflow);

    r = ALU::subtract(5, 3);
    assert(r.value == 2);
    assert(r.carry_out);
    assert(!r.overflow);

    r = ALU::subtract(3, 5);
    assert(r.value == 0xFFFFFFFEu); // -2
    assert(!r.carry_out);
    assert(!r.overflow);

    r = ALU::subtract(0x80000000u, 1u);
    assert(r.value == 0x7FFFFFFFu);
    assert(r.carry_out);
    assert(r.overflow);

    r = ALU::add_with_carry(1, 1, true);
    assert(r.value == 3);

    r = ALU::subtract_with_carry(5, 3, true);
    assert(r.value == ALU::subtract(5, 3).value);

    r = ALU::subtract(0x80000000u, 0u);
    assert(r.value == 0x80000000u);
    assert(r.carry_out);
    assert(!r.overflow);

    r = ALU::subtract(0x80000005u, 5u);
    assert(r.value == 0x80000000u);
    assert(!r.overflow);

    r = ALU::subtract(0x80000000u, 1u);
    assert(r.value == 0x7FFFFFFFu);
    assert(r.carry_out);
    assert(r.overflow);

    r = ALU::add_with_carry(0x7FFFFFFFu, 0, true);
    assert(r.value == 0x80000000u);
    assert(r.overflow);
    assert(!r.carry_out);

    r = ALU::add_with_carry(0xFFFFFFFFu, 0, true);
    assert(r.value == 0u);
    assert(r.carry_out);
    assert(!r.overflow);

    // --- CPSR ---
    CPSR cpsr;
    assert(cpsr.raw_value() == CPSR::ResetValue);
    assert(!cpsr.negative());
    assert(!cpsr.zero());
    assert(!cpsr.carry());
    assert(!cpsr.overflow());

    cpsr.set_zero(true);
    assert(cpsr.zero());
    cpsr.set_zero(false);
    assert(!cpsr.zero());

    cpsr.set_raw_value(0x80000000u);
    assert(cpsr.negative());
    assert(!cpsr.is_satisfied(ARMCondition::PositiveOrZero));

    // Condition evaluation: set Z=1 explicitly (bit 30)
    cpsr.set_raw_value(1u << 30);
    assert(cpsr.is_satisfied(ARMCondition::Equal));        // Z=1 -> EQ true
    assert(!cpsr.is_satisfied(ARMCondition::NotEqual));    // Z=1 -> NE false
    assert(cpsr.is_satisfied(ARMCondition::Always));
    assert(!cpsr.is_satisfied(ARMCondition::Never));

    cpsr.set_raw_value(0); // Z=0
    assert(!cpsr.is_satisfied(ARMCondition::Equal));
    assert(cpsr.is_satisfied(ARMCondition::NotEqual));

    cpsr.set_raw_value(1u << 29); // C=1
    assert(cpsr.is_satisfied(ARMCondition::CarrySet));
    assert(!cpsr.is_satisfied(ARMCondition::CarryClear));

    cpsr.set_raw_value(1u << 31); // N=1
    assert(cpsr.is_satisfied(ARMCondition::Negative));
    assert(!cpsr.is_satisfied(ARMCondition::PositiveOrZero));

    cpsr.set_raw_value(1u << 28); // V=1
    assert(cpsr.is_satisfied(ARMCondition::Overflow));
    assert(!cpsr.is_satisfied(ARMCondition::NoOverflow));

    // HI: C=1 && Z=0
    cpsr.set_raw_value((1u << 29)); // C=1, Z=0
    assert(cpsr.is_satisfied(ARMCondition::UnsignedHigher));
    assert(!cpsr.is_satisfied(ARMCondition::UnsignedLowerOrSame));

    // LS: C=0 || Z=1 — raw_value=0 gives C=0, so LS passes
    cpsr.set_raw_value(0);
    assert(!cpsr.is_satisfied(ARMCondition::UnsignedHigher));
    assert(cpsr.is_satisfied(ARMCondition::UnsignedLowerOrSame));

    // GE: N == V
    cpsr.set_raw_value(0); // N=0, V=0
    assert(cpsr.is_satisfied(ARMCondition::GreaterOrEqual));
    cpsr.set_raw_value(1u << 31); // N=1, V=0
    assert(!cpsr.is_satisfied(ARMCondition::GreaterOrEqual));
    cpsr.set_raw_value((1u << 31) | (1u << 28)); // N=1, V=1
    assert(cpsr.is_satisfied(ARMCondition::GreaterOrEqual));

    // --- Registers ---
    Registers regs;
    regs.set_pc(0x1000);
    assert(regs.pc() == 0x1000);
    assert(regs.pc_for_operand_read() == 0x1004);

    regs.set_sp(0x8000);
    assert(regs.sp() == 0x8000);

    regs.set_lr(0xABCD);
    assert(regs.lr() == 0xABCD);

    regs[0] = 0xDEADBEEFu;
    assert(regs[0] == 0xDEADBEEFu);

    regs.set_d(0, 0x1234567890ABCDEFULL);
    assert(regs.d(0) == 0x1234567890ABCDEFULL);
    regs.set_d(31, 0xFEDCBA9876543210ULL);
    assert(regs.d(31) == 0xFEDCBA9876543210ULL);

    regs.set_fpscr(0x12345678u);
    assert(regs.fpscr() == 0x12345678u);
    regs.set_fpexc(0x87654321u);
    assert(regs.fpexc() == 0x87654321u);

    regs.reset();
    assert(regs.pc() == 0);
    assert(regs[0] == 0);
    assert(regs.d(0) == 0);

    // Storage pointer stability
    uint32_t* st = regs.storage();
    st[5] = 0x12345678u;
    assert(regs[5] == 0x12345678u);

    std::cout << "All CPU tests passed." << std::endl;
    return 0;
}
