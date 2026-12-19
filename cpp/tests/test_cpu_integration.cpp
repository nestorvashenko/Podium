#include "memory.h"
#include "cpu.h"
#include "arm_instruction.h"
#include "arm7_cpu.h"
#include <cassert>
#include <cstdio>
#include <cstring>

using namespace podium::emulator;

// A trivial MemoryBus that's just a flat RAM array for testing.
class TestRAM : public MemoryBus {
public:
    std::vector<uint8_t> data;
    explicit TestRAM(size_t size) : data(size, 0) {}
    size_t length() const override { return data.size(); }
    uint8_t read_byte(uint32_t a) override { return data[a]; }
    uint16_t read_word16(uint32_t a) override { return MemoryBus::read_le16(data.data()+a); }
    uint32_t read_word32(uint32_t a) override { return MemoryBus::read_le32(data.data()+a); }
    void write_byte(uint8_t v, uint32_t a) override { data[a] = v; }
    void write_word16(uint16_t v, uint32_t a) override { MemoryBus::write_le16(data.data()+a, v); }
    void write_word32(uint32_t v, uint32_t a) override { MemoryBus::write_le32(data.data()+a, v); }
    void write_bytes(const uint8_t* b, size_t n, uint32_t a) override { std::memcpy(data.data()+a, b, n); }
    void read_bytes(uint8_t* out, size_t n, uint32_t a) override { std::memcpy(out, data.data()+a, n); }
};

// Build ARM: ADD r0, r1, r2  (AL, Add, S=0, Rn=1, Rd=0, Rm=2, LSL #0)
uint32_t arm_add_r0_r1_r2() {
    uint32_t w = 0b1110u << 28;        // cond=AL
    // [27:26]=00 (data processing), bit25=0 (I=0 register operand) — already 0
    w |= static_cast<uint32_t>(DataProcessingOp::Add) << 21;
    w |= 0u << 20;                     // S=0
    w |= 1u << 16;                     // Rn=1
    w |= 0u << 12;                     // Rd=0
    w |= 0u << 7;                      // shift 0
    w |= static_cast<uint32_t>(ShiftType::LSL) << 5;
    w |= 2u;                           // Rm=2
    return w;
}

// Build ARM: MOV r0, #1  (AL, Mov, S=0, Rn=ignored, Rd=0, imm8=1, rotate=0)
uint32_t arm_mov_r0_1() {
    uint32_t w = 0b1110u << 28;        // cond=AL
    w |= 0b0001u << 25;                // I=1 (immediate)
    w |= static_cast<uint32_t>(DataProcessingOp::Mov) << 21;
    w |= 0u << 20;                     // S=0
    w |= 0b1111u << 16;                // Rn ignored
    w |= 0u << 12;                     // Rd=0
    w |= 0u << 8;                      // rotate 0
    w |= 1u;                           // imm8=1
    return w;
}

// Build ARM: CMP r0, #0  (AL, Cmp, S=1)
uint32_t arm_cmp_r0_0() {
    uint32_t w = 0b1110u << 28;
    w |= 0b0001u << 25;                // I=1
    w |= static_cast<uint32_t>(DataProcessingOp::Cmp) << 21;
    w |= 1u << 20;                     // S=1
    w |= 0u << 16;                     // Rn=0
    w |= 0u << 12;                     // Rd ignored
    w |= 0u << 8;
    w |= 0u;                           // imm8=0
    return w;
}

// Build ARM: B +0x10  (AL, link=0, imm24 = 0x10>>2 = 4)
uint32_t arm_branch_plus_16() {
    uint32_t w = 0b1110u << 28;
    w |= 0b10u << 26;                  // [27:26]=10 branch
    w |= 0b1u << 25;                   // [25]=1
    w |= 0b0u << 24;                   // link=0
    w |= 4u;                           // imm24 = 4 -> target = pc+4 + 16 = pc+20
    return w;
}

int main() {
    TestRAM ram(65536);
    ARMv7CPU cpu(ram);

    // --- Test 1: MOV r0, #1 ---
    cpu.registers.set_pc(0x1000);
    uint32_t mov = arm_mov_r0_1();
    ram.write_word32(mov, 0x1000);
    cpu.step();
    assert(cpu.registers[0] == 1u);
    assert(cpu.registers.pc() == 0x1004);
    assert(cpu.lastError.kind == CPUError::Kind::None);
    printf("Test 1 (MOV r0,#1): PASS (r0=%u)\n", cpu.registers[0]);

    // --- Test 2: ADD r0, r1, r2 ---
    cpu.registers.set_pc(0x1004);
    cpu.registers[1] = 10;
    cpu.registers[2] = 20;
    uint32_t add = arm_add_r0_r1_r2();
    ram.write_word32(add, 0x1004);
    cpu.step();
    assert(cpu.registers[0] == 30u);
    assert(cpu.registers.pc() == 0x1008);
    printf("Test 2 (ADD r0,r1,r2): PASS (r0=%u)\n", cpu.registers[0]);

    // --- Test 3: CMP r0, #0 sets Z ---
    cpu.registers.set_pc(0x1008);
    cpu.registers[0] = 0;
    uint32_t cmp = arm_cmp_r0_0();
    ram.write_word32(cmp, 0x1008);
    printf("  CMP word = 0x%08x\n", cmp);
    fflush(stdout);
    cpu.step();
    printf("  After step: type=%d condition=%d zero=%d carry=%d lastError=%d pc=0x%x\n",
           (int)arm_decode(cmp).type, (int)arm_decode(cmp).condition,
           cpu.cpsr.zero() ? 1 : 0, cpu.cpsr.carry() ? 1 : 0,
           (int)cpu.lastError.kind, cpu.registers.pc());
    fflush(stdout);
    assert(cpu.cpsr.zero());
    printf("Test 3 (CMP r0,#0): PASS (Z=%d)\n", cpu.cpsr.zero() ? 1 : 0);

    // --- Test 4: Branch +16 ---
    cpu.registers.set_pc(0x100c);
    cpu.registers[0] = 99; // marker
    uint32_t br = arm_branch_plus_16();
    ram.write_word32(br, 0x100c);
    // Put a HALT-like instruction at target (0x100c + 4 + 16 = 0x1020)
    ram.write_word32(0xE7FF0000u, 0x1020); // B #0 (infinite loop - will be unsupported? Actually 0xE7FF0000 is B #0 -> branch to self)
    cpu.step();
    assert(cpu.registers.pc() == 0x1024u);
    printf("Test 4 (B +16): PASS (pc=0x%x)\n", cpu.registers.pc());

    // --- Test 5: Memory load/store ---
    cpu.registers.set_pc(0x1030);
    cpu.registers[1] = 0x2000; // address
    cpu.registers[0] = 0xDEADBEEFu;
    // STR r0, [r1]  -> cond=AL, [27:26]=01, I=0, P=1,U=1,B=0,W=0,L=0, Rn=1, Rd=0, imm12=0
    uint32_t str = 0b1110u << 28 | 0b01u << 26 | 0b0u << 25 | 0b1u << 24 | 0b1u << 23 | 0b0u << 22 | 0b0u << 21 | 0b0u << 20 | 1u << 16 | 0u << 12 | 0u;
    ram.write_word32(str, 0x1030);
    cpu.step();
    assert(cpu.lastError.kind == CPUError::Kind::None);
    assert(ram.read_word32(0x2000) == 0xDEADBEEFu);
    printf("Test 5 (STR r0,[r1]): PASS (mem[0x2000]=0x%x)\n", ram.read_word32(0x2000));

    // LDR r0, [r1] -> same but L=1
    cpu.registers.set_pc(0x1034);
    cpu.registers[0] = 0;
    uint32_t ldr = 0b1110u << 28 | 0b01u << 26 | 0b0u << 25 | 0b1u << 24 | 0b1u << 23 | 0b0u << 22 | 0b0u << 21 | 0b1u << 20 | 1u << 16 | 0u << 12 | 0u;
    ram.write_word32(ldr, 0x1034);
    cpu.step();
    assert(cpu.registers[0] == 0xDEADBEEFu);
    printf("Test 6 (LDR r0,[r1]): PASS (r0=0x%x)\n", cpu.registers[0]);

    // Thumb PC advances by the decoded instruction width and uses the
    // architectural current-instruction + 4 value for PC-relative ops.
    cpu.cpsr.set_thumb_state(true);
    cpu.registers.set_pc(0x1100);
    ram.write_word16(0x2007u, 0x1100); // MOV r0, #7
    cpu.step();
    assert(cpu.registers[0] == 7u && cpu.registers.pc() == 0x1102u);

    cpu.registers.set_pc(0x1200);
    ram.write_word16(0x4800u, 0x1200); // LDR r0, [PC, #0]
    ram.write_word32(0xAABBCCDDu, 0x1204);
    cpu.step();
    assert(cpu.registers[0] == 0xAABBCCDDu);

    cpu.registers.set_pc(0x1300);
    ram.write_word16(0xE001u, 0x1300); // B +2; target is instruction + 4 + 2
    cpu.step();
    assert(cpu.registers.pc() == 0x1306u);

    cpu.registers.set_pc(0x1400);
    cpu.registers[0] = 2;
    cpu.registers[1] = 3;
    cpu.cpsr.set_carry(true);
    ram.write_word16(0x4148u, 0x1400); // ADC r0, r1
    cpu.step();
    assert(cpu.registers[0] == 6u);

    cpu.registers.set_pc(0x1402);
    cpu.registers[0] = 6;
    cpu.cpsr.set_carry(true);
    ram.write_word16(0x4188u, 0x1402); // SBC r0, r1
    cpu.step();
    assert(cpu.registers[0] == 3u);

    cpu.registers.set_pc(0x1404);
    cpu.registers[0] = 3;
    cpu.registers[1] = 1;
    ram.write_word16(0x4088u, 0x1404); // LSL r0, r1
    cpu.step();
    assert(cpu.registers[0] == 6u);

    cpu.registers.set_pc(0x1500);
    ram.write_word16(0xA000u, 0x1500); // ADD r0, PC, #0
    cpu.step();
    assert(cpu.registers[0] == 0x1504u);

    cpu.cpsr.set_zero(false);
    cpu.registers[0] = 4;
    cpu.registers.set_pc(0x1510);
    ram.write_word16(0xBF08u, 0x1510); // IT EQ
    ram.write_word16(0x2009u, 0x1512); // MOV r0, #9, skipped
    cpu.step();
    cpu.step();
    assert(cpu.registers[0] == 4u);
    assert(cpu.lastError.kind == CPUError::Kind::None);

    // Thumb-2 wide branches fetch both halfwords and use PC = instruction + 4.
    cpu.registers.set_pc(0x2000);
    ram.write_word16(0xF004u, 0x2000);
    ram.write_word16(0xBF14u, 0x2002); // B.W, real-kernel encoding
    const ThumbInstruction wideBranch = thumb_decode(0xF004u, 0xBF14u);
    assert(static_cast<uint32_t>(wideBranch.branchWide.signed_offset) == 0x4E28u);
    cpu.step();
    assert(wideBranch.type == ThumbInstructionType::BranchWide);
    assert(cpu.registers.pc() == 0x2004u + static_cast<uint32_t>(wideBranch.branchWide.signed_offset));

    cpu.registers.set_pc(0x2100);
    cpu.cpsr.set_zero(true);
    ram.write_word16(0xF000u, 0x2100);
    ram.write_word16(0x84DDu, 0x2102); // BEQ.W, real-kernel encoding
    const ThumbInstruction conditionalWide = thumb_decode(0xF000u, 0x84DDu);
    assert(conditionalWide.branchWide.condition == ARMCondition::Equal);
    assert(static_cast<uint32_t>(conditionalWide.branchWide.signed_offset) == 0x9BAu);
    cpu.step();
    assert(conditionalWide.type == ThumbInstructionType::BranchWide);
    assert(cpu.registers.pc() == 0x2104u + static_cast<uint32_t>(conditionalWide.branchWide.signed_offset));

    cpu.registers.set_pc(0x2200);
    ram.write_word16(0xF578u, 0x2200);
    ram.write_word16(0xFB04u, 0x2202); // BL, real-kernel encoding
    const ThumbInstruction decodedBL = thumb_decode(0xF578u, 0xFB04u);
    assert(decodedBL.type == ThumbInstructionType::BranchLink && !decodedBL.branchLink.switches_to_arm);
    assert(static_cast<uint32_t>(decodedBL.branchLink.signed_offset) == 0xFFD78608u);
    cpu.step();
    assert(cpu.registers.lr() == 0x2205u && cpu.cpsr.thumb_state());

    cpu.registers.set_pc(0x2300);
    ram.write_word16(0xF5D1u, 0x2300);
    ram.write_word16(0xE99Eu, 0x2302); // BLX immediate, switch to ARM
    const ThumbInstruction decodedBLX = thumb_decode(0xF5D1u, 0xE99Eu);
    assert(decodedBLX.type == ThumbInstructionType::BranchLink && decodedBLX.branchLink.switches_to_arm);
    cpu.step();
    assert(cpu.registers.lr() == 0x2305u && !cpu.cpsr.thumb_state());
    assert((cpu.registers.pc() & 3u) == 0);

    cpu.cpsr.set_thumb_state(true);
    cpu.registers.set_pc(0x2400);
    ram.write_word16(0xF649u, 0x2400);
    ram.write_word16(0x6464u, 0x2402); // MOVW r4, #0x9e64
    ram.write_word16(0xF2C0u, 0x2404);
    ram.write_word16(0x0404u, 0x2406); // MOVT r4, #4
    const ThumbInstruction decodedMovw = thumb_decode(0xF649u, 0x6464u);
    const ThumbInstruction decodedMovt = thumb_decode(0xF2C0u, 0x0404u);
    assert(decodedMovw.type == ThumbInstructionType::MoveWide && !decodedMovw.movWide.is_top);
    assert(decodedMovw.movWide.rd == 4 && decodedMovw.movWide.imm16 == 0x9E64u);
    assert(decodedMovt.type == ThumbInstructionType::MoveWide && decodedMovt.movWide.is_top);
    assert(decodedMovt.movWide.rd == 4 && decodedMovt.movWide.imm16 == 4u);
    cpu.step();
    cpu.step();
    assert(cpu.registers[4] == 0x00049E64u);

    cpu.registers.set_pc(0x2500);
    cpu.registers[4] = 0x1000;
    ram.write_word16(0xF204u, 0x2500);
    ram.write_word16(0x40D4u, 0x2502); // ADDW r0, r4, #0x4d4
    ram.write_word16(0xF20Fu, 0x2504);
    ram.write_word16(0x0216u, 0x2506); // ADR r2, #0x16
    const ThumbInstruction addw = thumb_decode(0xF204u, 0x40D4u);
    const ThumbInstruction adr = thumb_decode(0xF20Fu, 0x0216u);
    assert(addw.type == ThumbInstructionType::AddWide && addw.addWide.imm12 == 0x4D4u);
    assert(adr.type == ThumbInstructionType::Adr && adr.adr.rd == 2 && adr.adr.imm12 == 0x16u);
    cpu.step();
    cpu.step();
    assert(cpu.registers[0] == 0x14D4u && cpu.registers[2] == 0x251Eu);

    cpu.registers.set_pc(0x2600);
    cpu.registers[0] = 0x6;
    cpu.registers[5] = 0x80000001u;
    ram.write_word16(0xF3C0u, 0x2600);
    ram.write_word16(0x0040u, 0x2602); // UBFX r0, r0, #1, #1
    ram.write_word16(0xF345u, 0x2604);
    ram.write_word16(0x0500u, 0x2606); // SBFX r5, r5, #0, #1
    ram.write_word16(0xF36Fu, 0x2608);
    ram.write_word16(0x000Bu, 0x260A); // BFC r0, #0, #12
    assert(thumb_decode(0xF3C0u, 0x0040u).type == ThumbInstructionType::BitFieldExtract);
    assert(thumb_decode(0xF345u, 0x0500u).bitFieldExtract.is_signed);
    assert(thumb_decode(0xF36Fu, 0x000Bu).type == ThumbInstructionType::BitFieldInsert);
    cpu.step();
    assert(cpu.registers[0] == 1u);
    cpu.step();
    assert(cpu.registers[5] == 0xFFFFFFFFu);
    cpu.registers[0] = 0xFFFFFFFFu;
    cpu.step();
    assert(cpu.registers[0] == 0xFFFFF000u);

    printf("\nAll integration tests passed!\n");
    return 0;
}
