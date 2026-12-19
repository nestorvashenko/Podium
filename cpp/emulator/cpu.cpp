#include "cpu.h"

#include <cstring>

namespace podium {
namespace emulator {

//=============================================================================
// CPSR
//=============================================================================

bool CPSR::is_satisfied(ARMCondition cond) const {
    switch (cond) {
        case ARMCondition::Equal:              return zero();
        case ARMCondition::NotEqual:           return !zero();
        case ARMCondition::CarrySet:           return carry();
        case ARMCondition::CarryClear:         return !carry();
        case ARMCondition::Negative:           return negative();
        case ARMCondition::PositiveOrZero:     return !negative();
        case ARMCondition::Overflow:           return overflow();
        case ARMCondition::NoOverflow:         return !overflow();
        case ARMCondition::UnsignedHigher:     return carry() && !zero();
        case ARMCondition::UnsignedLowerOrSame:return !carry() || zero();
        case ARMCondition::GreaterOrEqual:     return negative() == overflow();
        case ARMCondition::LessThan:           return negative() != overflow();
        case ARMCondition::GreaterThan:        return !zero() && (negative() == overflow());
        case ARMCondition::LessOrEqual:        return zero() || (negative() != overflow());
        case ARMCondition::Always:             return true;
        case ARMCondition::Never:              return false;
    }
    return false; // unreachable
}

//=============================================================================
// Registers
//=============================================================================

Registers::Registers() : regs_(new uint32_t[BufferCount]()) {
    std::memset(regs_.get(), 0, BufferCount * sizeof(uint32_t));
}

Registers::~Registers() {}

uint32_t& Registers::operator[](int index) {
    return regs_[index];
}

uint32_t Registers::operator[](int index) const {
    return regs_[index];
}

uint64_t Registers::d(int n) const {
    // Dn is stored as uint64_t at uint32_t index ExtensionOffset + 2*n
    int base = ExtensionOffset + 2 * n;
    uint32_t lo = regs_[base];
    uint32_t hi = regs_[base + 1];
    return static_cast<uint64_t>(lo) | (static_cast<uint64_t>(hi) << 32);
}

void Registers::set_d(int n, uint64_t value) {
    int base = ExtensionOffset + 2 * n;
    regs_[base]     = static_cast<uint32_t>( value        & 0xFFFFFFFFu);
    regs_[base + 1] = static_cast<uint32_t>((value >> 32) & 0xFFFFFFFFu);
}

uint32_t Registers::fpscr() const { return regs_[FpscrOffset]; }
void Registers::set_fpscr(uint32_t v) { regs_[FpscrOffset] = v; }
uint32_t Registers::fpexc() const { return regs_[FpexcOffset]; }
void Registers::set_fpexc(uint32_t v) { regs_[FpexcOffset] = v; }

void Registers::reset() {
    std::memset(regs_.get(), 0, BufferCount * sizeof(uint32_t));
}

//=============================================================================
// ALU
//=============================================================================

AluAddResult ALU::add_with_carry(uint32_t a, uint32_t b, bool carry_in) {
    uint64_t carry = carry_in ? 1u : 0u;
    uint64_t unsigned_sum = static_cast<uint64_t>(a) + static_cast<uint64_t>(b) + carry;
    int64_t signed_sum = static_cast<int64_t>(static_cast<int32_t>(a))
                       + static_cast<int64_t>(static_cast<int32_t>(b))
                       + static_cast<int64_t>(carry);
    uint32_t value = static_cast<uint32_t>(unsigned_sum);

    return AluAddResult{
        value,
        unsigned_sum > static_cast<uint64_t>(0xFFFFFFFFu),
        signed_sum != static_cast<int64_t>(static_cast<int32_t>(value))
    };
}

} // namespace emulator
} // namespace podium
