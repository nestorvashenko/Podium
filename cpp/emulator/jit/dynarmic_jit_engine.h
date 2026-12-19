#ifndef PODIUM_EMULATOR_JIT_DYNAVMIC_JIT_ENGINE_H
#define PODIUM_EMULATOR_JIT_DYNAVMIC_JIT_ENGINE_H

#include <array>
#include <cstdint>
#include <memory>
#include <optional>

#include "emulator/arm7_cpu.h"
#include "emulator/jit/jit_engine.h"

#ifndef PODIUM_HAVE_DYNAVMIC
#define PODIUM_HAVE_DYNAVMIC 0
#endif

#if PODIUM_HAVE_DYNAVMIC
#include "dynarmic/interface/A32/a32.h"
#endif

namespace podium {
namespace emulator {

/// Bridges the interpreter core (ARMv7CPU) with Dynarmic::A32::Jit:
/// Dynarmic executes translated blocks; anything it cannot handle is handed
/// back to the interpreter via Dynarmic::A32::UserCallbacks::InterpreterFallback.
///
/// State sync model: Regs()[0..16) mirrors cpu.registers.storage()[0..16),
/// including r15 as the fetch address; ExtRegs() mirrors storage()[64..128);
/// CPSR/FPSCR are synced on entry and exit of run_max_units.
#if PODIUM_HAVE_DYNAVMIC
class DynarmicJITEngine final : public JITEngine,
                                public Dynarmic::A32::UserCallbacks {
public:
    explicit DynarmicJITEngine(ARMv7CPU& cpu);

    int run_max_units(int max_units) override;

    // -- Dynarmic::A32::UserCallbacks (virtual interface) --------------------
    std::optional<std::uint32_t> MemoryReadCode(Dynarmic::A32::VAddr vaddr) override;
    bool PreCodeReadHook(bool is_thumb, Dynarmic::A32::VAddr pc, Dynarmic::A32::IREmitter& ir) override;
    void PreCodeTranslationHook(bool is_thumb, Dynarmic::A32::VAddr pc, Dynarmic::A32::IREmitter& ir) override;

    std::uint8_t MemoryRead8(Dynarmic::A32::VAddr vaddr) override;
    std::uint16_t MemoryRead16(Dynarmic::A32::VAddr vaddr) override;
    std::uint32_t MemoryRead32(Dynarmic::A32::VAddr vaddr) override;
    std::uint64_t MemoryRead64(Dynarmic::A32::VAddr vaddr) override;

    void MemoryWrite8(Dynarmic::A32::VAddr vaddr, std::uint8_t value) override;
    void MemoryWrite16(Dynarmic::A32::VAddr vaddr, std::uint16_t value) override;
    void MemoryWrite32(Dynarmic::A32::VAddr vaddr, std::uint32_t value) override;
    void MemoryWrite64(Dynarmic::A32::VAddr vaddr, std::uint64_t value) override;

    void InterpreterFallback(Dynarmic::A32::VAddr pc, std::size_t num_instructions) override;
    void CallSVC(std::uint32_t swi) override;
    void ExceptionRaised(Dynarmic::A32::VAddr pc, Dynarmic::A32::Exception exception) override;

    void AddTicks(std::uint64_t ticks) override;
    std::uint64_t GetTicksRemaining() override;

    /// Runs the interpreter at the current state for num_instructions (used
    /// by InterpreterFallback). Public for ARMv7CPU-side fallbacks.
    void interpreter_steps(int num_steps);

private:
    void sync_state_in();
    void sync_state_out();
    void set_fatal(CPUError error);
    /// Makes a guest virtual page host-accessible so dynarmic emits direct
    /// loads/stores instead of calling MemoryRead*/Write* on every access.
    void install_fast_page(uint32_t virtual_address);
    void invalidate_fast_pages();

    ARMv7CPU& cpu_;
    Dynarmic::A32::Jit jit_;

    std::uint64_t budget_ = 0;
    std::uint64_t consumed_ = 0;
    int units_run_ = 0;
    std::optional<CPUError> fatal_;
    // Last page-table configuration; a change invalidates translated blocks.
    uint32_t last_ttbr0_ = 0, last_ttbcr_ = 0, last_dacr_ = 0;
    // Dynarmic page table: 1M entries of host pointers, indexed by guest VA >> 12.
    static constexpr size_t kPageBits = 12;
    static constexpr size_t kPageCount = size_t(1) << (32 - kPageBits);
    std::unique_ptr<std::array<uint8_t*, kPageCount>> page_table_;
};
#endif // PODIUM_HAVE_DYNAVMIC

} // namespace emulator
} // namespace podium

#endif
