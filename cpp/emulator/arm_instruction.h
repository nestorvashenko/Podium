#ifndef PODIUM_EMULATOR_ARM_INSTRUCTION_H
#define PODIUM_EMULATOR_ARM_INSTRUCTION_H

#include <cstdint>
#include <cstddef>

#include "cpu.h"

namespace podium {
namespace emulator {

class Registers;

// Forward declaration (defined in cpu.h)
enum class ARMCondition : uint8_t;

//=============================================================================
// ShiftType  (was ShifterOperand.swift)
//=============================================================================

enum class ShiftType : uint8_t {
    LSL = 0b00,
    LSR = 0b01,
    ASR = 0b10,
    ROR = 0b11,
};

//=============================================================================
// DataProcessingOp  (was ARMInstruction.swift)
//=============================================================================

enum class DataProcessingOp : uint8_t {
    And   = 0b0000,
    Eor   = 0b0001,
    Sub   = 0b0010,
    Rsb   = 0b0011,
    Add   = 0b0100,
    Adc   = 0b0101,
    Sbc   = 0b0110,
    Rsc   = 0b0111,
    Tst   = 0b1000,
    Teq   = 0b1001,
    Cmp   = 0b1010,
    Cmn   = 0b1011,
    Orr   = 0b1100,
    Mov   = 0b1101,
    Bic   = 0b1110,
    Mvn   = 0b1111,
};

static inline bool dpop_is_comparison(DataProcessingOp op) {
    switch (op) {
        case DataProcessingOp::Tst: case DataProcessingOp::Teq:
        case DataProcessingOp::Cmp: case DataProcessingOp::Cmn: return true;
        default: return false;
    }
}
static inline bool dpop_uses_rn(DataProcessingOp op) {
    switch (op) {
        case DataProcessingOp::Mov: case DataProcessingOp::Mvn: return false;
        default: return true;
    }
}
static inline bool dpop_is_logical(DataProcessingOp op) {
    switch (op) {
        case DataProcessingOp::And: case DataProcessingOp::Eor:
        case DataProcessingOp::Orr: case DataProcessingOp::Bic:
        case DataProcessingOp::Mov: case DataProcessingOp::Mvn:
        case DataProcessingOp::Tst: case DataProcessingOp::Teq: return true;
        default: return false;
    }
}

//=============================================================================
// ShifterOperand  (was ShifterOperand.swift)
//=============================================================================

enum class ShifterOperandType : uint8_t {
    Immediate,
    ShiftedRegister,
    ShiftedRegisterByRegister,
};

struct ShifterOperand {
    ShifterOperandType type;
    // Immediate
    uint32_t imm_value;
    bool imm_forced_carry_set;
    bool imm_forced_carry_out;
    // ShiftedRegister
    int sr_rm;
    ShiftType sr_shift_type;
    uint8_t sr_shift_amount;
    // ShiftedRegisterByRegister
    int srb_rm;
    ShiftType srb_shift_type;
    int srb_rs;

    ShifterOperand() : type(ShifterOperandType::Immediate), imm_value(0),
                       imm_forced_carry_set(false), imm_forced_carry_out(false),
                       sr_rm(0), sr_shift_type(ShiftType::LSL), sr_shift_amount(0),
                       srb_rm(0), srb_shift_type(ShiftType::LSL), srb_rs(0) {}

    static ShifterOperand immediate(uint32_t value, bool forced_carry_out_set, bool forced_carry_out) {
        ShifterOperand o;
        o.type = ShifterOperandType::Immediate;
        o.imm_value = value;
        o.imm_forced_carry_set = forced_carry_out_set;
        o.imm_forced_carry_out = forced_carry_out;
        return o;
    }

    static ShifterOperand shifted_register(int rm, ShiftType shift_type, uint8_t shift_amount) {
        ShifterOperand o;
        o.type = ShifterOperandType::ShiftedRegister;
        o.sr_rm = rm;
        o.sr_shift_type = shift_type;
        o.sr_shift_amount = shift_amount;
        return o;
    }

    static ShifterOperand shifted_register_by_register(int rm, ShiftType shift_type, int rs) {
        ShifterOperand o;
        o.type = ShifterOperandType::ShiftedRegisterByRegister;
        o.srb_rm = rm;
        o.srb_shift_type = shift_type;
        o.srb_rs = rs;
        return o;
    }

    struct Resolved {
        uint32_t value;
        bool carry_out;
    };

    Resolved resolve(const Registers& registers, bool current_carry) const;
};

//=============================================================================
// ARM instruction types
//=============================================================================

struct DataProcessingInstruction {
    ARMCondition condition;
    DataProcessingOp op;
    bool set_flags;
    int rn;
    int rd;
    ShifterOperand operand2;
};

struct BranchInstruction {
    ARMCondition condition;
    bool link;
    int32_t signed_offset;
};

struct BranchExchangeInstruction {
    ARMCondition condition;
    bool link;
    int rm;
};

struct BranchLinkExchangeImmediateInstruction {
    int32_t signed_offset;
};

struct BlockDataTransferInstruction {
    ARMCondition condition;
    bool is_load;
    bool pre_indexed;
    bool add_offset;
    bool writeback;
    int rn;
    uint16_t register_list;
    bool user_registers;
};

struct SupervisorCallInstruction {
    ARMCondition condition;
    uint32_t immediate;
};

struct StoreReturnStateInstruction {
    bool increment;
    bool before;
    bool writeback;
    uint32_t mode;
};

struct ReturnFromExceptionInstruction {
    bool increment;
    bool before;
    bool writeback;
    int rn;
};

enum class HalfwordTransferKind : uint8_t {
    UnsignedHalfword,
    SignedByte,
    SignedHalfword,
};

enum class HalfwordTransferOffsetType : uint8_t { Immediate, Register };

struct HalfwordTransferOffset {
    HalfwordTransferOffsetType type;
    uint32_t immediate;
    int register_index;
};

struct HalfwordDataTransferInstruction {
    ARMCondition condition;
    bool is_load;
    HalfwordTransferKind kind;
    bool pre_indexed;
    bool add_offset;
    bool writeback;
    int rn;
    int rd;
    HalfwordTransferOffset offset;
};

struct LoadStoreDualInstruction {
    ARMCondition condition;
    bool is_load;
    bool pre_indexed;
    bool add_offset;
    bool writeback;
    int rn;
    int rt;
    HalfwordTransferOffset offset;
};

struct LoadStoreInstruction {
    ARMCondition condition;
    bool is_load;
    bool is_byte;
    bool pre_indexed;
    bool add_offset;
    bool writeback;
    int rn;
    int rd;
    HalfwordTransferOffset offset;
};

struct MRSInstruction {
    ARMCondition condition;
    bool is_spsr;
    int rd;
};

enum class MSRSourceType : uint8_t { Register, Immediate };

struct MSRSource {
    MSRSourceType type;
    int register_index;
    uint32_t immediate;
};

struct MSRInstruction {
    ARMCondition condition;
    bool is_spsr;
    uint8_t field_mask;
    MSRSource source;
};

struct MovWideInstruction {
    ARMCondition condition;
    bool is_top;
    int rd;
    uint16_t imm16;
};

struct CoprocessorRegisterTransferInstruction {
    ARMCondition condition;
    bool is_load;
    int coprocessor;
    int opc1;
    int rt;
    int crn;
    int crm;
    int opc2;
};

struct ChangeProcessorStateInstruction {
    bool enable;
    bool affects_abort;
    bool affects_irq;
    bool affects_fiq;
    bool changes_mode;
    uint32_t mode;
};

struct UQSub8Instruction {
    ARMCondition condition;
    int rd;
    int rn;
    int rm;
};

struct ClzInstruction {
    ARMCondition condition;
    int rd;
    int rm;
};

enum class MultiplyKind : uint8_t {
    Mul, Mla, Mls,
    Umull, Umlal, Smull, Smlal, Umaal,
};

struct MultiplyInstruction {
    ARMCondition condition;
    MultiplyKind kind;
    bool set_flags;
    int rd;
    int ra;
    int rm;
    int rs;

    bool is_long() const {
        switch (kind) {
            case MultiplyKind::Mul: case MultiplyKind::Mla: case MultiplyKind::Mls: return false;
            default: return true;
        }
    }
};

struct LoadExclusiveInstruction {
    ARMCondition condition;
    int rt;
    int rn;
    int size;
    uint32_t offset;
};

struct StoreExclusiveInstruction {
    ARMCondition condition;
    int rd;
    int rt;
    int rn;
    int size;
    uint32_t offset;
};

struct LoadExclusiveDoubleInstruction {
    ARMCondition condition;
    int rt;
    int rt2;
    int rn;
};

struct StoreExclusiveDoubleInstruction {
    ARMCondition condition;
    int rd;
    int rt;
    int rt2;
    int rn;
};

struct RevInstruction {
    ARMCondition condition;
    int rd;
    int rm;
};

struct BitFieldInsertInstruction {
    ARMCondition condition;
    int rd;
    int source_register; // -1 if none
    int lsb;
    int width;
};

struct BitFieldExtractInstruction {
    ARMCondition condition;
    int rd;
    int rn;
    int lsb;
    int width;
};

enum class ProcessorHint : uint16_t {
    Noop = 0, Yield = 1, WaitForEvent = 2, WaitForInterrupt = 3, SendEvent = 4,
};

struct HintInstruction {
    ARMCondition condition;
    ProcessorHint hint;
};

//=============================================================================
// NEON / VFP / media instruction types (ported from the Swift decoders)
//=============================================================================

struct NEONModifiedImmediateInstruction {
    enum class Operation { Move, MoveNot, Orr, Bic };
    Operation operation = Operation::Move;
    int vd = 0;
    bool is_quad = false;
    uint64_t imm64 = 0;
};
struct VEORInstruction { int vd = 0, vn = 0, vm = 0; bool is_quad = false; };
struct VORRInstruction { int vd = 0, vn = 0, vm = 0; bool is_quad = false; };
struct VADDInstruction {
    enum class ElementSize { Bits8 = 0, Bits16 = 1, Bits32 = 2, Bits64 = 3 };
    ElementSize size = ElementSize::Bits8;
    int vd = 0, vn = 0, vm = 0;
    bool is_quad = false;
};
struct VEXTInstruction { int vd = 0, vn = 0, vm = 0; bool is_quad = false; int byte_offset = 0; };
struct VectorShiftImmediateInstruction {
    enum class Direction { Left, Right };
    Direction direction = Direction::Left;
    bool unsigned_op = false;
    int element_bits = 32;
    int shift_amount = 0;
    int vd = 0, vm = 0;
    bool is_quad = false;
};
struct VREVInstruction {
    enum class GroupSize { Bits64 = 0, Bits32 = 1, Bits16 = 2 };
    GroupSize group_size = GroupSize::Bits64;
    int element_bits = 8;
    int vd = 0, vm = 0;
    bool is_quad = false;
};
struct ElementLoadStoreInstruction {
    enum class Writeback { None, ByTransferSize, Register };
    bool is_load = false;
    int rn = 0;
    int first_register = 0;
    int register_count = 1;
    Writeback writeback = Writeback::None;
    int rm = 0; // register holding the writeback offset
};
struct ExtensionRegisterLoadStoreInstruction {
    enum class Addressing { Offset, IncrementAfter, DecrementBefore };
    ARMCondition condition = ARMCondition::Always;
    bool is_load = false;
    bool is_double = false;
    int rn = 0;
    int first_register = 0;
    int register_count = 1;
    int word_count = 1;
    Addressing addressing = Addressing::Offset;
    bool add_offset = true;       // for Addressing::Offset
    bool increment_writeback = false; // for Addressing::IncrementAfter
};
struct VFPTwoRegisterTransferInstruction {
    ARMCondition condition = ARMCondition::Always;
    bool to_core = false;
    bool is_double = false;
    int rt = 0;
    int rt2 = 0;
    int extension_register = 0;
};

/// A VFPv3 data-processing instruction. `d`, `n` and `m` are already
/// resolved as S or D indices, depending on the operation's precision.
struct VFPDataProcessingInstruction {
    enum class Operation : uint8_t {
        MultiplyAccumulate, Multiply, NegatedMultiply, Add, Subtract, Divide,
        MoveImmediate, Move, Absolute, Negate, SquareRoot, Compare,
        ConvertPrecision, ConvertFromInteger, ConvertToInteger,
    };
    ARMCondition condition = ARMCondition::Always;
    Operation operation = Operation::Move;
    bool is_double = false;
    bool negate_product = false;
    bool negate_accumulator = false;
    bool with_zero = false;       // VCMP with +0.0 as second operand
    bool convert_signed = false;  // VCVT to/from signed integer
    bool round_toward_zero = false; // VCVTR
    uint64_t immediate = 0;       // raw VFPExpandImm bits
    int d = 0, n = 0, m = 0;
};

/// NEON data processing, decoded by encoding family. `esize` is the
/// element size (the narrow size for widening/narrowing operations).
struct NEONInstruction {
    enum class SameOp : uint8_t {
        HalvingAdd, RoundingHalvingAdd, SaturatingAdd, HalvingSubtract, SaturatingSubtract,
        CompareGreater, CompareGreaterOrEqual,
        ShiftLeft, SaturatingShiftLeft, RoundingShiftLeft, SaturatingRoundingShiftLeft,
        Maximum, Minimum, AbsoluteDifference, AbsoluteDifferenceAccumulate,
        Add, Subtract, Test, CompareEqual,
        MultiplyAccumulate, MultiplySubtract, Multiply, PolynomialMultiply,
        PairwiseMaximum, PairwiseMinimum, PairwiseAdd,
        SaturatingDoublingMultiplyHigh, SaturatingRoundingDoublingMultiplyHigh,
        And, BitClear, Or, OrNot, ExclusiveOr, BitwiseSelect, BitwiseInsertIfTrue, BitwiseInsertIfFalse,
        FloatAdd, FloatSubtract, FloatPairwiseAdd, FloatAbsoluteDifference,
        FloatMultiplyAccumulate, FloatMultiplySubtract, FloatMultiply,
        FloatCompareEqual, FloatCompareGreaterOrEqual, FloatCompareGreater,
        FloatAbsoluteCompareGreaterOrEqual, FloatAbsoluteCompareGreater,
        FloatMaximum, FloatMinimum, FloatPairwiseMaximum, FloatPairwiseMinimum,
        FloatReciprocalStep, FloatReciprocalSquareRootStep,
    };
    enum class LongOp : uint8_t {
        Add, Subtract, AbsoluteDifferenceAccumulate, AbsoluteDifference,
        MultiplyAccumulate, MultiplySubtract, Multiply, PolynomialMultiply,
        SaturatingDoublingMultiply, SaturatingDoublingMultiplyAccumulate,
        SaturatingDoublingMultiplySubtract,
    };
    enum class WideOp : uint8_t { Add, Subtract };
    enum class NarrowHighOp : uint8_t { Add, RoundingAdd, Subtract, RoundingSubtract };
    enum class ByScalarOp : uint8_t {
        MultiplyAccumulate, MultiplySubtract, Multiply,
        FloatMultiplyAccumulate, FloatMultiplySubtract, FloatMultiply,
        MultiplyAccumulateLong, MultiplySubtractLong, MultiplyLong,
        SaturatingDoublingMultiplyAccumulateLong, SaturatingDoublingMultiplySubtractLong,
        SaturatingDoublingMultiplyLong,
        SaturatingDoublingMultiplyHigh, SaturatingRoundingDoublingMultiplyHigh,
    };
    enum class ShiftOp : uint8_t {
        ShiftRight, ShiftRightAccumulate, RoundingShiftRight, RoundingShiftRightAccumulate,
        ShiftRightInsert, ShiftLeft, ShiftLeftInsert,
        SaturatingShiftLeft, SaturatingShiftLeftUnsigned,
        ShiftRightNarrow, RoundingShiftRightNarrow, SaturatingShiftRightNarrow,
        SaturatingRoundingShiftRightNarrow, SaturatingShiftRightUnsignedNarrow,
        SaturatingRoundingShiftRightUnsignedNarrow, ShiftLeftLong,
    };
    enum class MiscOp : uint8_t {
        Reverse64, Reverse32, Reverse16,
        PairwiseAddLong, PairwiseAddAccumulateLong,
        CountLeadingSignBits, CountLeadingZeros, CountOnes, Not,
        SaturatingAbsolute, SaturatingNegate,
        CompareGreaterThanZero, CompareGreaterOrEqualZero, CompareEqualZero,
        CompareLessOrEqualZero, CompareLessThanZero,
        Absolute, Negate,
        Swap, Transpose, Unzip, Zip,
        MoveNarrow, SaturatingMoveNarrow, SaturatingMoveUnsignedNarrow,
        ShiftLeftLongByElementSize,
        ReciprocalEstimate, ReciprocalSquareRootEstimate,
        ConvertToFloat, ConvertFromFloat,
    };
    enum class Operation : uint8_t {
        Same, Long, Wide, NarrowHigh, ByScalar, Shift, Misc, TableLookup, DuplicateScalar,
    };

    Operation operation = Operation::Same;
    SameOp same = SameOp::Add;
    LongOp lon = LongOp::Add;
    WideOp wide = WideOp::Add;
    NarrowHighOp narrow = NarrowHighOp::Add;
    ByScalarOp by_scalar = ByScalarOp::Multiply;
    ShiftOp shift = ShiftOp::ShiftLeft;
    MiscOp misc = MiscOp::Not;
    int index = 0;      // by-scalar lane, shift amount, table length
    bool flag = false;  // misc `float` flag / table `extends`
    int esize = 8;
    bool unsigned_op = false;
    bool is_quad = false;
    int d = 0, n = 0, m = 0;
};

/// VLDn/VSTn structure load/store.
struct NEONStructureLoadStoreInstruction {
    enum class Form : uint8_t { Multiple, SingleLane, AllLanes };
    bool is_load = false;
    int elements = 1;
    int esize = 8;
    Form form = Form::Multiple;
    int form_registers = 1;  // multiple: register groups; allLanes: registers to write
    int spacing = 1;
    int lane_index = 0;
    int d = 0, rn = 0, rm = 15;
};

/// ARMv6 media / DSP integer instruction.
struct MediaInstruction {
    enum class ParallelOperation : uint8_t {
        Add16, AddSubtractExchange, SubtractAddExchange, Subtract16, Add8, Subtract8,
    };
    enum class ParallelKind : uint8_t {
        Signed, Saturating, Halving, Unsigned, UnsignedSaturating, UnsignedHalving,
    };
    enum class ExtendKind : uint8_t {
        SignedByte, SignedHalfword, SignedBytePair, UnsignedByte, UnsignedHalfword, UnsignedBytePair,
    };
    enum class Operation : uint8_t {
        Parallel, Extend, PackHalfword, Saturate, Saturate16, Select,
        Reverse16, ReverseSignedHalfword, ReverseBits,
        DualMultiply, MostSignificantMultiply, SumOfAbsoluteDifferences,
        HalfwordMultiply, SaturatingAdd, SignedBitFieldExtract,
    };

    ARMCondition condition = ARMCondition::Always;
    Operation operation = Operation::Parallel;
    ParallelOperation parallel_op = ParallelOperation::Add16;
    ParallelKind parallel_kind = ParallelKind::Signed;
    ExtendKind extend_kind = ExtendKind::SignedByte;
    int d = 0, a = 15, n = 0, m = 0;
    int rotation = 0, bits = 0, shift = 0, lsb = 0, width = 0;
    bool accumulate = false, top = false, arithmetic_right = false;
    bool signed_op = false, subtract = false, exchange = false;
    bool long_op = false, round = false, wide = false, n_top = false, m_top = false, doubling = false;
};

//=============================================================================
// ARMInstruction enum
//=============================================================================

enum class ARMInstructionType {
    DataProcessing,
    Branch,
    BranchExchange,
    BranchLinkExchangeImmediate,
    BlockDataTransfer,
    HalfwordDataTransfer,
    LoadStoreDual,
    LoadStore,
    MovWide,
    MoveFromStatusRegister,
    MoveToStatusRegister,
    CoprocessorRegisterTransfer,
    ChangeProcessorState,
    UQSub8,
    BitFieldInsert,
    BitFieldExtract,
    Multiply,
    Rev,
    Clz,
    LoadExclusive,
    StoreExclusive,
    LoadExclusiveDouble,
    StoreExclusiveDouble,
    Hint,
    SupervisorCall,
    StoreReturnState,
    ReturnFromException,
    MemoryBarrier,
    ClearExclusive,
    BitwiseExclusiveOr,
    NeonModifiedImmediate,
    BitwiseOr,
    IntegerAdd,
    VectorExtract,
    VectorShiftImmediate,
    ElementLoadStore,
    ReverseElements,
    ExtensionRegisterLoadStore,
    VFPTwoRegisterTransfer,
    VFPDataProcessing,
    Neon,
    Media,
    NeonStructureLoadStore,
    Unsupported,
    Undefined,
};

struct ARMInstruction {
    ARMInstructionType type;
    ARMCondition condition;

    DataProcessingInstruction data_processing;
    BranchInstruction branch;
    BranchExchangeInstruction branch_exchange;
    BranchLinkExchangeImmediateInstruction branch_link_exchange_imm;
    BlockDataTransferInstruction block_data_transfer;
    HalfwordDataTransferInstruction halfword_data_transfer;
    LoadStoreDualInstruction load_store_dual;
    LoadStoreInstruction load_store;
    MovWideInstruction mov_wide;
    MRSInstruction move_from_status_register;
    MSRInstruction move_to_status_register;
    CoprocessorRegisterTransferInstruction coprocessor_register_transfer;
    ChangeProcessorStateInstruction change_processor_state;
    UQSub8Instruction uqsub8;
    BitFieldInsertInstruction bit_field_insert;
    BitFieldExtractInstruction bit_field_extract;
    MultiplyInstruction multiply;
    RevInstruction rev;
    ClzInstruction clz;
    LoadExclusiveInstruction load_exclusive;
    StoreExclusiveInstruction store_exclusive;
    LoadExclusiveDoubleInstruction load_exclusive_double;
    StoreExclusiveDoubleInstruction store_exclusive_double;
    HintInstruction hint;
    SupervisorCallInstruction supervisor_call;
    StoreReturnStateInstruction store_return_state;
    ReturnFromExceptionInstruction return_from_exception;
    NEONModifiedImmediateInstruction neon_modified_immediate;
    VEORInstruction bitwise_exclusive_or;
    VORRInstruction bitwise_or;
    VADDInstruction integer_add;
    VEXTInstruction vector_extract;
    VectorShiftImmediateInstruction vector_shift_immediate;
    ElementLoadStoreInstruction element_load_store;
    VREVInstruction reverse_elements;
    ExtensionRegisterLoadStoreInstruction extension_register_load_store;
    VFPTwoRegisterTransferInstruction vfp_two_register_transfer;
    VFPDataProcessingInstruction vfp_data_processing;
    NEONInstruction neon;
    NEONStructureLoadStoreInstruction neon_structure_load_store;
    MediaInstruction media;

    ARMInstruction() : type(ARMInstructionType::Undefined), condition(ARMCondition::Always) {}
};

/// Decode the coprocessor/unconditional/NEON/media spaces that the basic
/// ARM decoder leaves as Unsupported. Returns an Unsupported instruction
/// when the word isn't recognised.
ARMInstruction arm_decode_extended(uint32_t word);

//=============================================================================
// ARMDecoder declaration
//=============================================================================

ARMInstruction arm_decode(uint32_t word);

} // namespace emulator
} // namespace podium

#endif // PODIUM_EMULATOR_ARM_INSTRUCTION_H
