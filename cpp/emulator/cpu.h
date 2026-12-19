#ifndef PODIUM_EMULATOR_CPU_H
#define PODIUM_EMULATOR_CPU_H

#include <cstdint>
#include <cstddef>
#include <array>
#include <memory>

namespace podium {
namespace emulator {

//=============================================================================
// ARMCondition  (was ARMCondition.swift)
//=============================================================================

enum class ARMCondition : uint8_t {
    Equal              = 0b0000, // EQ: Z == 1
    NotEqual           = 0b0001, // NE: Z == 0
    CarrySet           = 0b0010, // CS/HS: C == 1
    CarryClear         = 0b0011, // CC/LO: C == 0
    Negative           = 0b0100, // MI: N == 1
    PositiveOrZero     = 0b0101, // PL: N == 0
    Overflow           = 0b0110, // VS: V == 1
    NoOverflow         = 0b0111, // VC: V == 0
    UnsignedHigher     = 0b1000, // HI: C == 1 && Z == 0
    UnsignedLowerOrSame= 0b1001, // LS: C == 0 || Z == 1
    GreaterOrEqual     = 0b1010, // GE: N == V
    LessThan           = 0b1011, // LT: N != V
    GreaterThan        = 0b1100, // GT: Z == 0 && N == V
    LessOrEqual        = 0b1101, // LE: Z == 1 || N != V
    Always             = 0b1110, // AL
    Never              = 0b1111, // NV — reserved, treated as never-execute
};

inline ARMCondition arm_condition_from_bits(uint32_t bits) {
    unsigned v = static_cast<unsigned>(bits & 0xF);
    if (v > 15) v = 15;
    return static_cast<ARMCondition>(v);
}

//=============================================================================
// CPSR  (was CPSR.swift)
//=============================================================================

class CPSR {
public:
    static const uint32_t ResetValue = 0b10011; // SVC mode

    explicit CPSR(uint32_t raw_value = ResetValue) : raw_value_(raw_value) {}

    uint32_t raw_value() const { return raw_value_; }
    void set_raw_value(uint32_t v) { raw_value_ = v; }

    bool negative() const  { return (raw_value_ & (1u << 31)) != 0; }
    void set_negative(bool v) { set_bit(1u << 31, v); }

    /// !negative — ARM's PL condition.
    bool positive_or_zero() const { return !negative(); }

    bool zero() const      { return (raw_value_ & (1u << 30)) != 0; }
    void set_zero(bool v)  { set_bit(1u << 30, v); }

    bool carry() const     { return (raw_value_ & (1u << 29)) != 0; }
    void set_carry(bool v) { set_bit(1u << 29, v); }

    bool overflow() const  { return (raw_value_ & (1u << 28)) != 0; }
    void set_overflow(bool v) { set_bit(1u << 28, v); }

    bool irq_disabled() const   { return (raw_value_ & (1u << 7)) != 0; }
    void set_irq_disabled(bool v) { set_bit(1u << 7, v); }

    bool fiq_disabled() const   { return (raw_value_ & (1u << 6)) != 0; }
    void set_fiq_disabled(bool v) { set_bit(1u << 6, v); }

    bool thumb_state() const    { return (raw_value_ & (1u << 5)) != 0; }
    void set_thumb_state(bool v) { set_bit(1u << 5, v); }

    void reset() { raw_value_ = ResetValue; }

    /// Whether an instruction carrying this condition should execute.
    bool is_satisfied(ARMCondition cond) const;

private:
    void set_bit(uint32_t mask, bool value) {
        if (value) raw_value_ |= mask;
        else       raw_value_ &= ~mask;
    }

    uint32_t raw_value_;
};

//=============================================================================
// Registers  (was Registers.swift)
//=============================================================================

/// ARM architectural registers r0-r15 plus VFP/NEON state, in one
/// contiguous buffer (stable address for JIT fast paths).
class Registers {
public:
    static const int PcIndex = 15;
    static const int LrIndex = 14;
    static const int SpIndex = 13;

    /// VFP/Advanced SIMD state starts at this uint32_t index after r15.
    /// D0..D31 (uint64 each) occupy [extensionOffset, extensionOffset+64).
    static const int ExtensionOffset = 64;
    static const int FpscrOffset = 320;
    static const int FpexcOffset = 324;
    static const int BufferCount = 326; // enough for fpscr+fpexc

    Registers();
    ~Registers();

    Registers(const Registers&) = delete;
    Registers& operator=(const Registers&) = delete;

    uint32_t& operator[](int index);
    uint32_t operator[](int index) const;

    uint32_t pc() const { return regs_[15]; }
    void set_pc(uint32_t v) { regs_[15] = v; }

    uint32_t lr() const { return regs_[14]; }
    void set_lr(uint32_t v) { regs_[14] = v; }

    uint32_t sp() const { return regs_[13]; }
    void set_sp(uint32_t v) { regs_[13] = v; }

    /// Value seen when reading r15 as an operand: next PC + 4
    /// (ARM fetch/decode/execute pipeline convention).
    uint32_t pc_for_operand_read() const { return regs_[15] + 4; }

    /// D0..D31 as uint64_t, at uint32_t index ExtensionOffset + 2*n.
    uint64_t d(int n) const;
    void set_d(int n, uint64_t value);

    uint32_t fpscr() const;
    void set_fpscr(uint32_t v);
    uint32_t fpexc() const;
    void set_fpexc(uint32_t v);

    void reset();

    /// Raw pointer to the register file (for JIT blocks).
    uint32_t* storage() { return regs_.get(); }
    const uint32_t* storage() const { return regs_.get(); }

private:
    std::unique_ptr<uint32_t[]> regs_;
};

//=============================================================================
// ALU  (was ALU.swift)
//=============================================================================

struct AluAddResult {
    uint32_t value;
    bool carry_out;   // unsigned carry out of bit 31
    bool overflow;    // signed two's-complement overflow
};

class ALU {
public:
    /// ARM's AddWithCarry() pseudocode, computed at full width in one step.
    static AluAddResult add_with_carry(uint32_t a, uint32_t b, bool carry_in);

    static AluAddResult add(uint32_t a, uint32_t b) {
        return add_with_carry(a, b, false);
    }

    static AluAddResult subtract(uint32_t a, uint32_t b) {
        return add_with_carry(a, ~b, true);
    }

    static AluAddResult subtract_with_carry(uint32_t a, uint32_t b, bool carry_in) {
        return add_with_carry(a, ~b, carry_in);
    }
};

} // namespace emulator
} // namespace podium

#endif // PODIUM_EMULATOR_CPU_H
