#include "thumb_instruction.h"
#include "cpu.h"

#include <cstdint>

namespace podium {
namespace emulator {

static inline uint16_t bf16(uint16_t hw, int high, int low) {
    int width = high - low + 1;
    uint16_t mask = (width >= 16) ? 0xFFFFu : ((1u << width) - 1u);
    return static_cast<uint16_t>((hw >> low) & mask);
}

static inline bool bt16(uint16_t hw, int index) {
    return ((hw >> index) & 1u) != 0u;
}

ThumbInstruction thumb_decode(uint16_t hw0, uint16_t hw1) {
    ThumbInstruction inst;
    inst.thumbState = true;

    auto top5 = bf16(hw0, 15, 11);

    // 32-bit Thumb-2
    if (top5 == 0b11101 || top5 == 0b11110 || top5 == 0b11111) {
        // Thumb-2 branch/miscellaneous encodings (ARM DDI 0406C A5.3.5).
        if (top5 == 0b11110) {
            // MOVW/MOVT share the Thumb-2 plain-binary-immediate space.
            // The T bit (hw0[7]) selects whether the low or high half is written.
            if (!bt16(hw1, 15)) {
                const uint32_t op_field = bf16(hw0, 9, 4);
                const uint32_t rn = bf16(hw0, 3, 0);
                const uint32_t i = bt16(hw0, 10) ? 1u : 0u;
                const uint32_t imm3 = bf16(hw1, 14, 12);
                const uint32_t imm8 = bf16(hw1, 7, 0);
                const uint16_t imm12 = static_cast<uint16_t>((i << 11) | (imm3 << 8) | imm8);
                const int rd = static_cast<int>(bf16(hw1, 11, 8));
                if ((op_field & 0b110111u) == 0b100100u) {
                    const uint32_t imm16 = (bf16(hw0, 3, 0) << 12) |
                        ((bt16(hw0, 10) ? 1u : 0u) << 11) |
                        (bf16(hw1, 14, 12) << 8) | bf16(hw1, 7, 0);
                    inst.type = ThumbInstructionType::MoveWide;
                    inst.movWide.is_top = bt16(hw0, 7);
                    inst.movWide.rd = static_cast<int>(bf16(hw1, 11, 8));
                    inst.movWide.imm16 = static_cast<uint16_t>(imm16);
                    return inst;
                }
                if (op_field == 0b111100u || op_field == 0b110100u) {
                    const int lsb = static_cast<int>((imm3 << 2) | bf16(hw1, 7, 6));
                    const int width = static_cast<int>(bf16(hw1, 4, 0)) + 1;
                    inst.type = ThumbInstructionType::BitFieldExtract;
                    inst.bitFieldExtract.is_signed = op_field == 0b110100u;
                    inst.bitFieldExtract.rd = rd;
                    inst.bitFieldExtract.rn = static_cast<int>(rn);
                    inst.bitFieldExtract.lsb = lsb;
                    inst.bitFieldExtract.width = width;
                    return inst;
                }
                if (op_field == 0b100000u || op_field == 0b101010u) {
                    const bool subtract = op_field == 0b101010u;
                    if (rn == 0b1111u) {
                        inst.type = ThumbInstructionType::Adr;
                        inst.adr.subtract = subtract;
                        inst.adr.rd = rd;
                        inst.adr.imm12 = imm12;
                    } else {
                        inst.type = ThumbInstructionType::AddWide;
                        inst.addWide.subtract = subtract;
                        inst.addWide.rd = rd;
                        inst.addWide.rn = static_cast<int>(rn);
                        inst.addWide.imm12 = imm12;
                    }
                    return inst;
                }
                if (op_field == 0b110110u) {
                    const int msb = static_cast<int>(bf16(hw1, 4, 0));
                    const int lsb = static_cast<int>((imm3 << 2) | bf16(hw1, 7, 6));
                    if (msb < lsb) return inst;
                    inst.type = ThumbInstructionType::BitFieldInsert;
                    inst.bitFieldInsert.rd = rd;
                    inst.bitFieldInsert.source_register = rn == 0b1111u ? -1 : static_cast<int>(rn);
                    inst.bitFieldInsert.lsb = lsb;
                    inst.bitFieldInsert.width = msb - lsb + 1;
                    return inst;
                }
            }
            const unsigned branch_kind = bf16(hw1, 15, 14);
            if (branch_kind == 0b11) {
                const uint32_t s = bt16(hw0, 10) ? 1u : 0u;
                const uint32_t imm10 = bf16(hw0, 9, 0);
                const uint32_t j1 = bt16(hw1, 13) ? 1u : 0u;
                const uint32_t j2 = bt16(hw1, 11) ? 1u : 0u;
                const uint32_t i1 = 1u - (j1 ^ s);
                const uint32_t i2 = 1u - (j2 ^ s);
                uint32_t imm25 = (s << 24) | (i1 << 23) | (i2 << 22) |
                                 (imm10 << 12) | (bf16(hw1, 10, 0) << 1);
                if (s) imm25 -= 1u << 25;
                inst.type = ThumbInstructionType::BranchLink;
                inst.branchLink.switches_to_arm = !bt16(hw1, 12);
                inst.branchLink.signed_offset = static_cast<int32_t>(imm25);
                return inst;
            }
            if (branch_kind == 0b10 && bt16(hw1, 12)) {
                const uint32_t s = bt16(hw0, 10) ? 1u : 0u;
                const uint32_t imm10 = bf16(hw0, 9, 0);
                const uint32_t j1 = bt16(hw1, 13) ? 1u : 0u;
                const uint32_t j2 = bt16(hw1, 11) ? 1u : 0u;
                const uint32_t i1 = 1u - (j1 ^ s);
                const uint32_t i2 = 1u - (j2 ^ s);
                uint32_t imm25 = (s << 24) | (i1 << 23) | (i2 << 22) |
                                 (imm10 << 12) | (bf16(hw1, 10, 0) << 1);
                if (s) imm25 -= 1u << 25;
                inst.type = ThumbInstructionType::BranchWide;
                inst.branchWide.condition = ARMCondition::Always;
                inst.branchWide.signed_offset = static_cast<int32_t>(imm25);
                return inst;
            }
            if (branch_kind == 0b10 && !bt16(hw1, 12)) {
                const unsigned cond = bf16(hw0, 9, 6);
                if (cond < 0b1110) {
                    const uint32_t s = bt16(hw0, 10) ? 1u : 0u;
                    uint32_t imm21 = (s << 20) | ((bt16(hw1, 11) ? 1u : 0u) << 19) |
                                     ((bt16(hw1, 13) ? 1u : 0u) << 18) |
                                     (bf16(hw0, 5, 0) << 12) | (bf16(hw1, 10, 0) << 1);
                    if (s) imm21 -= 1u << 21;
                    inst.type = ThumbInstructionType::BranchWide;
                    inst.branchWide.condition = static_cast<ARMCondition>(cond);
                    inst.branchWide.signed_offset = static_cast<int32_t>(imm21);
                    return inst;
                }
            }
        }
        inst.type = ThumbInstructionType::Unsupported;
        return inst;
    }

    // ---------- 16-bit ----------

    // Format 1: LSL/LSR/ASR Rd, Rm, #imm5
    if (bf16(hw0, 15, 13) == 0b000 && bf16(hw0, 12, 11) != 0b11) {
        ShiftType st;
        uint32_t op2 = bf16(hw0, 12, 11);
        if (op2 == 0b00) st = ShiftType::LSL;
        else if (op2 == 0b01) st = ShiftType::LSR;
        else st = ShiftType::ASR;
        inst.type = ThumbInstructionType::ShiftImmediate;
        inst.shiftImmediate.shiftType = st;
        inst.shiftImmediate.rd = static_cast<int>(bf16(hw0, 2, 0));
        inst.shiftImmediate.rm = static_cast<int>(bf16(hw0, 5, 3));
        inst.shiftImmediate.imm5 = static_cast<uint8_t>(bf16(hw0, 10, 6));
        return inst;
    }

    // Format 2: ADD/SUB Rd, Rn, Rm or #imm3
    if (bf16(hw0, 15, 11) == 0b00011) {
        ThumbAddSubInstruction asi;
        asi.rd = static_cast<int>(bf16(hw0, 2, 0));
        asi.rn = static_cast<int>(bf16(hw0, 5, 3));
        asi.isSub = bt16(hw0, 9);
        if (bt16(hw0, 10)) {
            asi.operand2 = ThumbAddSubInstruction::Operand2::Immediate;
            asi.data.immediate = bf16(hw0, 8, 6);
        } else {
            asi.operand2 = ThumbAddSubInstruction::Operand2::Register;
            asi.data.registerIndex = static_cast<int>(bf16(hw0, 8, 6));
        }
        inst.type = ThumbInstructionType::AddSub;
        inst.addSub = asi;
        return inst;
    }

    // Format 3: MOV/CMP/ADD/SUB Rd, #imm8
    if (bf16(hw0, 15, 13) == 0b001) {
        uint32_t op = bf16(hw0, 12, 11);
        ThumbImmediateOp iop;
        switch (op) {
            case 0b00: iop = ThumbImmediateOp::Mov; break;
            case 0b01: iop = ThumbImmediateOp::Cmp; break;
            case 0b10: iop = ThumbImmediateOp::Add; break;
            default: iop = ThumbImmediateOp::Sub; break;
        }
        inst.type = ThumbInstructionType::Immediate;
        inst.immediate.op = iop;
        inst.immediate.rdn = static_cast<int>(bf16(hw0, 10, 8));
        inst.immediate.imm8 = bf16(hw0, 7, 0);
        return inst;
    }

    // Format 4: two-register ALU
    if (bf16(hw0, 15, 10) == 0b010000) {
        ThumbAluInstruction ai;
        ai.op = static_cast<ThumbDataProcessingOp>(bf16(hw0, 9, 6));
        ai.rdn = static_cast<int>(bf16(hw0, 2, 0));
        ai.rm = static_cast<int>(bf16(hw0, 5, 3));
        inst.type = ThumbInstructionType::ALU;
        inst.alu = ai;
        return inst;
    }

    // Format 5: hi-register ADD/CMP/MOV, BX/BLX
    if (bf16(hw0, 15, 10) == 0b010001) {
        uint32_t opBits = bf16(hw0, 9, 8);
        bool h1 = bt16(hw0, 7);
        int rm = static_cast<int>(bf16(hw0, 6, 3));
        if (opBits == 0b11) {
            inst.type = ThumbInstructionType::HiRegister;
            inst.branchExchange.rm = rm;
            inst.branchExchange.link = h1;
            return inst;
        }
        // Hi-register ADD/CMP/MOV — not yet implemented.
        inst.type = ThumbInstructionType::Unsupported;
        return inst;
    }

    // Format 6: LDR Rd, [PC, #imm8*4]
    if (bf16(hw0, 15, 11) == 0b01001) {
        inst.type = ThumbInstructionType::LoadPCRelative;
        inst.loadPCRelative.rt = static_cast<int>(bf16(hw0, 10, 8));
        inst.loadPCRelative.offset = bf16(hw0, 7, 0) * 4;
        return inst;
    }

    // Formats 7/8: register-offset load/store
    if (bf16(hw0, 15, 12) == 0b0101) {
        ThumbLoadStoreRegisterOffsetInstruction lsro;
        lsro.op = static_cast<ThumbLoadStoreRegOffsetOp>(bf16(hw0, 11, 9));
        lsro.rd = static_cast<int>(bf16(hw0, 2, 0));
        lsro.rn = static_cast<int>(bf16(hw0, 5, 3));
        lsro.rm = static_cast<int>(bf16(hw0, 8, 6));
        inst.type = ThumbInstructionType::LoadStoreRegisterOffset;
        inst.loadStoreRegisterOffset = lsro;
        return inst;
    }

    // Format 9: LDR/STR [Rn, #imm5]
    if (bf16(hw0, 15, 13) == 0b011) {
        ThumbLoadStoreImmediateInstruction lsi;
        lsi.is_load = bt16(hw0, 11);
        lsi.size = bt16(hw0, 12) ? ThumbLoadStoreSize::Byte : ThumbLoadStoreSize::Word;
        lsi.rn = static_cast<int>(bf16(hw0, 5, 3));
        lsi.rt = static_cast<int>(bf16(hw0, 2, 0));
        lsi.offset = lsi.size == ThumbLoadStoreSize::Byte ? bf16(hw0, 10, 6) : bf16(hw0, 10, 6) * 4;
        inst.type = ThumbInstructionType::LoadStoreImmediate;
        inst.loadStoreImmediate = lsi;
        return inst;
    }

    // Format 10: LDRH/STRH [Rn, #imm5*2]
    if (bf16(hw0, 15, 12) == 0b1000) {
        ThumbLoadStoreImmediateInstruction lsi;
        lsi.is_load = bt16(hw0, 11);
        lsi.size = ThumbLoadStoreSize::Halfword;
        lsi.rn = static_cast<int>(bf16(hw0, 5, 3));
        lsi.rt = static_cast<int>(bf16(hw0, 2, 0));
        lsi.offset = bf16(hw0, 10, 6) * 2;
        inst.type = ThumbInstructionType::LoadStoreImmediate;
        inst.loadStoreImmediate = lsi;
        return inst;
    }

    // Format 11: SP-relative LDR/STR [SP, #imm8*4]
    if (bf16(hw0, 15, 12) == 0b1001) {
        ThumbLoadStoreImmediateInstruction lsi;
        lsi.is_load = bt16(hw0, 11);
        lsi.size = ThumbLoadStoreSize::Word;
        lsi.rn = 13; // SP
        lsi.rt = static_cast<int>(bf16(hw0, 10, 8));
        lsi.offset = bf16(hw0, 7, 0) * 4;
        inst.type = ThumbInstructionType::LoadStoreImmediate;
        inst.loadStoreImmediate = lsi;
        return inst;
    }

    // Format 12: ADD Rd, PC/SP, #imm8*4
    if (bf16(hw0, 15, 12) == 0b1010) {
        ThumbAddSubInstruction asi;
        asi.rd = static_cast<int>(bf16(hw0, 10, 8));
        asi.rn = bt16(hw0, 11) ? 13 : 15; // SP or PC
        asi.isSub = false;
        asi.operand2 = ThumbAddSubInstruction::Operand2::Immediate;
        asi.data.immediate = bf16(hw0, 7, 0) * 4;
        inst.type = ThumbInstructionType::AddSub;
        inst.addSub = asi;
        return inst;
    }

    // Format 15: LDMIA/STMIA
    if (bf16(hw0, 15, 11) == 0b11001) { // LDMIA
        ThumbBlockDataTransferInstruction bdt;
        bdt.is_load = true;
        bdt.is_increment = true;
        bdt.writeback = ((bf16(hw0, 7, 0) >> static_cast<int>(bf16(hw0, 10, 8))) & 1) == 0;
        bdt.rn = static_cast<int>(bf16(hw0, 10, 8));
        bdt.register_list = bf16(hw0, 7, 0);
        inst.type = ThumbInstructionType::BlockDataTransfer;
        inst.blockDataTransfer = bdt;
        return inst;
    }
    if (bf16(hw0, 15, 11) == 0b11000) { // STMIA
        ThumbBlockDataTransferInstruction bdt;
        bdt.is_load = false;
        bdt.is_increment = true;
        bdt.writeback = true;
        bdt.rn = static_cast<int>(bf16(hw0, 10, 8));
        bdt.register_list = bf16(hw0, 7, 0);
        inst.type = ThumbInstructionType::BlockDataTransfer;
        inst.blockDataTransfer = bdt;
        return inst;
    }

    // 1011-prefixed miscellaneous
    if (top5 == 0b10110 || top5 == 0b10111) {
        uint32_t sel = bf16(hw0, 11, 8);
        switch (sel) {
        case 0b0000: // ADD/SUB SP, #imm7*4
            inst.type = ThumbInstructionType::AdjustStack;
            inst.adjustStack.subtract = bt16(hw0, 7);
            inst.adjustStack.imm7 = bf16(hw0, 6, 0) * 4;
            return inst;
        case 0b0001: case 0b0011: case 0b1001: case 0b1011: // CBZ/CBNZ
            inst.type = ThumbInstructionType::CompareBranch;
            inst.compareBranch.branch_if_nonzero = bt16(hw0, 11);
            {
                uint32_t i = bt16(hw0, 9) ? 1u : 0u;
                uint32_t imm5 = bf16(hw0, 7, 3);
                inst.compareBranch.offset = (i << 6) | (imm5 << 1);
            }
            inst.compareBranch.rn = static_cast<int>(bf16(hw0, 2, 0));
            return inst;
        case 0b0010: // SXTH/SXTB/UXTH/UXTB
            inst.type = ThumbInstructionType::Extend;
            inst.extend.kind = static_cast<ThumbExtendKind>(bf16(hw0, 7, 6));
            inst.extend.rm = static_cast<int>(bf16(hw0, 5, 3));
            inst.extend.rd = static_cast<int>(bf16(hw0, 2, 0));
            return inst;
        case 0b0100: case 0b0101: // PUSH
            {
                ThumbPushPopInstruction ppi;
                ppi.is_load = false;
                uint16_t list = bf16(hw0, 7, 0);
                if (bt16(hw0, 8)) list |= (1u << 14); // LR
                ppi.register_list = list;
                inst.type = ThumbInstructionType::PushPop;
                inst.pushPop = ppi;
            }
            return inst;
        case 0b1100: case 0b1101: // POP
            {
                ThumbPushPopInstruction ppi;
                ppi.is_load = true;
                uint16_t list = bf16(hw0, 7, 0);
                if (bt16(hw0, 8)) list |= (1u << 15); // PC
                ppi.register_list = list;
                inst.type = ThumbInstructionType::PushPop;
                inst.pushPop = ppi;
            }
            return inst;
        case 0b1111: // IT / hint
            {
                uint8_t mask = static_cast<uint8_t>(bf16(hw0, 3, 0));
                if (mask == 0) {
                    uint16_t hint = static_cast<uint16_t>(bf16(hw0, 7, 4));
                    if (hint > 4) { inst.type = ThumbInstructionType::Unsupported; return inst; }
                    inst.type = ThumbInstructionType::Hint;
                    return inst;
                }
                inst.type = ThumbInstructionType::It;
                inst.it.first_condition = static_cast<uint8_t>(bf16(hw0, 7, 4));
                inst.it.mask = mask;
            }
            return inst;
        case 0b0110: // CPS (16-bit)
            if (bf16(hw0, 7, 5) == 0b011 && !bt16(hw0, 3)) {
                inst.type = ThumbInstructionType::Unsupported; // CPS is not executed yet.
                return inst;
            }
            inst.type = ThumbInstructionType::Unsupported;
            return inst;
        case 0b1010: // REV/REV16/REVSH
            inst.type = ThumbInstructionType::ReverseBytes;
            inst.reverseBytes.kind = static_cast<ThumbReverseBytesKind>(bf16(hw0, 7, 6));
            inst.reverseBytes.rd = static_cast<int>(bf16(hw0, 2, 0));
            inst.reverseBytes.rm = static_cast<int>(bf16(hw0, 5, 3));
            return inst;
        default:
            inst.type = ThumbInstructionType::Unsupported;
            return inst;
        }
    }

    // Format 16: conditional branch
    if (bf16(hw0, 15, 12) == 0b1101) {
        uint32_t condBits = bf16(hw0, 11, 8);
        if (condBits == 0b1111) { // SVC
            inst.type = ThumbInstructionType::Unsupported; // SVC handled separately
            return inst;
        }
        if (condBits == 0b1110) { inst.type = ThumbInstructionType::Undefined; return inst; }
        inst.type = ThumbInstructionType::ConditionalBranch;
        inst.condition = arm_condition_from_bits(condBits);
        int32_t imm8 = static_cast<int32_t>(bf16(hw0, 7, 0));
        if (imm8 & 0x80) imm8 |= 0xFFFFFF00;
        inst.conditionalBranch.condition = arm_condition_from_bits(condBits);
        inst.conditionalBranch.signed_offset = imm8 << 1;
        return inst;
    }

    // Format 18: unconditional branch
    if (top5 == 0b11100) {
        inst.type = ThumbInstructionType::Branch;
        int32_t imm11 = static_cast<int32_t>(bf16(hw0, 10, 0));
        if (imm11 & 0x400) imm11 |= 0xFFFFF800;
        inst.branch.signed_offset = imm11 << 1;
        return inst;
    }

    inst.type = ThumbInstructionType::Unsupported;
    return inst;
}

} // namespace emulator
} // namespace podium
