#include "emulator/jit/dynarmic_jit_engine.h"

#if PODIUM_HAVE_DYNAVMIC

#include "emulator/armv7_mmu.h"

#include <algorithm>
#include <cstring>

namespace podium {
namespace emulator {

namespace {

CPUError make_fatal(CPUError::Kind kind, uint32_t raw_word, uint32_t address,
                    const MemoryAccessError& error, const char* description) {
    return CPUError{kind, raw_word, address, error, description};
}


static uint32_t translate_addr(ARMv7CPU& cpu, uint32_t vaddr, ARMv7MMU::Access access) {
    if ((cpu.cp15.sctlr & 1u) == 0) return vaddr;
    const bool privileged = (cpu.cpsr.raw_value() & 0x1Fu) != 0x10u; // User mode
    return ARMv7MMU::translate(vaddr, access, cpu.cp15, cpu.memoryRef(), privileged);
}

} // namespace

DynarmicJITEngine::DynarmicJITEngine(ARMv7CPU& cpu)
    : cpu_(cpu),
      page_table_(new std::array<uint8_t*, kPageCount>()),
      jit_([&] {
          Dynarmic::A32::UserConfig conf;
          conf.callbacks = this;
          conf.arch_version = Dynarmic::A32::ArchVersion::v7;
          // NOTE: dynarmic's page-table fastmem path is disabled for now:
          // registering it segfaulted in JITted code on a real boot.  Memory
          // callbacks remain the correct (slower) path.
          conf.page_table = nullptr;
          conf.absolute_offset_page_table = false;
          conf.detect_misaligned_access_via_page_table = 8 | 16 | 32 | 64;
          conf.only_detect_misalignment_via_page_table_on_page_boundary = true;
          return conf;
      }()) {
    invalidate_fast_pages();
}

//=============================================================================
// run_max_units
//=============================================================================

int DynarmicJITEngine::run_max_units(int max_units) {
    if (max_units <= 0) return 0;

    sync_state_in();
    units_run_ = 0;
    budget_ = static_cast<std::uint64_t>(max_units);
    consumed_ = 0;
    fatal_.reset();

    while (consumed_ < budget_ && !fatal_) {
        // InterpreterFallback may have stepped the interpreter; re-mirror
        // the interpreter state into the JIT before each run.
        sync_state_in();
        const std::uint64_t before = consumed_;
        const Dynarmic::HaltReason hr = jit_.Run();
        const std::uint64_t ran = consumed_ - before;
        cpu_.retiredInstructionCount += ran;
        units_run_ += static_cast<int>(ran);
        sync_state_out();
        if (cpu_.lastError.kind != CPUError::Kind::None) break;
        if (Dynarmic::Has(hr, Dynarmic::HaltReason::MemoryAbort)) {
            set_fatal(make_fatal(CPUError::Kind::MemoryFault, 0, cpu_.registers.pc(),
                                 MemoryAccessError(MemoryAccessError::Kind::UnmappedAddress,
                                                   cpu_.registers.pc()),
                                 "dynarmic memory abort"));
            break;
        }
    }

    if (fatal_) cpu_.lastError = *fatal_;
    return units_run_;
}

//=============================================================================
// State sync
//=============================================================================

void DynarmicJITEngine::sync_state_in() {
    auto& regs = jit_.Regs();
    const uint32_t* storage = cpu_.registers.storage();
    for (int i = 0; i < 16; ++i) regs[i] = storage[i];
    regs[Registers::PcIndex] = cpu_.registers.pc();
    jit_.SetCpsr(cpu_.cpsr.raw_value());
    auto& ext = jit_.ExtRegs();
    std::copy(storage + Registers::ExtensionOffset,
              storage + Registers::ExtensionOffset + 64, ext.begin());
    jit_.SetFpscr(cpu_.registers.fpscr());
}

void DynarmicJITEngine::sync_state_out() {
    auto& regs = jit_.Regs();
    uint32_t* storage = cpu_.registers.storage();
    for (int i = 0; i < 16; ++i) storage[i] = regs[i];
    cpu_.cpsr.set_raw_value(jit_.Cpsr());
    const auto& ext = jit_.ExtRegs();
    std::copy(ext.begin(), ext.end(), storage + Registers::ExtensionOffset);
    cpu_.registers.set_fpscr(jit_.Fpscr());
    if (cpu_.cp15.ttbr0 != last_ttbr0_ || cpu_.cp15.ttbcr != last_ttbcr_ ||
        cpu_.cp15.dacr != last_dacr_) {
        last_ttbr0_ = cpu_.cp15.ttbr0;
        last_ttbcr_ = cpu_.cp15.ttbcr;
        last_dacr_ = cpu_.cp15.dacr;
        jit_.ClearCache();
    }
}

void DynarmicJITEngine::set_fatal(CPUError error) {
    if (!fatal_) fatal_ = error;
}

//=============================================================================
// Dynarmic::A32::UserCallbacks
//=============================================================================

std::optional<std::uint32_t> DynarmicJITEngine::MemoryReadCode(Dynarmic::A32::VAddr vaddr) {
    try {
        return cpu_.memoryRef().read_word32(translate_addr(cpu_, vaddr, ARMv7MMU::Access::Execute));
    } catch (const MemoryAccessError& e) {
        set_fatal(make_fatal(CPUError::Kind::MemoryFault, 0, vaddr, e, "instruction fetch fault"));
        return std::nullopt;
    } catch (const std::exception& e) {
        set_fatal(make_fatal(CPUError::Kind::MemoryFault, 0, vaddr,
                             MemoryAccessError(MemoryAccessError::Kind::UnmappedAddress, vaddr),
                             e.what()));
        return std::nullopt;
    }
}

bool DynarmicJITEngine::PreCodeReadHook(bool, Dynarmic::A32::VAddr, Dynarmic::A32::IREmitter&) {
    // Returning true lets dynarmic translate the instruction. Anything dynarmic
    // cannot translate yields IR::Term::Interpret, which arrives at us as
    // InterpreterFallback.
    return true;
}

void DynarmicJITEngine::PreCodeTranslationHook(bool, Dynarmic::A32::VAddr, Dynarmic::A32::IREmitter&) {}

std::uint8_t DynarmicJITEngine::MemoryRead8(Dynarmic::A32::VAddr vaddr) {
    try {
        return cpu_.memoryRef().read_byte(translate_addr(cpu_, vaddr, ARMv7MMU::Access::Read));
    } catch (const MemoryAccessError& e) {
        set_fatal(make_fatal(CPUError::Kind::MemoryFault, 0, vaddr, e, "guest data read fault"));
        return 0;
    }
}

std::uint16_t DynarmicJITEngine::MemoryRead16(Dynarmic::A32::VAddr vaddr) {
    try {
        return cpu_.memoryRef().read_word16(translate_addr(cpu_, vaddr, ARMv7MMU::Access::Read));
    } catch (const MemoryAccessError& e) {
        set_fatal(make_fatal(CPUError::Kind::MemoryFault, 0, vaddr, e, "guest data read fault"));
        return 0;
    }
}

std::uint32_t DynarmicJITEngine::MemoryRead32(Dynarmic::A32::VAddr vaddr) {
    try {
        return cpu_.memoryRef().read_word32(translate_addr(cpu_, vaddr, ARMv7MMU::Access::Read));
    } catch (const MemoryAccessError& e) {
        set_fatal(make_fatal(CPUError::Kind::MemoryFault, 0, vaddr, e, "guest data read fault"));
        return 0;
    }
}

std::uint64_t DynarmicJITEngine::MemoryRead64(Dynarmic::A32::VAddr vaddr) {
    try {
        uint64_t value = 0;
        cpu_.memoryRef().read_bytes(reinterpret_cast<uint8_t*>(&value), sizeof(value),
                                    translate_addr(cpu_, vaddr, ARMv7MMU::Access::Read));
        return value;
    } catch (const MemoryAccessError& e) {
        set_fatal(make_fatal(CPUError::Kind::MemoryFault, 0, vaddr, e, "guest data read fault"));
        return 0;
    }
}

void DynarmicJITEngine::MemoryWrite8(Dynarmic::A32::VAddr vaddr, std::uint8_t value) {
    try { cpu_.memoryRef().write_byte(value, translate_addr(cpu_, vaddr, ARMv7MMU::Access::Write)); }
    catch (const MemoryAccessError& e) { set_fatal(make_fatal(CPUError::Kind::MemoryFault, 0, vaddr, e, "guest data write fault")); }
}

void DynarmicJITEngine::MemoryWrite16(Dynarmic::A32::VAddr vaddr, std::uint16_t value) {
    try { cpu_.memoryRef().write_word16(value, translate_addr(cpu_, vaddr, ARMv7MMU::Access::Write)); }
    catch (const MemoryAccessError& e) { set_fatal(make_fatal(CPUError::Kind::MemoryFault, 0, vaddr, e, "guest data write fault")); }
}

void DynarmicJITEngine::MemoryWrite32(Dynarmic::A32::VAddr vaddr, std::uint32_t value) {
    try { cpu_.memoryRef().write_word32(value, translate_addr(cpu_, vaddr, ARMv7MMU::Access::Write)); }
    catch (const MemoryAccessError& e) { set_fatal(make_fatal(CPUError::Kind::MemoryFault, 0, vaddr, e, "guest data write fault")); }
}

void DynarmicJITEngine::MemoryWrite64(Dynarmic::A32::VAddr vaddr, std::uint64_t value) {
    try {
        cpu_.memoryRef().write_bytes(reinterpret_cast<const uint8_t*>(&value), sizeof(value),
                                         translate_addr(cpu_, vaddr, ARMv7MMU::Access::Write));
    } catch (const MemoryAccessError& e) {
        set_fatal(make_fatal(CPUError::Kind::MemoryFault, 0, vaddr, e, "guest data write fault"));
    }
}

void DynarmicJITEngine::invalidate_fast_pages() {
    page_table_->fill(nullptr);
}

void DynarmicJITEngine::install_fast_page(uint32_t virtual_address) {
    if ((cpu_.cp15.sctlr & 1u) == 0) return;
    const uint32_t page = virtual_address >> kPageBits;
    if ((*page_table_)[page] != nullptr) return;
    try {
        const bool privileged = (cpu_.cpsr.raw_value() & 0x1Fu) != 0x10u;
        const uint32_t physical = ARMv7MMU::translate(virtual_address & ~uint32_t(0xFFF),
            ARMv7MMU::Access::Read, cpu_.cp15, cpu_.memoryRef(), privileged);
        auto region = cpu_.memoryRef().fast_path_region(physical);
        if (region.pointer != nullptr) {
            (*page_table_)[page] = region.pointer - physical;
        }
    } catch (...) {
        // No direct mapping available; keep the nullptr so dynarmic uses the
        // regular memory callbacks for this page.
    }
}

void DynarmicJITEngine::InterpreterFallback(Dynarmic::A32::VAddr pc, std::size_t num_instructions) {
    cpu_.registers.set_pc(pc);
    interpreter_steps(static_cast<int>(num_instructions));
}

void DynarmicJITEngine::interpreter_steps(int num_steps) {
    for (int i = 0; i < num_steps; ++i) cpu_.step();
}

void DynarmicJITEngine::CallSVC(std::uint32_t /*swi*/) {
    cpu_.takeSupervisorCall();
}

void DynarmicJITEngine::ExceptionRaised(Dynarmic::A32::VAddr pc, Dynarmic::A32::Exception exception) {
    switch (exception) {
        case Dynarmic::A32::Exception::UndefinedInstruction:
        case Dynarmic::A32::Exception::UnpredictableInstruction:
        case Dynarmic::A32::Exception::DecodeError:
        case Dynarmic::A32::Exception::Breakpoint:
            set_fatal(make_fatal(CPUError::Kind::UndefinedInstruction, 0, pc,
                                 MemoryAccessError(MemoryAccessError::Kind::UnmappedAddress, pc),
                                 "dynarmic raised an undefined instruction"));
            break;
        case Dynarmic::A32::Exception::NoExecuteFault:
            set_fatal(make_fatal(CPUError::Kind::MemoryFault, 0, pc,
                                 MemoryAccessError(MemoryAccessError::Kind::UnmappedAddress, pc),
                                 "instruction fetch fault (dynarmic NoExecuteFault)"));
            break;
        case Dynarmic::A32::Exception::SendEvent:
        case Dynarmic::A32::Exception::SendEventLocal:
        case Dynarmic::A32::Exception::WaitForInterrupt:
        case Dynarmic::A32::Exception::WaitForEvent:
        case Dynarmic::A32::Exception::Yield:
        case Dynarmic::A32::Exception::PreloadData:
        case Dynarmic::A32::Exception::PreloadDataWithIntentToWrite:
        case Dynarmic::A32::Exception::PreloadInstruction:
            break; // Hints are compiler hints; the interpreter has no effect for them.
        default:
            break;
    }
    jit_.HaltExecution(Dynarmic::HaltReason::UserDefined1);
}

void DynarmicJITEngine::AddTicks(std::uint64_t ticks) {
    consumed_ += ticks;
}

std::uint64_t DynarmicJITEngine::GetTicksRemaining() {
    if (consumed_ >= budget_) return 0;
    return budget_ - consumed_;
}

} // namespace emulator
} // namespace podium

#endif // PODIUM_HAVE_DYNAVMIC
