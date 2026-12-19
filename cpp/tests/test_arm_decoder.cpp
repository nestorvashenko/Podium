#include "arm_instruction.h"
#include <cassert>
#include <cstdint>
#include <iostream>

using namespace podium::emulator;

// Build an ARM data-processing register operand2 word:
// cond(4) 0001 I(1) 0000 opcode(4) S(1) Rn(4) Rd(4) 0000 shift(5) shift_type(2) Rm(4)
uint32_t make_dp_reg(uint32_t cond, DataProcessingOp op, bool set_flags,
                     int rn, int rd, int rm, ShiftType st, uint8_t sa) {
    uint32_t w = cond << 28;
    // I=0 (register operand) — bit25 already 0
    w |= static_cast<uint32_t>(op) << 21;
    w |= (set_flags ? 1u : 0u) << 20;
    w |= static_cast<uint32_t>(rn) << 16;
    w |= static_cast<uint32_t>(rd) << 12;
    w |= sa << 7;
    w |= static_cast<uint32_t>(st) << 5;
    w |= static_cast<uint32_t>(rm);
    return w;
}

// ADD r0, r1, r2  => cond=1110(AL), op=0100(Add), S=0, Rn=1, Rd=0, Rm=2, LSL #0
uint32_t add_r0_r1_r2() {
    return make_dp_reg(0b1110, DataProcessingOp::Add, false, 1, 0, 2, ShiftType::LSL, 0);
}

// MOV r0, #1  => cond=1110, op=1101(Mov), S=0, Rn=xxxx, Rd=0, imm8=1, rotate=0
uint32_t mov_r0_1() {
    uint32_t w = 0b1110u << 28;
    w |= 0b0001u << 25; // I=1
    w |= static_cast<uint32_t>(DataProcessingOp::Mov) << 21;
    w |= 0u << 20; // S=0
    w |= 0b1111u << 16; // Rn ignored
    w |= 0u << 12; // Rd=0
    w |= 0u << 8; // rotate 0
    w |= 1u; // imm8=1
    return w;
}

// LDR r0, [r1, #4]
uint32_t ldr_r0_r1_4() {
    uint32_t w = 0b1110u << 28;     // cond=1110 (AL)
    w |= 0b01u << 26;               // [27:26]=01 load/store
    w |= 0b0u << 25;                // I=0 immediate offset
    w |= 0b1u << 24;                // P=1 pre-indexed
    w |= 0b1u << 23;                // U=1 add
    w |= 0b0u << 22;                // B=0 word
    w |= 0b0u << 21;                // W=0 no writeback
    w |= 0b1u << 20;                // L=1 load
    w |= 1u << 16;                  // Rn=1
    w |= 0u << 12;                  // Rd=0
    w |= 4u;                        // imm12=4
    return w;
}

// B #0x100  => cond=1110, [27:26]=10, [25]=1, link=0, imm24=0x40 (0x100/4)
uint32_t branch_0x100() {
    uint32_t w = 0b1110u << 28;
    w |= 0b10u << 26; // [27:26]=10
    w |= 0b1u << 25; // [25]=1 (branch)
    w |= 0b0u << 24; // link=0
    w |= 0x40u; // imm24 = 0x100 >> 2 = 0x40
    return w;
}

// SVC #0 => cond=1110, [27:24]=1111, imm24=0
uint32_t svc_0() {
    uint32_t w = 0b1110u << 28;
    w |= 0x0Fu << 24; // [27:24]=1111
    w |= 0u; // imm24=0
    return w;
}

// MRS r0, CPSR => cond=1110, [27:24]=0000 (data processing class but !S && isComparison), [23:20]=0x1? 
// MRS: cond(4) 0001 0000 1111 0000 0000 0000 Rd(4) 0000 0000
// bits[27:20] = 00010000, bit22=0 (CPSR), bit21=0 (MRS), [19:16]=1111, [11:0]=000000000000
uint32_t mrs_r0_cpsr() {
    uint32_t w = 0b1110u << 28;
    w |= 0b00010000u << 20; // [27:20]
    w |= 0b0u << 22; // R=0 (CPSR)
    w |= 0b0u << 21; // [21]=0 (MRS)
    w |= 0b1111u << 16; // [19:16]=1111
    w |= 0u << 12; // Rd=0
    return w;
}

int main() {
    // --- ADD r0, r1, r2 ---
    ARMInstruction inst = arm_decode(add_r0_r1_r2());
    assert(inst.type == ARMInstructionType::DataProcessing);
    assert(inst.condition == ARMCondition::Always);
    assert(inst.data_processing.op == DataProcessingOp::Add);
    assert(!inst.data_processing.set_flags);
    assert(inst.data_processing.rn == 1);
    assert(inst.data_processing.rd == 0);
    assert(inst.data_processing.operand2.type == ShifterOperandType::ShiftedRegister);
    assert(inst.data_processing.operand2.sr_rm == 2);

    // --- MOV r0, #1 ---
    inst = arm_decode(mov_r0_1());
    assert(inst.type == ARMInstructionType::DataProcessing);
    assert(inst.data_processing.op == DataProcessingOp::Mov);
    assert(inst.data_processing.operand2.type == ShifterOperandType::Immediate);
    assert(inst.data_processing.operand2.imm_value == 1);

    // --- LDR r0, [r1, #4] ---
    inst = arm_decode(ldr_r0_r1_4());
    assert(inst.type == ARMInstructionType::LoadStore);
    assert(inst.load_store.is_load == true);
    assert(inst.load_store.is_byte == false);
    assert(inst.load_store.rn == 1);
    assert(inst.load_store.rd == 0);
    assert(inst.load_store.offset.type == HalfwordTransferOffsetType::Immediate);
    assert(inst.load_store.offset.immediate == 4);

    // --- B #0x100 ---
    inst = arm_decode(branch_0x100());
    assert(inst.type == ARMInstructionType::Branch);
    assert(inst.branch.link == false);
    assert(inst.branch.signed_offset == 0x100);

    // --- SVC #0 ---
    inst = arm_decode(svc_0());
    assert(inst.type == ARMInstructionType::SupervisorCall);
    assert(inst.supervisor_call.immediate == 0);

    // --- MRS r0, CPSR ---
    inst = arm_decode(mrs_r0_cpsr());
    assert(inst.type == ARMInstructionType::MoveFromStatusRegister);
    assert(inst.move_from_status_register.rd == 0);
    assert(!inst.move_from_status_register.is_spsr);

    std::cout << "All ARM decoder tests passed." << std::endl;
    return 0;
}
