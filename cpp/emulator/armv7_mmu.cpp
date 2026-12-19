#include "armv7_mmu.h"

namespace podium { namespace emulator {
namespace {
uint32_t bits(uint32_t v, unsigned hi, unsigned lo) {
    return (v >> lo) & ((1u << (hi - lo + 1)) - 1u);
}
bool bit(uint32_t v, unsigned n) { return ((v >> n) & 1u) != 0; }

MemoryAccessError fault(uint32_t va, TranslationFaultReason reason, bool write) {
    return MemoryAccessError(MemoryAccessError::Kind::TranslationFault, va, reason, write);
}

void check_domain(unsigned domain, bool page, uint32_t dacr, uint32_t va, bool write) {
    const uint32_t mode = (dacr >> (domain * 2)) & 3u;
    if (mode != 1u && mode != 3u)
        throw fault(va, page ? TranslationFaultReason::DomainFaultIsPage : TranslationFaultReason::DomainFaultSection, write);
}

void check_permission(uint8_t ap, ARMv7MMU::Access access, bool xn, bool page,
                      bool privileged, uint32_t va) {
    const bool write = access == ARMv7MMU::Access::Write;
    const TranslationFaultReason reason = page ? TranslationFaultReason::PermissionFaultIsPage : TranslationFaultReason::PermissionFaultSection;
    if (ap == 0 || ap == 4 || (!privileged && (ap == 1 || ap == 5)) ||
        (access == ARMv7MMU::Access::Execute && xn)) throw fault(va, reason, write);
    const bool read_only = privileged ? (ap == 5 || ap == 6 || ap == 7) : ap != 3;
    if (write && read_only) throw fault(va, reason, true);
}
}

uint32_t ARMv7MMU::translate(uint32_t va, Access access, const CP15State& cp,
                             MemoryBus& memory, bool privileged) {
    const bool is_write = access == Access::Write;
    const unsigned n = bits(cp.ttbcr, 2, 0);
    const bool use_ttbr1 = n > 0 && (va >> (32 - n)) != 0;
    const uint32_t ttbr = use_ttbr1 ? cp.ttbr1 : cp.ttbr0;
    const unsigned effective_n = use_ttbr1 ? 0 : n;
    const unsigned index_bits = 12 - effective_n;
    const uint32_t base_mask = ~((1u << (14 - effective_n)) - 1u);
    const uint32_t table_base = ttbr & base_mask;
    const uint32_t index = (va >> 20) & ((1u << index_bits) - 1u);
    const uint32_t first = memory.read_word32(table_base + (index << 2));
    const uint32_t first_type = bits(first, 1, 0);

    if (first_type == 0 || first_type == 3)
        throw fault(va, TranslationFaultReason::SectionTranslation, is_write);

    if (first_type == 1) {
        const uint32_t second_base = first & 0xFFFFFC00u;
        const uint32_t second = memory.read_word32(second_base + (bits(va, 19, 12) << 2));
        const uint32_t type = bits(second, 1, 0);
        if (type == 0) throw fault(va, TranslationFaultReason::PageTranslation, is_write);
        const unsigned domain = bits(first, 8, 5);
        const uint32_t domain_mode = (cp.dacr >> (domain * 2)) & 3u;
        check_domain(domain, true, cp.dacr, va, is_write);
        if (domain_mode == 1) {
            const uint8_t ap = static_cast<uint8_t>((bits(second, 9, 9) << 2) | bits(second, 5, 4));
            check_permission(ap, access, type == 1 ? bit(second, 15) : bit(second, 0), true, privileged, va);
        }
        return type == 1 ? ((second & 0xFFFF0000u) | (va & 0xFFFFu))
                         : ((second & 0xFFFFF000u) | (va & 0xFFFu));
    }

    const unsigned domain = bits(first, 8, 5);
    const uint32_t domain_mode = (cp.dacr >> (domain * 2)) & 3u;
    check_domain(domain, false, cp.dacr, va, is_write);
    if (domain_mode == 1) {
        const uint8_t ap = static_cast<uint8_t>((bits(first, 15, 15) << 2) | bits(first, 11, 10));
        check_permission(ap, access, bit(first, 4), false, privileged, va);
    }
    return bit(first, 18) ? ((first & 0xFF000000u) | (va & 0x00FFFFFFu))
                          : ((first & 0xFFF00000u) | (va & 0x000FFFFFu));
}

} }
