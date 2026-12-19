#ifndef PODIUM_EMULATOR_THUMB_INSTRUCTION_H
#define PODIUM_EMULATOR_THUMB_INSTRUCTION_H

#include <cstdint>
#include <cstddef>

#include "arm_instruction.h"
#include "cpu.h"

namespace podium {
namespace emulator {

//=============================================================================
// ThumbInstructionType / ThumbInstruction  (ported from ThumbDecoder.swift)
//=============================================================================

enum class ThumbInstructionType {
    ShiftImmediate,          // LSL/LSR/ASR Rd, Rm, #imm5
    AddSub,                  // ADD/SUB Rd, Rn, Rm / #imm3
    Immediate,               // MOV/CMP/ADD/SUB Rd, #imm8
    ALU,                     // two-register ALU (AND/EOR/ORR/BIC/MVN/etc.)
    HiRegister,              // ADD/CMP/MOV hi-register, BX/BLX
    LoadPCRelative,          // LDR Rd, [PC, #imm8*4]
    LoadStoreRegisterOffset, // STR/LDR/etc [Rn, Rm]
    LoadStoreImmediate,      // LDR/STR [Rn, #imm]
    BlockDataTransfer,       // LDMIA/STMIA, PUSH/POP
    AdjustStack,             // ADD/SUB SP, #imm7*4
    CompareBranch,           // CBZ/CBNZ
    Extend,                  // SXTH/SXTB/UXTH/UXTB
    PushPop,                 // PUSH/POP (variant of block data transfer)
    It,                      // IT block
    Hint,                    // NOP/YIELD/WFE/WFI/SEV
    ConditionalBranch,       // Bcond (16-bit)
    Branch,                  // B (unconditional, 16-bit)
    BranchWide,              // B.W (conditional or unconditional, 32-bit)
    BranchLink,              // BL/BLX immediate (32-bit)
    MoveWide,                // MOVW/MOVT (32-bit)
    AddWide,                 // ADDW/SUBW (32-bit)
    Adr,                     // ADR via ADDW/SUBW (32-bit)
    BitFieldExtract,         // UBFX/SBFX (32-bit)
    BitFieldInsert,          // BFI/BFC (32-bit)
    ReverseBytes,            // REV/REV16/REVSH
    Unsupported,
    Undefined,
};

enum class ThumbAddSubOp : uint8_t {
    Add = 0, Sub = 1,
};

enum class ThumbImmediateOp : uint8_t {
    Mov = 0b00, Cmp = 0b01, Add = 0b10, Sub = 0b11,
};

enum class ThumbDataProcessingOp : uint8_t {
    And  = 0b0000, Eor = 0b0001, Lsl = 0b0010, Lsr = 0b0011,
    Asr  = 0b0100, Adc = 0b0101, Sbc = 0b0110, Ror = 0b0111,
    Tst  = 0b1000, Neg = 0b1001, Cmp = 0b1010, Cmn = 0b1011,
    Orr  = 0b1100, Mul = 0b1101, Bic = 0b1110, Mvn = 0b1111,
};

enum class ThumbHiRegisterOp : uint8_t {
    Add = 0b00, Cmp = 0b01, Mov = 0b10, BxBlx = 0b11,
};

enum class ThumbLoadStoreRegOffsetOp : uint8_t {
    StrB = 0b000, StrH = 0b001, Str = 0b010,
    LdrSB = 0b100, LdrH = 0b101, Ldr = 0b110,
    LdrB = 0b111,
};

enum class ThumbLoadStoreSize : uint8_t { Byte, Halfword, Word };

enum class ThumbExtendKind : uint8_t { SXTB = 0, UXTB = 1, SXTH = 2, UXTH = 3 };

enum class ThumbReverseBytesKind : uint8_t { Rev = 0, Rev16 = 1, RevSH = 3 };

struct ThumbShiftImmediateInstruction {
    ShiftType shiftType;
    int rd;
    int rm;
    uint8_t imm5;
};

struct ThumbAddSubInstruction {
    enum class Operand2 { Immediate, Register };
    bool isSub;
    int rd;
    int rn;
    Operand2 operand2;
    union { uint32_t immediate; int registerIndex; } data;
};

struct ThumbImmediateInstruction {
    ThumbImmediateOp op;
    int rdn;
    uint32_t imm8;
};

struct ThumbAluInstruction {
    ThumbDataProcessingOp op;
    int rdn;
    int rm;
};

struct ThumbBranchExchangeInstruction {
    int rm;
    bool link;
};

struct ThumbLoadPCRelativeInstruction {
    int rt;
    uint32_t offset; // bytes, already *4
};

struct ThumbLoadStoreRegisterOffsetInstruction {
    ThumbLoadStoreRegOffsetOp op;
    int rd;
    int rn;
    int rm;
};

struct ThumbLoadStoreImmediateInstruction {
    bool is_load;
    ThumbLoadStoreSize size;
    int rn;
    int rt;
    uint32_t offset; // bytes
};

struct ThumbBlockDataTransferInstruction {
    bool is_load;
    bool is_increment;
    bool writeback;
    int rn;
    uint16_t register_list;
};

struct ThumbAdjustStackInstruction {
    bool subtract;
    uint32_t imm7; // bytes offset = imm7 * 4
};

struct ThumbCompareBranchInstruction {
    bool branch_if_nonzero;
    int rn;
    uint32_t offset; // bytes
};

struct ThumbExtendInstruction {
    ThumbExtendKind kind;
    int rm;
    int rd;
};

struct ThumbPushPopInstruction {
    bool is_load;
    uint16_t register_list;
};

struct ThumbItInstruction {
    uint8_t first_condition;
    uint8_t mask;
};

struct ThumbReverseBytesInstruction {
    ThumbReverseBytesKind kind;
    int rd;
    int rm;
};

struct ThumbConditionalBranchInstruction {
    ARMCondition condition;
    int32_t signed_offset; // bytes (imm8 << 1, sign-extended)
};

struct ThumbBranchInstruction {
    int32_t signed_offset; // bytes (imm11 << 1, sign-extended)
};

struct ThumbBranchWideInstruction {
    ARMCondition condition;
    int32_t signed_offset;
};

struct ThumbBranchLinkInstruction {
    bool switches_to_arm;
    int32_t signed_offset;
};

struct ThumbMovWideInstruction {
    bool is_top;
    int rd;
    uint16_t imm16;
};

struct ThumbAddWideInstruction { bool subtract; int rd; int rn; uint16_t imm12; };
struct ThumbAdrInstruction { bool subtract; int rd; uint16_t imm12; };
struct ThumbBitFieldExtractInstruction { bool is_signed; int rd; int rn; int lsb; int width; };
struct ThumbBitFieldInsertInstruction { int rd; int source_register; int lsb; int width; };

struct ThumbInstruction {
    ThumbInstructionType type;
    ARMCondition condition; // for conditional instructions
    bool thumbState;        // always true

    ThumbShiftImmediateInstruction shiftImmediate;
    ThumbAddSubInstruction addSub;
    ThumbImmediateInstruction immediate;
    ThumbAluInstruction alu;
    ThumbBranchExchangeInstruction branchExchange;
    ThumbLoadPCRelativeInstruction loadPCRelative;
    ThumbLoadStoreRegisterOffsetInstruction loadStoreRegisterOffset;
    ThumbLoadStoreImmediateInstruction loadStoreImmediate;
    ThumbBlockDataTransferInstruction blockDataTransfer;
    ThumbAdjustStackInstruction adjustStack;
    ThumbCompareBranchInstruction compareBranch;
    ThumbExtendInstruction extend;
    ThumbPushPopInstruction pushPop;
    ThumbItInstruction it;
    ThumbReverseBytesInstruction reverseBytes;
    ThumbConditionalBranchInstruction conditionalBranch;
    ThumbBranchInstruction branch;
    ThumbBranchWideInstruction branchWide;
    ThumbBranchLinkInstruction branchLink;
    ThumbMovWideInstruction movWide;
    ThumbAddWideInstruction addWide;
    ThumbAdrInstruction adr;
    ThumbBitFieldExtractInstruction bitFieldExtract;
    ThumbBitFieldInsertInstruction bitFieldInsert;

    ThumbInstruction() : type(ThumbInstructionType::Unsupported), condition(ARMCondition::Always), thumbState(true) {}
};

ThumbInstruction thumb_decode(uint16_t hw0, uint16_t hw1);

} // namespace emulator
} // namespace podium

#endif // PODIUM_EMULATOR_THUMB_INSTRUCTION_H
