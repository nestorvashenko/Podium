#include "arm_instruction.h"
#include "cpu.h"

#include <cstdint>

namespace podium {
namespace emulator {

//-----------------------------------------------------------------------------
// Bit helpers (mirror UInt32+Bits.swift)
//-----------------------------------------------------------------------------

static inline uint32_t bf(uint32_t word, int high, int low) {
    int width = high - low + 1;
    uint32_t mask = (width >= 32) ? 0xFFFFFFFFu : ((1u << width) - 1u);
    return (word >> low) & mask;
}

static inline bool bt(uint32_t word, int index) {
    return ((word >> index) & 1u) != 0u;
}

//-----------------------------------------------------------------------------
// ShifterOperand::resolve
//-----------------------------------------------------------------------------

ShifterOperand::Resolved ShifterOperand::resolve(const Registers& registers, bool current_carry) const {
    switch (type) {
        case ShifterOperandType::Immediate:
            return Resolved{ imm_value,
                imm_forced_carry_set ? imm_forced_carry_out : current_carry };

        case ShifterOperandType::ShiftedRegister: {
            uint32_t value = (sr_rm == Registers::PcIndex)
                ? registers.pc_for_operand_read()
                : registers[sr_rm];
            switch (sr_shift_type) {
                case ShiftType::LSL:
                    if (sr_shift_amount == 0)
                        return Resolved{ value, current_carry };
                    if (sr_shift_amount >= 32) {
                        bool carry = (sr_shift_amount == 32) && (value & 1u) != 0;
                        return Resolved{ 0, carry };
                    }
                    return Resolved{ value << sr_shift_amount,
                        ((value >> (32 - sr_shift_amount)) & 1u) != 0 };
                case ShiftType::LSR: {
                    uint32_t eff = sr_shift_amount == 0 ? 32u : sr_shift_amount;
                    if (eff >= 32u) {
                        bool carry = (eff == 32u) && (value & 0x80000000u) != 0;
                        return Resolved{ 0, carry };
                    }
                    return Resolved{ value >> eff,
                        ((value >> (eff - 1u)) & 1u) != 0 };
                }
                case ShiftType::ASR: {
                    uint32_t eff = sr_shift_amount == 0 ? 32u : sr_shift_amount;
                    int32_t signed_val = static_cast<int32_t>(value);
                    if (eff >= 32u) {
                        bool all_ones = signed_val < 0;
                        return Resolved{ all_ones ? 0xFFFFFFFFu : 0u, all_ones };
                    }
                    int32_t shifted = signed_val >> eff;
                    return Resolved{ static_cast<uint32_t>(static_cast<uint32_t>(shifted)),
                        ((value >> (eff - 1u)) & 1u) != 0 };
                }
                case ShiftType::ROR:
                    if (sr_shift_amount == 0) {
                        bool carry_out = (value & 1u) != 0;
                        uint32_t new_val = (value >> 1) | (current_carry ? 0x80000000u : 0);
                        return Resolved{ new_val, carry_out };
                    }
                    {
                        uint32_t amt = sr_shift_amount % 32;
                        uint32_t rotated = (value >> amt) | (value << (32 - amt));
                        return Resolved{ rotated, (rotated & 0x80000000u) != 0 };
                    }
            }
            break;
        }

        case ShifterOperandType::ShiftedRegisterByRegister: {
            uint32_t value = (srb_rm == Registers::PcIndex)
                ? registers.pc_for_operand_read()
                : registers[srb_rm];
            uint32_t amount = registers[srb_rs] & 0xFF;
            if (amount == 0)
                return Resolved{ value, current_carry };
            switch (srb_shift_type) {
                case ShiftType::LSL:
                    if (amount >= 32) {
                        bool carry = (amount == 32) && (value & 1u) != 0;
                        return Resolved{ 0, carry };
                    }
                    return Resolved{ value << amount,
                        ((value >> (32 - amount)) & 1u) != 0 };
                case ShiftType::LSR:
                    if (amount >= 32) {
                        bool carry = (amount == 32) && (value & 0x80000000u) != 0;
                        return Resolved{ 0, carry };
                    }
                    return Resolved{ value >> amount,
                        ((value >> (amount - 1u)) & 1u) != 0 };
                case ShiftType::ASR: {
                    int32_t signed_val = static_cast<int32_t>(value);
                    if (amount >= 32) {
                        bool all_ones = signed_val < 0;
                        return Resolved{ all_ones ? 0xFFFFFFFFu : 0u, all_ones };
                    }
                    int32_t shifted = signed_val >> amount;
                    return Resolved{ static_cast<uint32_t>(static_cast<uint32_t>(shifted)),
                        ((value >> (amount - 1u)) & 1u) != 0 };
                }
                case ShiftType::ROR: {
                    uint32_t amt = amount % 32;
                    uint32_t rotated = (value >> amt) | (value << (32 - amt));
                    return Resolved{ rotated, (rotated & 0x80000000u) != 0 };
                }
            }
            break;
        }
    }
    return Resolved{ 0, current_carry };
}

//-----------------------------------------------------------------------------
// ARMDecoder
//-----------------------------------------------------------------------------

namespace {

ARMCondition condition_from_bits(uint32_t bits) {
    unsigned v = static_cast<unsigned>(bits & 0xF);
    if (v > 15) v = 15;
    return static_cast<ARMCondition>(v);
}

uint32_t rotate_right(uint32_t value, uint32_t amount) {
    amount %= 32;
    if (amount == 0) return value;
    return (value >> amount) | (value << (32 - amount));
}

} // namespace

ARMInstruction arm_decode(uint32_t word) {
    uint32_t cond_bits = bf(word, 31, 28);
    ARMInstruction inst;
    inst.condition = condition_from_bits(cond_bits);

    if (cond_bits == 0b1111) {
        // Unconditional instruction extension space.
        if (bf(word, 27, 24) == 0b0101 && !bt(word, 21) && bt(word, 20) && bf(word, 15, 12) == 0b1111) {
            inst.type = ARMInstructionType::MemoryBarrier;
            return inst;
        }
        if ((word & 0x0E5FFFE0u) == 0x084D0500u) {
            inst.type = ARMInstructionType::StoreReturnState;
            inst.store_return_state.increment = bt(word, 23);
            inst.store_return_state.before = bt(word, 24);
            inst.store_return_state.writeback = bt(word, 21);
            inst.store_return_state.mode = bf(word, 4, 0);
            return inst;
        }
        if ((word & 0x0E50FFFFu) == 0x08100A00u) {
            inst.type = ARMInstructionType::ReturnFromException;
            inst.return_from_exception.increment = bt(word, 23);
            inst.return_from_exception.before = bt(word, 24);
            inst.return_from_exception.writeback = bt(word, 21);
            inst.return_from_exception.rn = static_cast<int>(bf(word, 19, 16));
            return inst;
        }
        if (bf(word, 27, 25) == 0b101) {
            uint32_t h = bt(word, 24) ? 1u : 0u;
            uint32_t imm24 = bf(word, 23, 0);
            int32_t sign_extended = static_cast<int32_t>(bt(word, 23) ? (imm24 | 0xFF000000u) : imm24);
            int32_t signed_offset = (sign_extended << 2) | static_cast<int32_t>(h ? 2 : 0);
            inst.type = ARMInstructionType::BranchLinkExchangeImmediate;
            inst.branch_link_exchange_imm.signed_offset = signed_offset;
            return inst;
        }
        if (bf(word, 27, 20) == 0b00010000) {
            uint32_t imod = bf(word, 19, 18);
            bool mmod = bt(word, 17);
            if (imod == 0b10 || imod == 0b11 || mmod) {
                inst.type = ARMInstructionType::ChangeProcessorState;
                inst.change_processor_state.enable = (imod == 0b10);
                inst.change_processor_state.affects_abort = bt(word, 8);
                inst.change_processor_state.affects_irq = bt(word, 7);
                inst.change_processor_state.affects_fiq = bt(word, 6);
                inst.change_processor_state.changes_mode = mmod;
                inst.change_processor_state.mode = bf(word, 4, 0);
                return inst;
            }
            inst.type = ARMInstructionType::Unsupported;
            return inst;
        }
        if (bf(word, 27, 8) == 0x57FF0u) {
            uint32_t barrier_kind = bf(word, 7, 4);
            if (barrier_kind == 0b0001 && bf(word, 3, 0) == 0xF) {
                inst.type = ARMInstructionType::ClearExclusive;
                return inst;
            }
            if (barrier_kind >= 0b0100 && barrier_kind <= 0b0110) {
                inst.type = ARMInstructionType::MemoryBarrier;
                return inst;
            }
            inst.type = ARMInstructionType::Unsupported;
            return inst;
        }
        if (bf(word, 31, 25) == 0b1111001) {
            inst.type = ARMInstructionType::Unsupported;
            return inst;
        }
        inst.type = ARMInstructionType::Unsupported;
        return inst;
    }

    switch (bf(word, 27, 26)) {
        case 0b00: {
            if (bf(word, 27, 4) == 0x12FFF1u || bf(word, 27, 4) == 0x12FFF3u) {
                inst.type = ARMInstructionType::BranchExchange;
                inst.branch_exchange.condition = inst.condition;
                inst.branch_exchange.link = (bf(word, 27, 4) == 0x12FFF3u);
                inst.branch_exchange.rm = static_cast<int>(bf(word, 3, 0));
                return inst;
            }
            if (bf(word, 27, 20) == 0b00110000 || bf(word, 27, 20) == 0b00110100) {
                uint32_t imm16 = (bf(word, 19, 16) << 12) | bf(word, 11, 0);
                inst.type = ARMInstructionType::MovWide;
                inst.mov_wide.condition = inst.condition;
                inst.mov_wide.is_top = bt(word, 22);
                inst.mov_wide.rd = static_cast<int>(bf(word, 15, 12));
                inst.mov_wide.imm16 = static_cast<uint16_t>(imm16);
                return inst;
            }

            bool immediate_operand = bt(word, 25);

            if (!immediate_operand && bt(word, 4) && bt(word, 7)) {
                uint32_t sh = bf(word, 6, 5);
                if (sh == 0) {
                    if (bf(word, 27, 24) == 0b0001 && bt(word, 23) && bt(word, 20) &&
                        bf(word, 11, 8) == 0b1111 && bf(word, 3, 0) == 0b1111) {
                        int rt = static_cast<int>(bf(word, 15, 12));
                        int rn = static_cast<int>(bf(word, 19, 16));
                        if (bf(word, 23, 21) == 0b101) {
                            inst.type = ARMInstructionType::LoadExclusiveDouble;
                            inst.load_exclusive_double.condition = inst.condition;
                            inst.load_exclusive_double.rt = rt;
                            inst.load_exclusive_double.rt2 = rt + 1;
                            inst.load_exclusive_double.rn = rn;
                            return inst;
                        }
                        int size = 0;
                        uint32_t sz = bf(word, 23, 21);
                        if (sz == 0b100) size = 4;
                        else if (sz == 0b110) size = 1;
                        else if (sz == 0b111) size = 2;
                        else { inst.type = ARMInstructionType::Unsupported; return inst; }
                        inst.type = ARMInstructionType::LoadExclusive;
                        inst.load_exclusive.condition = inst.condition;
                        inst.load_exclusive.rt = rt;
                        inst.load_exclusive.rn = rn;
                        inst.load_exclusive.size = size;
                        inst.load_exclusive.offset = 0;
                        return inst;
                    }
                    if (bf(word, 27, 24) == 0b0001 && bt(word, 23) && !bt(word, 20) &&
                        bf(word, 11, 4) == 0b11111001u) {
                        int rd = static_cast<int>(bf(word, 15, 12));
                        int rt = static_cast<int>(bf(word, 3, 0));
                        int rn = static_cast<int>(bf(word, 19, 16));
                        if (bf(word, 23, 21) == 0b101) {
                            inst.type = ARMInstructionType::StoreExclusiveDouble;
                            inst.store_exclusive_double.condition = inst.condition;
                            inst.store_exclusive_double.rd = rd;
                            inst.store_exclusive_double.rt = rt;
                            inst.store_exclusive_double.rt2 = rt + 1;
                            inst.store_exclusive_double.rn = rn;
                            return inst;
                        }
                        int size = 0;
                        uint32_t sz = bf(word, 23, 21);
                        if (sz == 0b100) size = 4;
                        else if (sz == 0b110) size = 1;
                        else if (sz == 0b111) size = 2;
                        else { inst.type = ARMInstructionType::Unsupported; return inst; }
                        inst.type = ARMInstructionType::StoreExclusive;
                        inst.store_exclusive.condition = inst.condition;
                        inst.store_exclusive.rd = rd;
                        inst.store_exclusive.rt = rt;
                        inst.store_exclusive.rn = rn;
                        inst.store_exclusive.size = size;
                        inst.store_exclusive.offset = 0;
                        return inst;
                    }
                    if (bf(word, 27, 24) == 0 && bf(word, 7, 4) == 0b1001) {
                        uint32_t op = bf(word, 23, 20);
                        MultiplyKind kind;
                        switch (op) {
                            case 0b0000: case 0b0001: kind = MultiplyKind::Mul; break;
                            case 0b0010: case 0b0011: kind = MultiplyKind::Mla; break;
                            case 0b0100: kind = MultiplyKind::Umaal; break;
                            case 0b0110: kind = MultiplyKind::Mls; break;
                            case 0b1000: case 0b1001: kind = MultiplyKind::Umull; break;
                            case 0b1010: case 0b1011: kind = MultiplyKind::Umlal; break;
                            case 0b1100: case 0b1101: kind = MultiplyKind::Smull; break;
                            case 0b1110: case 0b1111: kind = MultiplyKind::Smlal; break;
                            default: inst.type = ARMInstructionType::Undefined; return inst;
                        }
                        inst.type = ARMInstructionType::Multiply;
                        inst.multiply.condition = inst.condition;
                        inst.multiply.kind = kind;
                        inst.multiply.set_flags = (op & 1u) == 1u && kind != MultiplyKind::Umaal;
                        inst.multiply.rd = static_cast<int>(bf(word, 19, 16));
                        inst.multiply.ra = static_cast<int>(bf(word, 15, 12));
                        inst.multiply.rm = static_cast<int>(bf(word, 3, 0));
                        inst.multiply.rs = static_cast<int>(bf(word, 11, 8));
                        return inst;
                    }
                    inst.type = ARMInstructionType::Unsupported;
                    return inst;
                }
                bool is_load = bt(word, 20);

                HalfwordTransferOffset offset;
                if (bt(word, 22)) {
                    offset.type = HalfwordTransferOffsetType::Immediate;
                    offset.immediate = (bf(word, 11, 8) << 4) | bf(word, 3, 0);
                    offset.register_index = 0;
                } else {
                    if (bf(word, 11, 8) != 0) { inst.type = ARMInstructionType::Unsupported; return inst; }
                    offset.type = HalfwordTransferOffsetType::Register;
                    offset.immediate = 0;
                    offset.register_index = static_cast<int>(bf(word, 3, 0));
                }

                if (!is_load && (sh == 0b10 || sh == 0b11)) {
                    inst.type = ARMInstructionType::LoadStoreDual;
                    inst.load_store_dual.condition = inst.condition;
                    inst.load_store_dual.is_load = (sh == 0b10);
                    inst.load_store_dual.pre_indexed = bt(word, 24);
                    inst.load_store_dual.add_offset = bt(word, 23);
                    inst.load_store_dual.writeback = bt(word, 21);
                    inst.load_store_dual.rn = static_cast<int>(bf(word, 19, 16));
                    inst.load_store_dual.rt = static_cast<int>(bf(word, 15, 12));
                    inst.load_store_dual.offset = offset;
                    return inst;
                }

                HalfwordTransferKind kind;
                if (sh == 0b01) kind = HalfwordTransferKind::UnsignedHalfword;
                else if (sh == 0b10) kind = HalfwordTransferKind::SignedByte;
                else kind = HalfwordTransferKind::SignedHalfword;

                if (!is_load && kind != HalfwordTransferKind::UnsignedHalfword) {
                    inst.type = ARMInstructionType::Unsupported;
                    return inst;
                }

                inst.type = ARMInstructionType::HalfwordDataTransfer;
                inst.halfword_data_transfer.condition = inst.condition;
                inst.halfword_data_transfer.is_load = is_load;
                inst.halfword_data_transfer.kind = kind;
                inst.halfword_data_transfer.pre_indexed = bt(word, 24);
                inst.halfword_data_transfer.add_offset = bt(word, 23);
                inst.halfword_data_transfer.writeback = bt(word, 21);
                inst.halfword_data_transfer.rn = static_cast<int>(bf(word, 19, 16));
                inst.halfword_data_transfer.rd = static_cast<int>(bf(word, 15, 12));
                inst.halfword_data_transfer.offset = offset;
                return inst;
            }

            uint32_t op_field = bf(word, 24, 21);
            DataProcessingOp op;
            switch (op_field) {
                case 0b0000: op = DataProcessingOp::And; break;
                case 0b0001: op = DataProcessingOp::Eor; break;
                case 0b0010: op = DataProcessingOp::Sub; break;
                case 0b0011: op = DataProcessingOp::Rsb; break;
                case 0b0100: op = DataProcessingOp::Add; break;
                case 0b0101: op = DataProcessingOp::Adc; break;
                case 0b0110: op = DataProcessingOp::Sbc; break;
                case 0b0111: op = DataProcessingOp::Rsc; break;
                case 0b1000: op = DataProcessingOp::Tst; break;
                case 0b1001: op = DataProcessingOp::Teq; break;
                case 0b1010: op = DataProcessingOp::Cmp; break;
                case 0b1011: op = DataProcessingOp::Cmn; break;
                case 0b1100: op = DataProcessingOp::Orr; break;
                case 0b1101: op = DataProcessingOp::Mov; break;
                case 0b1110: op = DataProcessingOp::Bic; break;
                case 0b1111: op = DataProcessingOp::Mvn; break;
                default: inst.type = ARMInstructionType::Undefined; return inst;
            }

            bool set_flags = bt(word, 20);
            int rn = static_cast<int>(bf(word, 19, 16));
            int rd = static_cast<int>(bf(word, 15, 12));

            if (!set_flags && dpop_is_comparison(op)) {
                if (bf(word, 27, 20) == 0x16 && bf(word, 19, 16) == 0b1111 &&
                    bf(word, 11, 4) == 0b11110001u) {
                    inst.type = ARMInstructionType::Clz;
                    inst.clz.condition = inst.condition;
                    inst.clz.rd = rd;
                    inst.clz.rm = static_cast<int>(bf(word, 3, 0));
                    return inst;
                }
                if (!immediate_operand &&
                    ((bt(word, 7) && !bt(word, 4)) || bf(word, 7, 4) == 0b0101)) {
                    inst.type = ARMInstructionType::Unsupported;
                    return inst;
                }
                bool is_spsr = bt(word, 22);
                if (bt(word, 21)) {
                    uint8_t field_mask = static_cast<uint8_t>(bf(word, 19, 16));
                    if (immediate_operand && !is_spsr && field_mask == 0) {
                        if (bf(word, 15, 8) == 0xF0) {
                            uint16_t hint_field = static_cast<uint16_t>(bf(word, 7, 0));
                            ProcessorHint hint;
                            switch (hint_field) {
                                case 0: hint = ProcessorHint::Noop; break;
                                case 1: hint = ProcessorHint::Yield; break;
                                case 2: hint = ProcessorHint::WaitForEvent; break;
                                case 3: hint = ProcessorHint::WaitForInterrupt; break;
                                case 4: hint = ProcessorHint::SendEvent; break;
                                default: inst.type = ARMInstructionType::Unsupported; return inst;
                            }
                            inst.type = ARMInstructionType::Hint;
                            inst.hint.condition = inst.condition;
                            inst.hint.hint = hint;
                            return inst;
                        }
                        inst.type = ARMInstructionType::Unsupported;
                        return inst;
                    }
                    inst.type = ARMInstructionType::MoveToStatusRegister;
                    inst.move_to_status_register.condition = inst.condition;
                    inst.move_to_status_register.is_spsr = is_spsr;
                    inst.move_to_status_register.field_mask = field_mask;
                    if (immediate_operand) {
                        uint32_t rotate_amount = bf(word, 11, 8) * 2;
                        uint32_t imm8 = bf(word, 7, 0);
                        uint32_t rotated = rotate_right(imm8, rotate_amount);
                        inst.move_to_status_register.source.type = MSRSourceType::Immediate;
                        inst.move_to_status_register.source.immediate = rotated;
                        inst.move_to_status_register.source.register_index = 0;
                    } else {
                        if (bf(word, 11, 4) != 0) { inst.type = ARMInstructionType::Unsupported; return inst; }
                        inst.move_to_status_register.source.type = MSRSourceType::Register;
                        inst.move_to_status_register.source.register_index = static_cast<int>(bf(word, 3, 0));
                        inst.move_to_status_register.source.immediate = 0;
                    }
                    return inst;
                } else {
                    if (immediate_operand || bf(word, 19, 16) != 0b1111 || bf(word, 11, 0) != 0) {
                        inst.type = ARMInstructionType::Unsupported;
                        return inst;
                    }
                    inst.type = ARMInstructionType::MoveFromStatusRegister;
                    inst.move_from_status_register.condition = inst.condition;
                    inst.move_from_status_register.is_spsr = is_spsr;
                    inst.move_from_status_register.rd = rd;
                    return inst;
                }
            }

            ShifterOperand operand2;
            if (immediate_operand) {
                uint32_t rotate_amount = bf(word, 11, 8) * 2;
                uint32_t imm8 = bf(word, 7, 0);
                uint32_t rotated = rotate_right(imm8, rotate_amount);
                bool forced_set = (rotate_amount != 0);
                bool forced_carry = forced_set ? ((rotated & 0x80000000u) != 0) : false;
                operand2 = ShifterOperand::immediate(rotated, forced_set, forced_carry);
            } else {
                if (bt(word, 4)) {
                    if (bt(word, 7)) { inst.type = ARMInstructionType::Unsupported; return inst; }
                    uint32_t st = bf(word, 6, 5);
                    ShiftType shift_type;
                    switch (st) {
                        case 0b00: shift_type = ShiftType::LSL; break;
                        case 0b01: shift_type = ShiftType::LSR; break;
                        case 0b10: shift_type = ShiftType::ASR; break;
                        case 0b11: shift_type = ShiftType::ROR; break;
                        default: inst.type = ARMInstructionType::Unsupported; return inst;
                    }
                    operand2 = ShifterOperand::shifted_register_by_register(
                        static_cast<int>(bf(word, 3, 0)), shift_type,
                        static_cast<int>(bf(word, 11, 8)));
                    inst.type = ARMInstructionType::DataProcessing;
                    inst.data_processing.condition = inst.condition;
                    inst.data_processing.op = op;
                    inst.data_processing.set_flags = set_flags;
                    inst.data_processing.rn = rn;
                    inst.data_processing.rd = rd;
                    inst.data_processing.operand2 = operand2;
                    return inst;
                }
                uint32_t st = bf(word, 6, 5);
                ShiftType shift_type;
                switch (st) {
                    case 0b00: shift_type = ShiftType::LSL; break;
                    case 0b01: shift_type = ShiftType::LSR; break;
                    case 0b10: shift_type = ShiftType::ASR; break;
                    case 0b11: shift_type = ShiftType::ROR; break;
                    default: inst.type = ARMInstructionType::Unsupported; return inst;
                }
                operand2 = ShifterOperand::shifted_register(
                    static_cast<int>(bf(word, 3, 0)), shift_type,
                    static_cast<uint8_t>(bf(word, 11, 7)));
            }

            inst.type = ARMInstructionType::DataProcessing;
            inst.data_processing.condition = inst.condition;
            inst.data_processing.op = op;
            inst.data_processing.set_flags = set_flags;
            inst.data_processing.rn = rn;
            inst.data_processing.rd = rd;
            inst.data_processing.operand2 = operand2;
            return inst;
        }

        case 0b01: {
            HalfwordTransferOffset offset;
            if (bt(word, 25)) {
                if (bt(word, 4)) {
                    inst.type = ARMInstructionType::Unsupported;
                    return inst;
                }
                offset.type = HalfwordTransferOffsetType::Register;
                offset.immediate = 0;
                offset.register_index = static_cast<int>(bf(word, 3, 0));
            } else {
                offset.type = HalfwordTransferOffsetType::Immediate;
                offset.immediate = bf(word, 11, 0);
                offset.register_index = 0;
            }

            inst.type = ARMInstructionType::LoadStore;
            inst.load_store.condition = inst.condition;
            inst.load_store.is_load = bt(word, 20);
            inst.load_store.is_byte = bt(word, 22);
            inst.load_store.pre_indexed = bt(word, 24);
            inst.load_store.add_offset = bt(word, 23);
            inst.load_store.writeback = bt(word, 21);
            inst.load_store.rn = static_cast<int>(bf(word, 19, 16));
            inst.load_store.rd = static_cast<int>(bf(word, 15, 12));
            inst.load_store.offset = offset;
            return inst;
        }

        case 0b10: {
            if (!bt(word, 25)) {
                inst.type = ARMInstructionType::BlockDataTransfer;
                inst.block_data_transfer.condition = inst.condition;
                inst.block_data_transfer.is_load = bt(word, 20);
                inst.block_data_transfer.pre_indexed = bt(word, 24);
                inst.block_data_transfer.add_offset = bt(word, 23);
                inst.block_data_transfer.writeback = bt(word, 21);
                inst.block_data_transfer.rn = static_cast<int>(bf(word, 19, 16));
                inst.block_data_transfer.register_list = static_cast<uint16_t>(bf(word, 15, 0));
                inst.block_data_transfer.user_registers = bt(word, 22);
                return inst;
            }
            uint32_t imm24 = bf(word, 23, 0);
            int32_t sign_extended = static_cast<int32_t>(bt(word, 23) ? (imm24 | 0xFF000000u) : imm24);
            int32_t signed_offset = sign_extended << 2;
            inst.type = ARMInstructionType::Branch;
            inst.branch.condition = inst.condition;
            inst.branch.link = bt(word, 24);
            inst.branch.signed_offset = signed_offset;
            return inst;
        }

        default: {
            if (bf(word, 27, 25) == 0b110 && bf(word, 11, 9) == 0b101) {
                inst.type = ARMInstructionType::Unsupported;
                return inst;
            }
            if (bf(word, 27, 24) == 0b1111) {
                inst.type = ARMInstructionType::SupervisorCall;
                inst.supervisor_call.condition = inst.condition;
                inst.supervisor_call.immediate = bf(word, 23, 0);
                return inst;
            }
            if (bf(word, 27, 24) == 0b1110 && !bt(word, 4) && bf(word, 11, 9) == 0b101) {
                inst.type = ARMInstructionType::Unsupported;
                return inst;
            }
            if (bf(word, 27, 24) == 0b1110 && bt(word, 4)) {
                inst.type = ARMInstructionType::CoprocessorRegisterTransfer;
                inst.coprocessor_register_transfer.condition = inst.condition;
                inst.coprocessor_register_transfer.is_load = bt(word, 20);
                inst.coprocessor_register_transfer.coprocessor = static_cast<int>(bf(word, 11, 8));
                inst.coprocessor_register_transfer.opc1 = static_cast<int>(bf(word, 23, 21));
                inst.coprocessor_register_transfer.rt = static_cast<int>(bf(word, 15, 12));
                inst.coprocessor_register_transfer.crn = static_cast<int>(bf(word, 19, 16));
                inst.coprocessor_register_transfer.crm = static_cast<int>(bf(word, 3, 0));
                inst.coprocessor_register_transfer.opc2 = static_cast<int>(bf(word, 7, 5));
                return inst;
            }
            inst.type = ARMInstructionType::Unsupported;
            return inst;
        }
    }
}

} // namespace emulator
} // namespace podium
