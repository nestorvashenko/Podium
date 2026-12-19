#include "arm7_cpu.h"
#include "armv7_mmu.h"
#include "jit/jit_engine.h"

#include <cstring>
#include <cstdio>
#include <stdexcept>
#include <cfenv>
#include <cmath>
#include <functional>
#include <limits>
#include <type_traits>
#include <algorithm>

namespace podium {
namespace emulator {

//=============================================================================
// Lifecycle
//=============================================================================

ARMv7CPU::ARMv7CPU(MemoryBus& mem) : memory(&mem) {
    registers.reset();
    cpsr.reset();
}

ARMv7CPU::~ARMv7CPU() {}

void ARMv7CPU::reset() {
    registers.reset();
    cpsr.reset();
    cp15 = CP15State();
    lastError = CPUError{};
    isRunning = false;
    idleBlocked = false;
    itState = 0;
    currentInstructionITState = 0;
    exclusiveMonitorAddress = UINT32_MAX;
    std::memset(bankedSP, 0, sizeof(bankedSP));
    std::memset(bankedLR, 0, sizeof(bankedLR));
    std::memset(fiqR8toR12, 0, sizeof(fiqR8toR12));
    std::memset(sharedR8toR12, 0, sizeof(sharedR8toR12));
    std::memset(spsrForMode, 0, sizeof(spsrForMode));
}

void ARMv7CPU::stop() { isRunning = false; }

void ARMv7CPU::loadInitialRegisters(const uint32_t values[16]) {
    for (int i = 0; i < 16; ++i) registers[i] = values[i];
}

//=============================================================================
// Mode banking
//=============================================================================

void ARMv7CPU::switchProcessorMode(uint32_t oldModeBits, uint32_t newModeBits) {
    uint32_t oldKey = bankKey(oldModeBits);
    uint32_t newKey = bankKey(newModeBits);
    if (oldKey == newKey) return;
    bankedSP[oldKey] = registers.sp();
    bankedLR[oldKey] = registers.lr();
    registers.set_sp(bankedSP[newKey]);
    registers.set_lr(bankedLR[newKey]);

    bool leavingFIQ = oldKey == FIQModeBits;
    bool enteringFIQ = newKey == FIQModeBits;
    if (leavingFIQ != enteringFIQ) {
        for (int i = 0; i < 5; ++i) {
            int reg = 8 + i;
            if (enteringFIQ) {
                sharedR8toR12[i] = registers[reg];
                registers[reg] = fiqR8toR12[i];
            } else {
                fiqR8toR12[i] = registers[reg];
                registers[reg] = sharedR8toR12[i];
            }
        }
    }
}

void ARMv7CPU::setSavedProgramStatus(uint32_t value, uint32_t modeBits) {
    spsrForMode[bankKey(modeBits)] = value;
}

uint32_t ARMv7CPU::savedProgramStatus(uint32_t modeBits) const {
    return spsrForMode[bankKey(modeBits)];
}

uint32_t ARMv7CPU::userBankRegister(int index) const {
    uint32_t mode = cpsr.raw_value() & ModeBitsMask;
    if (bankKey(mode) == UserModeBits) return registers[index];
    switch (index) {
        case 13: return bankedSP[UserModeBits];
        case 14: return bankedLR[UserModeBits];
        default: return registers[index];
    }
}

void ARMv7CPU::setUserBankRegister(int index, uint32_t value) {
    uint32_t mode = cpsr.raw_value() & ModeBitsMask;
    if (bankKey(mode) == UserModeBits) { registers[index] = value; return; }
    switch (index) {
        case 13: bankedSP[UserModeBits] = value; break;
        case 14: bankedLR[UserModeBits] = value; break;
        default: registers[index] = value; break;
    }
}

//=============================================================================
// Memory access
//=============================================================================

uint32_t ARMv7CPU::readPhysical32(uint32_t physical) {
    uint32_t address = physical;
    if (cp15.sctlr & 1u) { if (cp15.sctlr & (1u << 29)) throw std::runtime_error("SCTLR.AFE is not implemented"); address = ARMv7MMU::translate(physical, ARMv7MMU::Access::Read, cp15, *memory, (cpsr.raw_value() & ModeBitsMask) != UserModeBits); }
    return memory->read_word32(address);
}

uint16_t ARMv7CPU::readPhysical16(uint32_t physical) {
    uint32_t address = physical;
    if (cp15.sctlr & 1u) { if (cp15.sctlr & (1u << 29)) throw std::runtime_error("SCTLR.AFE is not implemented"); address = ARMv7MMU::translate(physical, ARMv7MMU::Access::Read, cp15, *memory, (cpsr.raw_value() & ModeBitsMask) != UserModeBits); }
    return memory->read_word16(address);
}

uint8_t ARMv7CPU::readPhysical8(uint32_t physical) {
    uint32_t address = physical;
    if (cp15.sctlr & 1u) { if (cp15.sctlr & (1u << 29)) throw std::runtime_error("SCTLR.AFE is not implemented"); address = ARMv7MMU::translate(physical, ARMv7MMU::Access::Read, cp15, *memory, (cpsr.raw_value() & ModeBitsMask) != UserModeBits); }
    return memory->read_byte(address);
}

void ARMv7CPU::writePhysical32(uint32_t value, uint32_t physical) {
    uint32_t address = physical;
    if (cp15.sctlr & 1u) { if (cp15.sctlr & (1u << 29)) throw std::runtime_error("SCTLR.AFE is not implemented"); address = ARMv7MMU::translate(physical, ARMv7MMU::Access::Write, cp15, *memory, (cpsr.raw_value() & ModeBitsMask) != UserModeBits); }
    memory->write_word32(value, address);
}

void ARMv7CPU::writePhysical16(uint16_t value, uint32_t physical) {
    uint32_t address = physical;
    if (cp15.sctlr & 1u) { if (cp15.sctlr & (1u << 29)) throw std::runtime_error("SCTLR.AFE is not implemented"); address = ARMv7MMU::translate(physical, ARMv7MMU::Access::Write, cp15, *memory, (cpsr.raw_value() & ModeBitsMask) != UserModeBits); }
    memory->write_word16(value, address);
}

void ARMv7CPU::writePhysical8(uint8_t value, uint32_t physical) {
    uint32_t address = physical;
    if (cp15.sctlr & 1u) { if (cp15.sctlr & (1u << 29)) throw std::runtime_error("SCTLR.AFE is not implemented"); address = ARMv7MMU::translate(physical, ARMv7MMU::Access::Write, cp15, *memory, (cpsr.raw_value() & ModeBitsMask) != UserModeBits); }
    memory->write_byte(value, address);
}

uint32_t ARMv7CPU::readData(uint32_t virtualAddress, int width) {
    uint32_t address = virtualAddress;
    if ((cp15.sctlr & 1u) != 0) {
        if ((cp15.sctlr & (1u << 29)) != 0)
            throw std::runtime_error("SCTLR.AFE is not implemented");
        address = ARMv7MMU::translate(virtualAddress, ARMv7MMU::Access::Read, cp15,
                                     *memory, (cpsr.raw_value() & ModeBitsMask) != UserModeBits);
    }
    if (width == 1) return memory->read_byte(address);
    if (width == 2) return memory->read_word16(address);
    return memory->read_word32(address);
}

void ARMv7CPU::writeData(uint32_t value, uint32_t virtualAddress, int width) {
    uint32_t address = virtualAddress;
    if ((cp15.sctlr & 1u) != 0) {
        if ((cp15.sctlr & (1u << 29)) != 0)
            throw std::runtime_error("SCTLR.AFE is not implemented");
        address = ARMv7MMU::translate(virtualAddress, ARMv7MMU::Access::Write, cp15,
                                     *memory, (cpsr.raw_value() & ModeBitsMask) != UserModeBits);
    }
    if (width == 1) memory->write_byte(static_cast<uint8_t>(value), address);
    else if (width == 2) memory->write_word16(static_cast<uint16_t>(value), address);
    else memory->write_word32(value, address);
}

uint32_t ARMv7CPU::operandValue(int reg) const {
    if (reg == Registers::PcIndex) return registers.pc_for_operand_read();
    return registers[reg];
}

//=============================================================================
// Main loop
//=============================================================================

void ARMv7CPU::step() {
    if (lastError.kind != CPUError::Kind::None) return;

    if (cpsr.thumb_state()) { stepThumbPlaceholder(); return; }

    uint32_t instructionAddress = registers.pc();
    currentInstructionAddress = instructionAddress;
    currentInstructionITState = 0;

    uint32_t word = 0;
    try {
        uint32_t fetchAddress = instructionAddress;
        if ((cp15.sctlr & 1u) != 0) {
            if ((cp15.sctlr & (1u << 29)) != 0)
                throw std::runtime_error("SCTLR.AFE is not implemented");
            fetchAddress = ARMv7MMU::translate(instructionAddress, ARMv7MMU::Access::Execute,
                                               cp15, *memory,
                                               (cpsr.raw_value() & ModeBitsMask) != UserModeBits);
        }
        word = memory->read_word32(fetchAddress);
    } catch (const MemoryAccessError& error) {
        if (!raisePrefetchAbort(error))
            lastError = CPUError{ CPUError::Kind::MemoryFault, 0, instructionAddress, error,
                                  "instruction fetch fault" };
        retiredInstructionCount += 1;
        return;
    } catch (const std::exception& error) {
        lastError = CPUError{ CPUError::Kind::UnimplementedHardwareFeature, 0, instructionAddress,
                              MemoryAccessError(MemoryAccessError::Kind::UnmappedAddress, instructionAddress), error.what() };
        retiredInstructionCount += 1;
        return;
    }

    // Advance PC before executing, as in the Swift core, so r15 operand
    // reads see instructionAddress + 8.
    registers.set_pc(instructionAddress + 4);
    currentInstructionITState = 0;
    try {
        executeInstruction(arm_decode(word), word, instructionAddress);
    } catch (const MemoryAccessError& error) {
        if (!raiseDataAbort(error, instructionAddress))
            if (!raiseDataAbort(error, instructionAddress))
                lastError = CPUError{ CPUError::Kind::MemoryFault, 0, instructionAddress, error, "" };
    } catch (const std::exception& error) {
        lastError = CPUError{ CPUError::Kind::UnimplementedHardwareFeature, 0, instructionAddress,
                              MemoryAccessError(MemoryAccessError::Kind::UnmappedAddress, instructionAddress), error.what() };
    }
    retiredInstructionCount += 1;
}

void ARMv7CPU::run() {
    isRunning = true;
    while (isRunning && lastError.kind == CPUError::Kind::None) {
        serviceDevicesAndInterrupts();
        step();
    }
}

int ARMv7CPU::runMaxUnits(int maxUnits) {
    isRunning = true;
    idleBlocked = false;
    // Fast path: when the JIT engine is available and the CP15 MMU is
    // disabled (the interpreter is the authority whenever SCTLR.A is set),
    // hand the run loop to the JIT engine. It falls back to step() for
    // anything it cannot execute.
    if (jit_engine) return jit_engine->run_max_units(maxUnits);
    int unitsRun = 0;
    while (isRunning && lastError.kind == CPUError::Kind::None && unitsRun < maxUnits) {
        serviceDevicesAndInterrupts();
        step();
        unitsRun += 1;
    }
    return unitsRun;
}

void ARMv7CPU::stepThumbPlaceholder() {
    const uint32_t instructionAddress = registers.pc();
    currentInstructionAddress = instructionAddress;
    currentInstructionITState = itState;
    uint16_t hw0 = 0, hw1 = 0;
    bool isWide = false;
    try {
        hw0 = readPhysical16(instructionAddress);
        isWide = (hw0 >> 11) >= 0b11101;
        hw1 = isWide ? readPhysical16(instructionAddress + 2) : 0;
    } catch (const MemoryAccessError& error) {
        if (!raisePrefetchAbort(error))
            lastError = CPUError{ CPUError::Kind::MemoryFault, 0, instructionAddress, error,
                                  "Thumb instruction fetch fault" };
        retiredInstructionCount += 1;
        return;
    } catch (const std::exception& error) {
        lastError = CPUError{ CPUError::Kind::UnimplementedHardwareFeature, 0, instructionAddress,
                              MemoryAccessError(MemoryAccessError::Kind::UnmappedAddress, instructionAddress), error.what() };
        retiredInstructionCount += 1;
        return;
    }

    registers.set_pc(instructionAddress + (isWide ? 4u : 2u));
    try {
        const ThumbInstruction inst = thumb_decode(hw0, hw1);
        if (inst.type == ThumbInstructionType::It) {
            executeThumbInstruction(inst, instructionAddress);
        } else {
            bool execute = true;
            const bool hasOwnCondition = inst.type == ThumbInstructionType::ConditionalBranch ||
                (inst.type == ThumbInstructionType::BranchWide && inst.branchWide.condition != ARMCondition::Always);
            if (!hasOwnCondition && (itState & 0x0Fu) != 0)
                execute = cpsr.is_satisfied(static_cast<ARMCondition>((itState >> 4) & 0x0Fu));
            if (itState & 0x07u) itState = static_cast<uint8_t>((itState & 0xE0u) | ((itState & 0x1Fu) << 1));
            else itState = 0;
            if (execute) executeThumbInstruction(inst, instructionAddress);
        }
    } catch (const MemoryAccessError& error) {
        if (!raiseDataAbort(error, instructionAddress))
            if (!raiseDataAbort(error, instructionAddress))
                lastError = CPUError{ CPUError::Kind::MemoryFault, 0, instructionAddress, error, "" };
    } catch (const std::exception& error) {
        lastError = CPUError{ CPUError::Kind::UnimplementedHardwareFeature, 0, instructionAddress,
                              MemoryAccessError(MemoryAccessError::Kind::UnmappedAddress, instructionAddress), error.what() };
    }
    retiredInstructionCount += 1;
}

void ARMv7CPU::serviceDevicesAndInterrupts() {
    if (virtualTime() >= nextDeviceEventAt && deviceEventHandler) {
        deviceEventHandler->deviceEventDueAt(virtualTime());
    }
    if (fiqAsserted && !cpsr.fiq_disabled()) { takeInterrupt(true); }
    else if (irqAsserted && !cpsr.irq_disabled()) { takeInterrupt(false); }
}

void ARMv7CPU::waitForInterrupt() {
    if (!irqAsserted && !fiqAsserted && nextDeviceEventAt > virtualTime()) {
        idleInstructionsSkipped = nextDeviceEventAt;
        isRunning = false;
        idleBlocked = true;
    }
}

//=============================================================================
// Exceptions
//=============================================================================

void ARMv7CPU::takeSupervisorCall() {
    if ((cpsr.raw_value() & ModeBitsMask) == UserModeBits && userSupervisorCallFilter) {
        // GuestAccommodations::NotHandled (0xFFFFFFFF, the C++ stand-in for
        // Swift's `nil`) means the filter did not claim this syscall. Keep
        // local so arm7_cpu.cpp doesn't include a header that includes it.
        const uint32_t svcNotHandled = 0xFFFFFFFFu;
        uint32_t result = userSupervisorCallFilter(this);
        if (result != svcNotHandled) {
            registers[0] = result;
            cpsr.set_carry(false); // success
            return;
        }
    }
    uint32_t saved = cpsr.raw_value();
    switchProcessorMode(saved & ModeBitsMask, SVCModeBits);
    setSavedProgramStatus(saved, SVCModeBits);
    registers.set_lr(registers.pc());
    cpsr.set_raw_value((saved & ~ModeBitsMask) | SVCModeBits);
    cpsr.set_thumb_state(false);
    cpsr.set_irq_disabled(true);
    registers.set_pc(0x08); // low vectors
    retiredInstructionCount += 1;
}

void ARMv7CPU::raiseUndefinedInstruction() {
    uint32_t saved = cpsr.raw_value();
    switchProcessorMode(saved & ModeBitsMask, UndefModeBits);
    setSavedProgramStatus(saved, UndefModeBits);
    registers.set_lr(currentInstructionAddress + (cpsr.thumb_state() ? 2 : 4));
    cpsr.set_raw_value((saved & ~ModeBitsMask) | UndefModeBits);
    cpsr.set_thumb_state(false);
    cpsr.set_irq_disabled(true);
    registers.set_pc(0x04);
}

bool ARMv7CPU::raisePrefetchAbort(const MemoryAccessError& error) {
    if (error.kind() != MemoryAccessError::Kind::TranslationFault) return false;
    if ((cp15.sctlr & 1u) == 0) return false;

    const uint32_t it_mask = (0b11u << 25) | (0x3Fu << 10);
    const uint32_t saved = cpsr.raw_value() & ~it_mask;
    const uint32_t old_mode = saved & ModeBitsMask;

    switchProcessorMode(old_mode, AbortModeBits);
    setSavedProgramStatus(saved, AbortModeBits);
    registers.set_lr(currentInstructionAddress + 4);
    cpsr.set_raw_value((saved & ~ModeBitsMask & ~it_mask) | AbortModeBits | (1u << 8));
    itState = 0;
    cpsr.set_thumb_state(false);
    cpsr.set_irq_disabled(true);

    cp15.write(15, 0, 6, 0, 2, error.address());
    cp15.write(15, 0, 5, 0, 1, dataFaultStatus(error.reason()));
    uint32_t vector_base = (cp15.sctlr & (1u << 13)) != 0 ? 0xFFFF0000u : 0u;
    registers.set_pc(vector_base + 0x0C);
    return true;
}

bool ARMv7CPU::raiseDataAbort(const MemoryAccessError& error, uint32_t faultAddress) {
    // Mirrors ARMv7CPU.swift: only translation faults can be delivered to
    // the guest's own abort handler.  Other memory errors remain fatal to
    // the run so they aren't silently retried forever.
    (void)faultAddress;
    if (error.kind() != MemoryAccessError::Kind::TranslationFault) return false;
    if ((cp15.sctlr & 1u) == 0) return false;

    const uint32_t it_mask = (0b11u << 25) | (0x3Fu << 10);
    const uint32_t saved = cpsr.raw_value() & ~it_mask;
    const uint32_t old_mode = saved & ModeBitsMask;

    switchProcessorMode(old_mode, AbortModeBits);
    setSavedProgramStatus(saved, AbortModeBits);

    registers.set_lr(currentInstructionAddress + 8);
    cpsr.set_raw_value((saved & ~ModeBitsMask & ~it_mask) | AbortModeBits | (1u << 8));
    itState = 0;
    cpsr.set_thumb_state(false);
    cpsr.set_irq_disabled(true);

    // DFAR / DFSR as the guest's abort handler expects to read them.
    cp15.write(15, 0, 6, 0, 0, error.address());
    cp15.write(15, 0, 5, 0, 0, dataFaultStatus(error.reason()) |
                                   (error.is_write() ? (1u << 11) : 0u));

    uint32_t vector_base = (cp15.sctlr & (1u << 13)) != 0 ? 0xFFFF0000u : 0u;
    registers.set_pc(vector_base + 0x10);
    return true;
}

void ARMv7CPU::returnFromException(uint32_t address, uint32_t savedCPSR) {
    uint32_t oldMode = cpsr.raw_value() & ModeBitsMask;
    cpsr.set_raw_value(savedCPSR);
    itState = 0;
    switchProcessorMode(oldMode, cpsr.raw_value() & ModeBitsMask);
    registers.set_pc(address & (cpsr.thumb_state() ? ~1u : ~3u));
}

void ARMv7CPU::returnFromSupervisorCall(uint32_t result, bool success) {
    uint32_t spsr = savedProgramStatus(SVCModeBits);
    uint32_t userCPSR = spsr;
    if (success) userCPSR &= ~(1u << 29); else userCPSR |= (1u << 29);
    registers[0] = result;
    returnFromException(registers.lr(), userCPSR);
}

void ARMv7CPU::takeInterrupt(bool isFIQ) {
    uint32_t saved = cpsr.raw_value();
    uint32_t newMode = isFIQ ? FIQModeBits : IRQModeBits;
    switchProcessorMode(saved & ModeBitsMask, newMode);
    setSavedProgramStatus(saved, newMode);
    registers.set_lr(registers.pc() + 4);
    cpsr.set_raw_value((saved & ~ModeBitsMask) | newMode);
    cpsr.set_thumb_state(false);
    cpsr.set_irq_disabled(true);
    if (isFIQ) cpsr.set_fiq_disabled(true);
    registers.set_pc((isFIQ ? 0x1C : 0x18));
}

uint32_t ARMv7CPU::dataFaultStatus(TranslationFaultReason reason) {
    switch (reason) {
        case TranslationFaultReason::SectionTranslation: return 0b00101;
        case TranslationFaultReason::PageTranslation:    return 0b00111;
        case TranslationFaultReason::DomainFaultIsPage:  return 0b01011;
        case TranslationFaultReason::DomainFaultSection: return 0b01001;
        case TranslationFaultReason::PermissionFaultIsPage:  return 0b01111;
        case TranslationFaultReason::PermissionFaultSection: return 0b01101;
    }
    return 0;
}

//=============================================================================
// Execute dispatch (ARM state)
//=============================================================================

void ARMv7CPU::executeInstruction(const ARMInstruction& inst, uint32_t rawWord, uint32_t instructionAddress) {
    // The base ARM decoder deliberately leaves the coprocessor, Advanced
    // SIMD and media spaces as Unsupported. Decode them here so the ported
    // execution paths below are reachable without touching the decoder.
    // This must precede the condition check: the base decoder labels every
    // cond==1111 word "Never", but that space is *unconditional*.
    if (inst.type == ARMInstructionType::Unsupported || inst.type == ARMInstructionType::Undefined) {
        ARMInstruction decoded = arm_decode_extended(rawWord);
        if (decoded.type != ARMInstructionType::Unsupported &&
            decoded.type != ARMInstructionType::Undefined) {
            executeInstruction(decoded, rawWord, instructionAddress);
        }
        return;
    }

    // XNU switches VFP state lazily: with FPEXC.EN clear the first
    // VFP/Advanced SIMD instruction is UNDEFINED (the handler then enables
    // the unit and retries it). Coprocessor transfers decide for themselves,
    // since VMRS/VMSR of the identification registers stay accessible.
    if (!fpuEnabled() && instructionNeedsFPU(inst)) {
        if (cpsr.is_satisfied(inst.condition)) raiseUndefinedInstruction();
        return;
    }
    if (!cpsr.is_satisfied(inst.condition)) return;

    switch (inst.type) {
        case ARMInstructionType::DataProcessing:
            executeDataProcessing(inst.data_processing);
            break;
        case ARMInstructionType::Branch:
            executeBranch(inst.branch);
            break;
        case ARMInstructionType::BranchExchange:
            executeBranchExchange(inst.branch_exchange, instructionAddress);
            break;
        case ARMInstructionType::BranchLinkExchangeImmediate:
            executeBranchLinkExchangeImmediate(inst.branch_link_exchange_imm);
            break;
        case ARMInstructionType::LoadStore:
            executeLoadStore(inst.load_store);
            break;
        case ARMInstructionType::HalfwordDataTransfer:
            executeHalfwordDataTransfer(inst.halfword_data_transfer);
            break;
        case ARMInstructionType::LoadStoreDual:
            executeLoadStoreDual(inst.load_store_dual);
            break;
        case ARMInstructionType::BlockDataTransfer:
            executeBlockDataTransfer(inst.block_data_transfer, instructionAddress);
            break;
        case ARMInstructionType::MovWide:
            executeMovWide(inst.mov_wide);
            break;
        case ARMInstructionType::MoveFromStatusRegister:
            executeMoveFromStatusRegister(inst.move_from_status_register);
            break;
        case ARMInstructionType::MoveToStatusRegister:
            executeMoveToStatusRegister(inst.move_to_status_register);
            break;
        case ARMInstructionType::CoprocessorRegisterTransfer:
            executeCoprocessorRegisterTransfer(inst.coprocessor_register_transfer);
            break;
        case ARMInstructionType::ChangeProcessorState:
            executeChangeProcessorState(inst.change_processor_state);
            break;
        case ARMInstructionType::SupervisorCall:
            takeSupervisorCall();
            break;
        case ARMInstructionType::MemoryBarrier:
            break;
        case ARMInstructionType::ClearExclusive:
            exclusiveMonitorAddress = UINT32_MAX;
            break;
        case ARMInstructionType::UQSub8:
            executeUqsub8(inst.uqsub8);
            break;
        case ARMInstructionType::Rev:
            executeRev(inst.rev);
            break;
        case ARMInstructionType::BitFieldInsert:
            executeBitFieldInsert(inst.bit_field_insert);
            break;
        case ARMInstructionType::BitFieldExtract:
            executeBitFieldExtract(inst.bit_field_extract);
            break;
        case ARMInstructionType::Multiply:
            executeMultiply(inst.multiply);
            break;
        case ARMInstructionType::Clz:
            executeClz(inst.clz);
            break;
        case ARMInstructionType::LoadExclusive:
            executeLoadExclusive(inst.load_exclusive);
            break;
        case ARMInstructionType::StoreExclusive:
            executeStoreExclusive(inst.store_exclusive);
            break;
        case ARMInstructionType::LoadExclusiveDouble:
            executeLoadExclusiveDouble(inst.load_exclusive_double);
            break;
        case ARMInstructionType::StoreExclusiveDouble:
            executeStoreExclusiveDouble(inst.store_exclusive_double);
            break;
        case ARMInstructionType::Hint:
            // NOP/YIELD/etc: nothing.
            break;
        case ARMInstructionType::StoreReturnState:
            executeStoreReturnState(inst.store_return_state);
            break;
        case ARMInstructionType::ReturnFromException:
            executeReturnFromException(inst.return_from_exception);
            break;
        case ARMInstructionType::BitwiseExclusiveOr:
            executeBitwiseExclusiveOr(inst.bitwise_exclusive_or);
            break;
        case ARMInstructionType::NeonModifiedImmediate:
            executeNEONModifiedImmediate(inst.neon_modified_immediate);
            break;
        case ARMInstructionType::BitwiseOr:
            executeBitwiseOr(inst.bitwise_or);
            break;
        case ARMInstructionType::IntegerAdd:
            executeIntegerAdd(inst.integer_add);
            break;
        case ARMInstructionType::VectorExtract:
            executeVectorExtract(inst.vector_extract);
            break;
        case ARMInstructionType::VectorShiftImmediate:
            executeVectorShiftImmediate(inst.vector_shift_immediate);
            break;
        case ARMInstructionType::ElementLoadStore:
            executeElementLoadStore(inst.element_load_store);
            break;
        case ARMInstructionType::ReverseElements:
            executeReverseElements(inst.reverse_elements);
            break;
        case ARMInstructionType::ExtensionRegisterLoadStore:
            executeExtensionRegisterLoadStore(inst.extension_register_load_store);
            break;
        case ARMInstructionType::VFPTwoRegisterTransfer:
            executeVFPTwoRegisterTransfer(inst.vfp_two_register_transfer);
            break;
        case ARMInstructionType::VFPDataProcessing:
            executeVFPDataProcessing(inst.vfp_data_processing);
            break;
        case ARMInstructionType::Neon:
            executeNEON(inst.neon);
            break;
        case ARMInstructionType::Media:
            executeMedia(inst.media);
            break;
        case ARMInstructionType::NeonStructureLoadStore:
            executeNEONStructureLoadStore(inst.neon_structure_load_store);
            break;
        default:
            lastError = CPUError{ CPUError::Kind::UnsupportedInstruction, rawWord, instructionAddress,
                                  MemoryAccessError(MemoryAccessError::Kind::UnmappedAddress, 0), "" };
            break;
    }
}

//=============================================================================
// ARM execute helpers
//=============================================================================

void ARMv7CPU::executeCoprocessorRegisterTransfer(const CoprocessorRegisterTransferInstruction& instr) {
    // Coprocessor 10/11 MCR/MRC is the VFP/Advanced SIMD register-transfer
    // space (VMOV, VMRS/VMSR, VDUP). Some of it remains usable with the unit
    // disabled, so it decides that for itself.
    if (instr.coprocessor == 10 || instr.coprocessor == 11) {
        executeVFPRegisterTransfer(instr);
        return;
    }
    if (instr.coprocessor != 15 || (cpsr.raw_value() & ModeBitsMask) == UserModeBits) {
        lastError = CPUError{ CPUError::Kind::UnsupportedInstruction, 0, currentInstructionAddress,
                              MemoryAccessError(MemoryAccessError::Kind::UnmappedAddress, currentInstructionAddress),
                              "unsupported or privileged coprocessor register transfer" };
        return;
    }
    if (instr.is_load) {
        const uint32_t value = cp15.read(instr.coprocessor, instr.opc1, instr.crn, instr.crm, instr.opc2);
        if (instr.rt == Registers::PcIndex) {
            cpsr.set_negative((value >> 31) != 0);
            cpsr.set_zero(((value >> 30) & 1u) != 0);
            cpsr.set_carry(((value >> 29) & 1u) != 0);
            cpsr.set_overflow(((value >> 28) & 1u) != 0);
        } else {
            registers[instr.rt] = value;
        }
    } else {
        cp15.write(instr.coprocessor, instr.opc1, instr.crn, instr.crm, instr.opc2,
                   instr.rt == Registers::PcIndex ? registers.pc_for_operand_read() : registers[instr.rt]);
    }
}

static uint32_t return_state_address(uint32_t base, bool increment, bool before) {
    if (increment) return before ? base + 4u : base;
    return before ? base - 8u : base - 4u;
}

void ARMv7CPU::executeStoreReturnState(const StoreReturnStateInstruction& instr) {
    uint32_t current_mode = cpsr.raw_value() & ModeBitsMask;
    if (bankKey(current_mode) == UserModeBits) return; // no SPSR in User/System
    uint32_t key = bankKey(instr.mode & ModeBitsMask);
    uint32_t base = bankedSP[key];
    uint32_t address = return_state_address(base, instr.increment, instr.before);
    try {
        writePhysical32(registers.lr(), address);
        writePhysical32(spsrForMode[bankKey(current_mode)], address + 4u);
    } catch (const MemoryAccessError& error) {
        if (!raiseDataAbort(error, address))
            lastError = CPUError{ CPUError::Kind::MemoryFault, 0, address, error, "" };
        return;
    } catch (...) {
        lastError = CPUError{ CPUError::Kind::MemoryFault, 0, address,
                              MemoryAccessError(MemoryAccessError::Kind::UnmappedAddress, address), "" };
        return;
    }
    if (instr.writeback) bankedSP[key] = instr.increment ? base + 8u : base - 8u;
}

void ARMv7CPU::executeReturnFromException(const ReturnFromExceptionInstruction& instr) {
    if ((cpsr.raw_value() & ModeBitsMask) == UserModeBits) return;
    uint32_t base = registers[instr.rn];
    uint32_t address = return_state_address(base, instr.increment, instr.before);
    uint32_t new_pc, new_cpsr;
    try {
        new_pc = readPhysical32(address);
        new_cpsr = readPhysical32(address + 4u);
    } catch (const MemoryAccessError& error) {
        if (!raiseDataAbort(error, address))
            lastError = CPUError{ CPUError::Kind::MemoryFault, 0, address, error, "" };
        return;
    } catch (...) {
        lastError = CPUError{ CPUError::Kind::MemoryFault, 0, address,
                              MemoryAccessError(MemoryAccessError::Kind::UnmappedAddress, address), "" };
        return;
    }
    if (instr.writeback) registers[instr.rn] = instr.increment ? base + 8u : base - 8u;
    returnFromException(new_pc, new_cpsr);
}

void ARMv7CPU::executeMovWide(const MovWideInstruction& instr) {
    if (instr.is_top) {
        registers[instr.rd] = (registers[instr.rd] & 0xFFFFu) | (static_cast<uint32_t>(instr.imm16) << 16);
    } else {
        registers[instr.rd] = instr.imm16;
    }
}

void ARMv7CPU::executeMoveFromStatusRegister(const MRSInstruction& instr) {
    registers[instr.rd] = instr.is_spsr ? savedProgramStatus(cpsr.raw_value() & ModeBitsMask) : cpsr.raw_value();
}

void ARMv7CPU::executeMoveToStatusRegister(const MSRInstruction& instr) {
    uint32_t value = 0;
    if (instr.source.type == MSRSourceType::Register) value = registers[instr.source.register_index];
    else value = instr.source.immediate;

    uint32_t writeMask = 0;
    for (int b = 0; b < 4; ++b) if (instr.field_mask & (1 << b)) {
        static const uint32_t masks[4] = { 0x000000FF, 0x0000FF00, 0x00FF0000, 0xFF000000 };
        writeMask |= masks[b];
    }

    if (instr.is_spsr) {
        uint32_t old = savedProgramStatus(cpsr.raw_value() & ModeBitsMask);
        setSavedProgramStatus((old & ~writeMask) | (value & writeMask), cpsr.raw_value() & ModeBitsMask);
        return;
    }
    uint32_t oldMode = cpsr.raw_value() & ModeBitsMask;
    cpsr.set_raw_value((cpsr.raw_value() & ~writeMask) | (value & writeMask));
    if (writeMask & 0xFFu) switchProcessorMode(oldMode, cpsr.raw_value() & ModeBitsMask);
}

void ARMv7CPU::executeChangeProcessorState(const ChangeProcessorStateInstruction& instr) {
    if ((cpsr.raw_value() & ModeBitsMask) == UserModeBits) return;
    if (instr.affects_irq) cpsr.set_irq_disabled(!instr.enable);
    if (instr.affects_fiq) cpsr.set_fiq_disabled(!instr.enable);
    if (instr.affects_abort) {
        cpsr.set_raw_value(instr.enable ? cpsr.raw_value() & ~(1u << 8) : cpsr.raw_value() | (1u << 8));
    }
    if (instr.changes_mode) {
        uint32_t oldMode = cpsr.raw_value() & ModeBitsMask;
        cpsr.set_raw_value((cpsr.raw_value() & ~ModeBitsMask) | (instr.mode & ModeBitsMask));
        switchProcessorMode(oldMode, cpsr.raw_value() & ModeBitsMask);
    }
}

void ARMv7CPU::executeUqsub8(const UQSub8Instruction& instr) {
    uint32_t rn = registers[instr.rn], rm = registers[instr.rm];
    uint32_t result = 0;
    for (int i = 0; i < 4; ++i) {
        int shift = i * 8;
        int a = static_cast<int>((rn >> shift) & 0xFF);
        int b = static_cast<int>((rm >> shift) & 0xFF);
        result |= static_cast<uint32_t>(std::max(0, a - b)) << shift;
    }
    registers[instr.rd] = result;
}

void ARMv7CPU::executeRev(const RevInstruction& instr) {
    uint32_t v = registers[instr.rm];
    registers[instr.rd] = ((v & 0xFF) << 24) | ((v & 0xFF00) << 8) | ((v >> 8) & 0xFF00) | (v >> 24);
}

void ARMv7CPU::executeBitFieldInsert(const BitFieldInsertInstruction& instr) {
    uint32_t source = (instr.source_register >= 0) ? registers[instr.source_register] : 0;
    uint32_t mask = (instr.width >= 32) ? 0xFFFFFFFFu : ((1u << instr.width) - 1u);
    uint32_t shiftedMask = mask << instr.lsb;
    registers[instr.rd] = (registers[instr.rd] & ~shiftedMask) | ((source & mask) << instr.lsb);
}

void ARMv7CPU::executeBitFieldExtract(const BitFieldExtractInstruction& instr) {
    uint32_t mask = (instr.width >= 32) ? 0xFFFFFFFFu : ((1u << instr.width) - 1u);
    registers[instr.rd] = (registers[instr.rn] >> instr.lsb) & mask;
}

void ARMv7CPU::executeClz(const ClzInstruction& instr) {
    uint32_t v = registers[instr.rm];
    int clz = 0;
    if (v == 0) { clz = 32; } else {
        uint32_t t = v;
        while ((t & 0x80000000u) == 0) { t <<= 1; clz += 1; }
    }
    registers[instr.rd] = static_cast<uint32_t>(clz);
}

void ARMv7CPU::executeMultiply(const MultiplyInstruction& instr) {
    uint32_t m = registers[instr.rm], s = registers[instr.rs];
    if (!instr.is_long()) {
        uint32_t product = m * s;
        uint32_t result;
        switch (instr.kind) {
            case MultiplyKind::Mla: result = product + registers[instr.ra]; break;
            case MultiplyKind::Mls: result = registers[instr.ra] - product; break;
            default: result = product; break;
        }
        registers[instr.rd] = result;
        if (instr.set_flags) {
            cpsr.set_negative((result >> 31) != 0);
            cpsr.set_zero(result == 0);
        }
        return;
    }
    uint64_t acc = (static_cast<uint64_t>(registers[instr.rd]) << 32) | registers[instr.ra];
    uint64_t product = static_cast<uint64_t>(m) * static_cast<uint64_t>(s);
    uint64_t result = 0;
    switch (instr.kind) {
        case MultiplyKind::Umull:   result = product; break;
        case MultiplyKind::Umlal:   result = product + acc; break;
        case MultiplyKind::Smull:   result = static_cast<uint64_t>(static_cast<int64_t>(static_cast<int32_t>(m)) * static_cast<int64_t>(static_cast<int32_t>(s))); break;
        case MultiplyKind::Smlal:   result = static_cast<uint64_t>(static_cast<int64_t>(static_cast<int32_t>(m)) * static_cast<int64_t>(static_cast<int32_t>(s))) + acc; break;
        case MultiplyKind::Umaal:   result = product + registers[instr.rd] + registers[instr.ra]; break;
        default: result = product; break;
    }
    registers[instr.ra] = static_cast<uint32_t>(result);
    registers[instr.rd] = static_cast<uint32_t>(result >> 32);
    if (instr.set_flags) {
        cpsr.set_negative(result >> 63 != 0);
        cpsr.set_zero(result == 0);
    }
}

void ARMv7CPU::executeDataProcessing(const DataProcessingInstruction& instr) {
    auto resolved = instr.operand2.resolve(registers, cpsr.carry());
    uint32_t shiftedValue = resolved.value;
    bool shiftedCarry = resolved.carry_out;

    uint32_t rnValue = dpop_uses_rn(instr.op) ? operandValue(instr.rn) : 0;

    uint32_t result = 0;
    bool carryOut = shiftedCarry;
    bool overflow = cpsr.overflow();

    switch (instr.op) {
        case DataProcessingOp::And:
        case DataProcessingOp::Tst: result = rnValue & shiftedValue; break;
        case DataProcessingOp::Eor:
        case DataProcessingOp::Teq: result = rnValue ^ shiftedValue; break;
        case DataProcessingOp::Orr: result = rnValue | shiftedValue; break;
        case DataProcessingOp::Bic: result = rnValue & ~shiftedValue; break;
        case DataProcessingOp::Mov: result = shiftedValue; break;
        case DataProcessingOp::Mvn: result = ~shiftedValue; break;
        case DataProcessingOp::Add:
        case DataProcessingOp::Cmn: {
            auto r = ALU::add(rnValue, shiftedValue);
            result = r.value; carryOut = r.carry_out; overflow = r.overflow;
            break;
        }
        case DataProcessingOp::Adc: {
            auto r = ALU::add_with_carry(rnValue, shiftedValue, cpsr.carry());
            result = r.value; carryOut = r.carry_out; overflow = r.overflow;
            break;
        }
        case DataProcessingOp::Sub:
        case DataProcessingOp::Cmp: {
            auto r = ALU::subtract(rnValue, shiftedValue);
            result = r.value; carryOut = r.carry_out; overflow = r.overflow;
            break;
        }
        case DataProcessingOp::Sbc: {
            auto r = ALU::subtract_with_carry(rnValue, shiftedValue, cpsr.carry());
            result = r.value; carryOut = r.carry_out; overflow = r.overflow;
            break;
        }
        case DataProcessingOp::Rsb: {
            auto r = ALU::subtract(shiftedValue, rnValue);
            result = r.value; carryOut = r.carry_out; overflow = r.overflow;
            break;
        }
        case DataProcessingOp::Rsc: {
            auto r = ALU::subtract_with_carry(shiftedValue, rnValue, cpsr.carry());
            result = r.value; carryOut = r.carry_out; overflow = r.overflow;
            break;
        }
    }

    if (!dpop_is_comparison(instr.op)) registers[instr.rd] = result;

    uint32_t modeBits = cpsr.raw_value() & ModeBitsMask;
    bool isExceptionReturn = instr.set_flags && instr.rd == Registers::PcIndex && !dpop_is_comparison(instr.op)
        && modeBits != UserModeBits && modeBits != SystemModeBits && savedProgramStatus(modeBits) != 0;

    if (instr.set_flags && !isExceptionReturn) {
        if (instr.rd != Registers::PcIndex || dpop_is_comparison(instr.op)) {
            cpsr.set_negative((result >> 31) != 0);
            cpsr.set_zero(result == 0);
            cpsr.set_carry(dpop_is_logical(instr.op) ? shiftedCarry : carryOut);
            if (!dpop_is_logical(instr.op)) cpsr.set_overflow(overflow);
        }
    }

    if (instr.rd == Registers::PcIndex && !dpop_is_comparison(instr.op)) {
        if (isExceptionReturn) {
            uint32_t savedCPSR = savedProgramStatus(modeBits);
            cpsr.set_raw_value(savedCPSR);
            currentInstructionITState = 0;
            switchProcessorMode(modeBits, cpsr.raw_value() & ModeBitsMask);
            registers.set_pc(result);
        } else {
            cpsr.set_thumb_state((result & 1u) != 0);
            registers.set_pc(result & ~1u);
        }
    }
}

void ARMv7CPU::executeBranch(const BranchInstruction& instr) {
    uint32_t target = static_cast<uint32_t>(static_cast<int32_t>(registers.pc_for_operand_read()) + instr.signed_offset);
    if (instr.link) registers.set_lr(registers.pc());
    registers.set_pc(target);
}

void ARMv7CPU::executeBranchExchange(const BranchExchangeInstruction& instr, uint32_t instructionAddress) {
    (void)instructionAddress;
    uint32_t target = operandValue(instr.rm);
    if (instr.link) registers.set_lr(registers.pc());
    cpsr.set_thumb_state((target & 1u) != 0);
    registers.set_pc(target & ~1u);
}

void ARMv7CPU::executeBranchLinkExchangeImmediate(const BranchLinkExchangeImmediateInstruction& instr) {
    uint32_t target = static_cast<uint32_t>(static_cast<int32_t>(registers.pc_for_operand_read()) + instr.signed_offset);
    registers.set_lr(registers.pc());
    cpsr.set_thumb_state(true);
    registers.set_pc(target);
}

//=============================================================================
// Load/store
//=============================================================================

void ARMv7CPU::executeLoadStore(const LoadStoreInstruction& instr) {
    uint32_t base = operandValue(instr.rn);
    uint32_t offsetValue = 0;
    if (instr.offset.type == HalfwordTransferOffsetType::Immediate) offsetValue = instr.offset.immediate;
    else offsetValue = operandValue(instr.offset.register_index);

    uint32_t offsetAddress = instr.add_offset ? base + offsetValue : base - offsetValue;
    uint32_t transferAddress = instr.pre_indexed ? offsetAddress : base;

    try {
        if (instr.is_load) {
            uint32_t value = readData(transferAddress, instr.is_byte ? 1 : 4);
            if (instr.rd == Registers::PcIndex) {
                cpsr.set_thumb_state((value & 1u) != 0);
                registers.set_pc(value & ~1u);
            } else {
                registers[instr.rd] = value;
            }
        } else {
            writeData(operandValue(instr.rd), transferAddress, instr.is_byte ? 1 : 4);
        }
    } catch (const MemoryAccessError& error) {
        if (!raiseDataAbort(error, transferAddress))
            lastError = CPUError{ CPUError::Kind::MemoryFault, 0, transferAddress,
                                      error, "" };
        return;
    } catch (const std::exception& error) {
        lastError = CPUError{ CPUError::Kind::UnimplementedHardwareFeature, 0, transferAddress,
                              MemoryAccessError(MemoryAccessError::Kind::UnmappedAddress, transferAddress), error.what() };
        return;
    }

    if (instr.pre_indexed) {
        if (instr.writeback) registers[instr.rn] = offsetAddress;
    } else {
        registers[instr.rn] = offsetAddress;
    }
}

void ARMv7CPU::executeHalfwordDataTransfer(const HalfwordDataTransferInstruction& instr) {
    uint32_t base = operandValue(instr.rn);
    uint32_t offsetValue = 0;
    if (instr.offset.type == HalfwordTransferOffsetType::Immediate) offsetValue = instr.offset.immediate;
    else offsetValue = operandValue(instr.offset.register_index);

    uint32_t offsetAddress = instr.add_offset ? base + offsetValue : base - offsetValue;
    uint32_t transferAddress = instr.pre_indexed ? offsetAddress : base;

    try {
        if (instr.is_load) {
            uint32_t value = 0;
            switch (instr.kind) {
                case HalfwordTransferKind::UnsignedHalfword:
                    value = readPhysical16(transferAddress); break;
                case HalfwordTransferKind::SignedByte:
                    value = static_cast<uint32_t>(static_cast<int8_t>(readPhysical8(transferAddress))); break;
                case HalfwordTransferKind::SignedHalfword:
                    value = static_cast<uint32_t>(static_cast<int16_t>(readPhysical16(transferAddress))); break;
            }
            registers[instr.rd] = value;
        } else {
            writePhysical16(static_cast<uint16_t>(operandValue(instr.rd)), transferAddress);
        }
    } catch (...) {
        lastError = CPUError{ CPUError::Kind::MemoryFault, 0, transferAddress,
                              MemoryAccessError(MemoryAccessError::Kind::UnmappedAddress, transferAddress), "" };
        return;
    }

    if (instr.pre_indexed) {
        if (instr.writeback) registers[instr.rn] = offsetAddress;
    } else {
        registers[instr.rn] = offsetAddress;
    }
}

void ARMv7CPU::executeLoadStoreDual(const LoadStoreDualInstruction& instr) {
    uint32_t base = operandValue(instr.rn);
    uint32_t offsetValue = 0;
    if (instr.offset.type == HalfwordTransferOffsetType::Immediate) offsetValue = instr.offset.immediate;
    else offsetValue = operandValue(instr.offset.register_index);

    uint32_t offsetAddress = instr.add_offset ? base + offsetValue : base - offsetValue;
    uint32_t transferAddress = instr.pre_indexed ? offsetAddress : base;

    try {
        if (instr.is_load) {
            registers[instr.rt] = readPhysical32(transferAddress);
            registers[instr.rt + 1] = readPhysical32(transferAddress + 4);
        } else {
            writePhysical32(registers[instr.rt], transferAddress);
            writePhysical32(registers[instr.rt + 1], transferAddress + 4);
        }
    } catch (...) {
        lastError = CPUError{ CPUError::Kind::MemoryFault, 0, transferAddress,
                              MemoryAccessError(MemoryAccessError::Kind::UnmappedAddress, transferAddress), "" };
        return;
    }

    if (instr.pre_indexed) {
        if (instr.writeback) registers[instr.rn] = offsetAddress;
    } else {
        registers[instr.rn] = offsetAddress;
    }
}

void ARMv7CPU::executeBlockDataTransfer(const BlockDataTransferInstruction& instr, uint32_t instructionAddress) {
    (void)instructionAddress;
    uint32_t base = operandValue(instr.rn);
    int count = 0;
    for (int i = 0; i < 16; ++i) if ((instr.register_list >> i) & 1) count++;
    if (count == 0) return;
    uint32_t transferSize = static_cast<uint32_t>(count) * 4;

    uint32_t startAddress;
    if (instr.add_offset) {
        startAddress = instr.pre_indexed ? base + 4 : base;
    } else {
        startAddress = instr.pre_indexed ? base - transferSize : base - transferSize + 4;
    }

    bool usesUserBank = instr.user_registers;
    uint32_t address = startAddress;

    try {
        for (int i = 0; i < 16; ++i) {
            if (!((instr.register_list >> i) & 1)) continue;
            if (instr.is_load) {
                uint32_t val = readPhysical32(address);
                if (usesUserBank) setUserBankRegister(i, val);
                else registers[i] = val;
            } else {
                writePhysical32(usesUserBank ? userBankRegister(i) : operandValue(i), address);
            }
            address += 4;
        }
    } catch (...) {
        lastError = CPUError{ CPUError::Kind::MemoryFault, 0, address,
                              MemoryAccessError(MemoryAccessError::Kind::UnmappedAddress, address), "" };
        return;
    }

    if (instr.writeback) {
        registers[instr.rn] = instr.add_offset ? base + transferSize : base - transferSize;
    }
}

void ARMv7CPU::executeLoadExclusive(const LoadExclusiveInstruction& instr) {
    uint32_t address = operandValue(instr.rn) + instr.offset;
    try {
        uint32_t val = readPhysical32(address);
        registers[instr.rt] = val;
        exclusiveMonitorAddress = address;
    } catch (...) {
        lastError = CPUError{ CPUError::Kind::MemoryFault, 0, address,
                              MemoryAccessError(MemoryAccessError::Kind::UnmappedAddress, address), "" };
    }
}

void ARMv7CPU::executeStoreExclusive(const StoreExclusiveInstruction& instr) {
    uint32_t address = operandValue(instr.rn) + instr.offset;
    if (exclusiveMonitorAddress != address) {
        registers[instr.rd] = 1;
        return;
    }
    exclusiveMonitorAddress = UINT32_MAX;
    try {
        writePhysical32(registers[instr.rt], address);
        registers[instr.rd] = 0;
    } catch (...) {
        lastError = CPUError{ CPUError::Kind::MemoryFault, 0, address,
                              MemoryAccessError(MemoryAccessError::Kind::UnmappedAddress, address), "" };
    }
}

void ARMv7CPU::executeLoadExclusiveDouble(const LoadExclusiveDoubleInstruction& instr) {
    uint32_t address = operandValue(instr.rn);
    try {
        registers[instr.rt] = readPhysical32(address);
        registers[instr.rt2] = readPhysical32(address + 4);
        exclusiveMonitorAddress = address;
    } catch (...) {
        lastError = CPUError{ CPUError::Kind::MemoryFault, 0, address,
                              MemoryAccessError(MemoryAccessError::Kind::UnmappedAddress, address), "" };
    }
}

void ARMv7CPU::executeStoreExclusiveDouble(const StoreExclusiveDoubleInstruction& instr) {
    uint32_t address = operandValue(instr.rn);
    if (exclusiveMonitorAddress != address) {
        registers[instr.rd] = 1;
        return;
    }
    exclusiveMonitorAddress = UINT32_MAX;
    try {
        writePhysical32(registers[instr.rt], address);
        writePhysical32(registers[instr.rt2], address + 4);
        registers[instr.rd] = 0;
    } catch (...) {
        lastError = CPUError{ CPUError::Kind::MemoryFault, 0, address,
                              MemoryAccessError(MemoryAccessError::Kind::UnmappedAddress, address), "" };
    }
}

//=============================================================================
// Thumb execute helpers
//=============================================================================

void ARMv7CPU::executeThumbInstruction(const ThumbInstruction& inst, uint32_t instructionAddress) {
    (void)instructionAddress;
    if (!cpsr.is_satisfied(inst.condition)) return;

    switch (inst.type) {
        case ThumbInstructionType::ShiftImmediate:
            executeThumbShiftImmediate(inst.shiftImmediate);
            break;
        case ThumbInstructionType::AddSub:
            executeThumbAddSub(inst.addSub, instructionAddress);
            break;
        case ThumbInstructionType::Immediate:
            executeThumbImmediate(inst.immediate);
            break;
        case ThumbInstructionType::ALU:
            executeThumbALU(inst.alu);
            break;
        case ThumbInstructionType::HiRegister:
            executeThumbBranchExchange(inst.branchExchange, instructionAddress);
            break;
        case ThumbInstructionType::LoadPCRelative:
            executeThumbLoadPCRelative(inst.loadPCRelative, instructionAddress);
            break;
        case ThumbInstructionType::LoadStoreRegisterOffset:
            executeThumbLoadStoreRegisterOffset(inst.loadStoreRegisterOffset);
            break;
        case ThumbInstructionType::LoadStoreImmediate:
            executeThumbLoadStoreImmediate(inst.loadStoreImmediate);
            break;
        case ThumbInstructionType::BlockDataTransfer:
            executeThumbBlockDataTransfer(inst.blockDataTransfer);
            break;
        case ThumbInstructionType::AdjustStack:
            executeThumbAdjustStack(inst.adjustStack);
            break;
        case ThumbInstructionType::CompareBranch:
            executeThumbCompareBranch(inst.compareBranch, instructionAddress);
            break;
        case ThumbInstructionType::Extend:
            executeThumbExtend(inst.extend);
            break;
        case ThumbInstructionType::PushPop:
            executeThumbPushPop(inst.pushPop);
            break;
        case ThumbInstructionType::It:
            executeThumbIt(inst.it);
            break;
        case ThumbInstructionType::ReverseBytes:
            executeThumbReverseBytes(inst.reverseBytes);
            break;
        case ThumbInstructionType::ConditionalBranch:
            executeThumbConditionalBranch(inst.conditionalBranch);
            break;
        case ThumbInstructionType::Branch:
            executeThumbBranch(inst.branch);
            break;
        case ThumbInstructionType::BranchWide:
            executeThumbBranchWide(inst.branchWide, instructionAddress);
            break;
        case ThumbInstructionType::BranchLink:
            executeThumbBranchLink(inst.branchLink, instructionAddress);
            break;
        case ThumbInstructionType::MoveWide:
            executeThumbMovWide(inst.movWide);
            break;
        case ThumbInstructionType::AddWide: {
            const ThumbAddWideInstruction& op = inst.addWide;
            registers[op.rd] = op.subtract ? registers[op.rn] - op.imm12 : registers[op.rn] + op.imm12;
            break;
        }
        case ThumbInstructionType::Adr: {
            const ThumbAdrInstruction& op = inst.adr;
            const uint32_t base = (instructionAddress + 4) & ~3u;
            registers[op.rd] = op.subtract ? base - op.imm12 : base + op.imm12;
            break;
        }
        case ThumbInstructionType::BitFieldExtract: {
            const ThumbBitFieldExtractInstruction& op = inst.bitFieldExtract;
            const uint32_t mask = op.width == 32 ? 0xFFFFFFFFu : ((1u << op.width) - 1u);
            uint32_t value = (registers[op.rn] >> op.lsb) & mask;
            if (op.is_signed && op.width < 32 && (value & (1u << (op.width - 1)))) value |= ~mask;
            registers[op.rd] = value;
            break;
        }
        case ThumbInstructionType::BitFieldInsert: {
            const ThumbBitFieldInsertInstruction& op = inst.bitFieldInsert;
            const uint32_t mask = op.width == 32 ? 0xFFFFFFFFu : ((1u << op.width) - 1u);
            const uint32_t shifted_mask = mask << op.lsb;
            const uint32_t source = op.source_register < 0 ? 0 : registers[op.source_register];
            registers[op.rd] = (registers[op.rd] & ~shifted_mask) | ((source & mask) << op.lsb);
            break;
        }
        case ThumbInstructionType::Hint:
            // WFI handled elsewhere; NOP/YIELD/etc are no-ops.
            break;
        default: {
            // Thumb-2's VFP/Advanced SIMD encodings are ARM words in
            // disguise, and its media/DSP encodings share the ARM media
            // executor. The basic Thumb decoder leaves both unsupported.
            uint16_t hw0 = readPhysical16(instructionAddress);
            bool wide = (hw0 >> 11) >= 0b11101;
            uint16_t hw1 = wide ? readPhysical16(instructionAddress + 2) : 0;
            uint32_t word = (static_cast<uint32_t>(hw1) << 16) | hw0;
            ARMInstruction armInst = decodeThumbExtended(hw0, hw1);
            if (armInst.type == ARMInstructionType::Unsupported ||
                armInst.type == ARMInstructionType::Undefined) {
                lastError = CPUError{ CPUError::Kind::UnsupportedInstruction, word, instructionAddress,
                                      MemoryAccessError(MemoryAccessError::Kind::UnmappedAddress, 0), "" };
            } else {
                executeInstruction(armInst, word, instructionAddress);
            }
            break;
        }
    }
}

void ARMv7CPU::executeThumbShiftImmediate(const ThumbShiftImmediateInstruction& instr) {
    auto resolved = ShifterOperand::shifted_register(instr.rm, instr.shiftType, instr.imm5)
        .resolve(registers, cpsr.carry());
    registers[instr.rd] = resolved.value;
    cpsr.set_negative((resolved.value >> 31) != 0);
    cpsr.set_zero(resolved.value == 0);
    cpsr.set_carry(resolved.carry_out);
}

void ARMv7CPU::executeThumbAddSub(const ThumbAddSubInstruction& instr, uint32_t instructionAddress) {
    uint32_t rn = instr.rn == Registers::PcIndex ? instructionAddress + 4 : operandValue(instr.rn);
    uint32_t rm;
    bool carryOut = cpsr.carry();
    bool overflow = cpsr.overflow();
    if (instr.operand2 == ThumbAddSubInstruction::Operand2::Immediate) {
        rm = instr.data.immediate;
    } else {
        rm = operandValue(instr.data.registerIndex);
    }

    uint32_t result;
    if (instr.isSub) {
        auto r = ALU::subtract(rn, rm);
        result = r.value; carryOut = r.carry_out; overflow = r.overflow;
    } else {
        auto r = ALU::add(rn, rm);
        result = r.value; carryOut = r.carry_out; overflow = r.overflow;
    }
    registers[instr.rd] = result;
    cpsr.set_negative((result >> 31) != 0);
    cpsr.set_zero(result == 0);
    cpsr.set_carry(carryOut);
    cpsr.set_overflow(overflow);
}

void ARMv7CPU::executeThumbImmediate(const ThumbImmediateInstruction& instr) {
    uint32_t rdn = registers[instr.rdn];
    switch (instr.op) {
        case ThumbImmediateOp::Mov: registers[instr.rdn] = instr.imm8; break;
        case ThumbImmediateOp::Cmp: {
            auto r = ALU::subtract(rdn, instr.imm8);
            cpsr.set_negative((r.value >> 31) != 0);
            cpsr.set_zero(r.value == 0);
            cpsr.set_carry(r.carry_out);
            cpsr.set_overflow(r.overflow);
            break;
        }
        case ThumbImmediateOp::Add: {
            auto r = ALU::add(rdn, instr.imm8);
            registers[instr.rdn] = r.value;
            cpsr.set_negative((r.value >> 31) != 0);
            cpsr.set_zero(r.value == 0);
            cpsr.set_carry(r.carry_out);
            cpsr.set_overflow(r.overflow);
            break;
        }
        case ThumbImmediateOp::Sub: {
            auto r = ALU::subtract(rdn, instr.imm8);
            registers[instr.rdn] = r.value;
            cpsr.set_negative((r.value >> 31) != 0);
            cpsr.set_zero(r.value == 0);
            cpsr.set_carry(r.carry_out);
            cpsr.set_overflow(r.overflow);
            break;
        }
    }
}

void ARMv7CPU::executeThumbALU(const ThumbAluInstruction& instr) {
    uint32_t rdn = registers[instr.rdn];
    uint32_t rm = registers[instr.rm];
    uint32_t result = 0;
    bool carry = cpsr.carry();
    bool overflow = cpsr.overflow();

    switch (instr.op) {
        case ThumbDataProcessingOp::And:  result = rdn & rm; break;
        case ThumbDataProcessingOp::Eor:  result = rdn ^ rm; break;
        case ThumbDataProcessingOp::Orr:  result = rdn | rm; break;
        case ThumbDataProcessingOp::Bic:  result = rdn & ~rm; break;
        case ThumbDataProcessingOp::Mvn:  result = ~rm; break;
        case ThumbDataProcessingOp::Adc: {
            const AluAddResult r = ALU::add_with_carry(rdn, rm, cpsr.carry());
            result = r.value; carry = r.carry_out; overflow = r.overflow; break;
        }
        case ThumbDataProcessingOp::Sbc: {
            const AluAddResult r = ALU::subtract_with_carry(rdn, rm, cpsr.carry());
            result = r.value; carry = r.carry_out; overflow = r.overflow; break;
        }
        case ThumbDataProcessingOp::Neg: {
            auto r = ALU::subtract(0, rm); result = r.value; carry = r.carry_out; overflow = r.overflow; break;
        }
        case ThumbDataProcessingOp::Cmp: {
            auto r = ALU::subtract(rdn, rm);
            cpsr.set_negative((r.value >> 31) != 0);
            cpsr.set_zero(r.value == 0);
            cpsr.set_carry(r.carry_out);
            cpsr.set_overflow(r.overflow);
            return;
        }
        case ThumbDataProcessingOp::Cmn: {
            auto r = ALU::add(rdn, rm);
            cpsr.set_negative((r.value >> 31) != 0);
            cpsr.set_zero(r.value == 0);
            cpsr.set_carry(r.carry_out);
            cpsr.set_overflow(r.overflow);
            return;
        }
        case ThumbDataProcessingOp::Tst: {
            uint32_t t = rdn & rm;
            cpsr.set_negative((t >> 31) != 0);
            cpsr.set_zero(t == 0);
            cpsr.set_carry(carry);
            return;
        }
        case ThumbDataProcessingOp::Lsl:
        case ThumbDataProcessingOp::Lsr:
        case ThumbDataProcessingOp::Asr:
        case ThumbDataProcessingOp::Ror: {
            auto resolved = ShifterOperand::shifted_register_by_register(instr.rdn, instr.op == ThumbDataProcessingOp::Lsl ? ShiftType::LSL :
                instr.op == ThumbDataProcessingOp::Lsr ? ShiftType::LSR :
                instr.op == ThumbDataProcessingOp::Asr ? ShiftType::ASR : ShiftType::ROR, instr.rm)
                .resolve(registers, cpsr.carry());
            result = resolved.value; carry = resolved.carry_out; break;
        }
        case ThumbDataProcessingOp::Mul: {
            result = rdn * rm;
            cpsr.set_negative((result >> 31) != 0);
            cpsr.set_zero(result == 0);
            return;
        }
    }
    registers[instr.rdn] = result;
    cpsr.set_negative((result >> 31) != 0);
    cpsr.set_zero(result == 0);
    cpsr.set_carry(carry);
    cpsr.set_overflow(overflow);
}

void ARMv7CPU::executeThumbBranchExchange(const ThumbBranchExchangeInstruction& instr, uint32_t instructionAddress) {
    uint32_t target = instr.rm == Registers::PcIndex ? instructionAddress + 4 : registers[instr.rm];
    if (instr.link) registers.set_lr(registers.pc());
    cpsr.set_thumb_state((target & 1u) != 0);
    registers.set_pc(target & ~1u);
}

void ARMv7CPU::executeThumbLoadPCRelative(const ThumbLoadPCRelativeInstruction& instr, uint32_t instructionAddress) {
    uint32_t addr = ((instructionAddress + 4) & ~3u) + instr.offset;
    registers[instr.rt] = readPhysical32(addr);
}

void ARMv7CPU::executeThumbLoadStoreRegisterOffset(const ThumbLoadStoreRegisterOffsetInstruction& instr) {
    uint32_t base = operandValue(instr.rn);
    uint32_t rm = operandValue(instr.rm);
    uint32_t address = base + rm;
    try {
        switch (instr.op) {
            case ThumbLoadStoreRegOffsetOp::StrB: writePhysical8(static_cast<uint8_t>(registers[instr.rd]), address); break;
            case ThumbLoadStoreRegOffsetOp::StrH: writePhysical16(static_cast<uint16_t>(registers[instr.rd]), address); break;
            case ThumbLoadStoreRegOffsetOp::Str: writePhysical32(registers[instr.rd], address); break;
            case ThumbLoadStoreRegOffsetOp::LdrSB: registers[instr.rd] = static_cast<uint32_t>(static_cast<int8_t>(readPhysical8(address))); break;
            case ThumbLoadStoreRegOffsetOp::LdrH: registers[instr.rd] = readPhysical16(address); break;
            case ThumbLoadStoreRegOffsetOp::Ldr: registers[instr.rd] = readPhysical32(address); break;
            case ThumbLoadStoreRegOffsetOp::LdrB: registers[instr.rd] = readPhysical8(address); break;
        }
    } catch (...) {
        lastError = CPUError{ CPUError::Kind::MemoryFault, 0, address,
                              MemoryAccessError(MemoryAccessError::Kind::UnmappedAddress, address), "" };
    }
}

void ARMv7CPU::executeThumbLoadStoreImmediate(const ThumbLoadStoreImmediateInstruction& instr) {
    uint32_t base = operandValue(instr.rn);
    uint32_t address = base + instr.offset;
    int width = 4;
    if (instr.size == ThumbLoadStoreSize::Byte) width = 1;
    else if (instr.size == ThumbLoadStoreSize::Halfword) width = 2;
    try {
        if (instr.is_load) {
            if (width == 1) registers[instr.rt] = readPhysical8(address);
            else if (width == 2) registers[instr.rt] = readPhysical16(address);
            else registers[instr.rt] = readPhysical32(address);
        } else {
            if (width == 1) writePhysical8(static_cast<uint8_t>(registers[instr.rt]), address);
            else if (width == 2) writePhysical16(static_cast<uint16_t>(registers[instr.rt]), address);
            else writePhysical32(registers[instr.rt], address);
        }
    } catch (...) {
        lastError = CPUError{ CPUError::Kind::MemoryFault, 0, address,
                              MemoryAccessError(MemoryAccessError::Kind::UnmappedAddress, address), "" };
    }
}

void ARMv7CPU::executeThumbBlockDataTransfer(const ThumbBlockDataTransferInstruction& instr) {
    uint32_t base = operandValue(instr.rn);
    int count = 0;
    for (int i = 0; i < 16; ++i) if ((instr.register_list >> i) & 1) count++;
    if (count == 0) return;
    uint32_t transferSize = static_cast<uint32_t>(count) * 4;

    uint32_t startAddress;
    if (instr.is_increment) {
        startAddress = base;
    } else {
        startAddress = base - transferSize;
    }

    uint32_t address = startAddress;
    try {
        for (int i = 0; i < 16; ++i) {
            if (!((instr.register_list >> i) & 1)) continue;
            if (instr.is_load) registers[i] = readPhysical32(address);
            else writePhysical32(registers[i], address);
            address += 4;
        }
    } catch (...) {
        lastError = CPUError{ CPUError::Kind::MemoryFault, 0, address,
                              MemoryAccessError(MemoryAccessError::Kind::UnmappedAddress, address), "" };
        return;
    }

    if (instr.writeback) {
        registers[instr.rn] = instr.is_increment ? base + transferSize : base - transferSize;
    }
}

void ARMv7CPU::executeThumbAdjustStack(const ThumbAdjustStackInstruction& instr) {
    if (instr.subtract) registers.set_sp(registers.sp() - instr.imm7);
    else registers.set_sp(registers.sp() + instr.imm7);
}

void ARMv7CPU::executeThumbCompareBranch(const ThumbCompareBranchInstruction& instr, uint32_t instructionAddress) {
    uint32_t rn = registers[instr.rn];
    bool zero = (rn == 0);
    bool taken = instr.branch_if_nonzero ? !zero : zero;
    if (taken) {
        registers.set_pc(instructionAddress + 4 + instr.offset);
    }
}

void ARMv7CPU::executeThumbExtend(const ThumbExtendInstruction& instr) {
    uint32_t rm = registers[instr.rm];
    uint32_t result = 0;
    switch (instr.kind) {
        case ThumbExtendKind::SXTB: result = static_cast<uint32_t>(static_cast<int8_t>(rm)); break;
        case ThumbExtendKind::UXTB: result = rm & 0xFFu; break;
        case ThumbExtendKind::SXTH: result = static_cast<uint32_t>(static_cast<int16_t>(rm)); break;
        case ThumbExtendKind::UXTH: result = rm & 0xFFFFu; break;
    }
    registers[instr.rd] = result;
}

void ARMv7CPU::executeThumbPushPop(const ThumbPushPopInstruction& instr) {
    uint32_t base = operandValue(13); // SP
    int count = 0;
    for (int i = 0; i < 16; ++i) if ((instr.register_list >> i) & 1) count++;
    uint32_t address = instr.is_load ? base : base; // POP: ascending, PUSH: descending handled simply
    try {
        if (instr.is_load) {
            for (int i = 0; i < 16; ++i) {
                if (!((instr.register_list >> i) & 1)) continue;
                registers[i] = readPhysical32(address);
                address += 4;
            }
        } else {
            for (int i = 0; i < 16; ++i) {
                if (!((instr.register_list >> i) & 1)) continue;
                writePhysical32(registers[i], address);
                address += 4;
            }
        }
    } catch (...) {
        lastError = CPUError{ CPUError::Kind::MemoryFault, 0, address,
                              MemoryAccessError(MemoryAccessError::Kind::UnmappedAddress, address), "" };
        return;
    }
    registers.set_sp(base + static_cast<uint32_t>(count) * 4);
    // PC load: if PC in list, it's already loaded into registers[15]; set thumb from bit0
    if (instr.is_load && ((instr.register_list >> 15) & 1)) {
        cpsr.set_thumb_state((registers.pc() & 1u) != 0);
        registers.set_pc(registers.pc() & ~1u);
    }
}

void ARMv7CPU::executeThumbIt(const ThumbItInstruction& instr) {
    itState = (instr.first_condition << 4) | instr.mask;
}

void ARMv7CPU::executeThumbReverseBytes(const ThumbReverseBytesInstruction& instr) {
    uint32_t v = registers[instr.rm];
    uint32_t result = 0;
    switch (instr.kind) {
        case ThumbReverseBytesKind::Rev:
            result = ((v & 0xFF) << 24) | ((v & 0xFF00) << 8) | ((v >> 8) & 0xFF00) | (v >> 24);
            break;
        case ThumbReverseBytesKind::Rev16:
            result = ((v & 0xFFFF) << 16) | ((v >> 16) & 0xFFFF);
            break;
        case ThumbReverseBytesKind::RevSH: {
            int16_t lo = static_cast<int16_t>(v & 0xFFFF);
            result = static_cast<uint32_t>(static_cast<uint16_t>(static_cast<int32_t>(lo) << 16 >> 16));
            result = ((result & 0xFF) << 8) | ((result >> 8) & 0xFF);
            break;
        }
    }
    registers[instr.rd] = result;
}

void ARMv7CPU::executeThumbConditionalBranch(const ThumbConditionalBranchInstruction& instr) {
    if (cpsr.is_satisfied(instr.condition)) {
        registers.set_pc(currentInstructionAddress + 4 + static_cast<uint32_t>(instr.signed_offset));
    }
}

void ARMv7CPU::executeThumbBranch(const ThumbBranchInstruction& instr) {
    registers.set_pc(currentInstructionAddress + 4 + static_cast<uint32_t>(instr.signed_offset));
}

void ARMv7CPU::executeThumbBranchWide(const ThumbBranchWideInstruction& instr, uint32_t instructionAddress) {
    if (cpsr.is_satisfied(instr.condition))
        registers.set_pc(instructionAddress + 4 + static_cast<uint32_t>(instr.signed_offset));
}

void ARMv7CPU::executeThumbBranchLink(const ThumbBranchLinkInstruction& instr, uint32_t instructionAddress) {
    const uint32_t next = instructionAddress + 4;
    registers.set_lr(next | 1u);
    const uint32_t target = next + static_cast<uint32_t>(instr.signed_offset);
    if (instr.switches_to_arm) {
        cpsr.set_thumb_state(false);
        registers.set_pc(target & ~3u);
    } else {
        registers.set_pc(target);
    }
}

void ARMv7CPU::executeThumbMovWide(const ThumbMovWideInstruction& instr) {
    if (instr.is_top)
        registers[instr.rd] = (registers[instr.rd] & 0x0000FFFFu) | (static_cast<uint32_t>(instr.imm16) << 16);
    else
        registers[instr.rd] = instr.imm16;
}

//=============================================================================
// Extended decoding: VFP, Advanced SIMD and media spaces
//=============================================================================

namespace {

inline uint32_t wf(uint32_t word, int high, int low) {
    int width = high - low + 1;
    uint32_t mask = width >= 32 ? 0xFFFFFFFFu : ((1u << width) - 1u);
    return (word >> low) & mask;
}
inline bool wb(uint32_t word, int index) { return ((word >> index) & 1u) != 0; }

ARMInstruction unsupported_extended() {
    ARMInstruction inst;
    inst.type = ARMInstructionType::Unsupported;
    return inst;
}

void set_neon(ARMInstruction& out, NEONInstruction::Operation op, int esize,
              bool uns, bool quad, int d, int n, int m) {
    out.type = ARMInstructionType::Neon;
    out.neon = NEONInstruction();
    out.neon.operation = op;
    out.neon.esize = esize;
    out.neon.unsigned_op = uns;
    out.neon.is_quad = quad;
    out.neon.d = d;
    out.neon.n = n;
    out.neon.m = m;
}

uint64_t vfp_expand_immediate(uint32_t imm8, bool is_double) {
    uint64_t sign = (imm8 >> 7) & 1u;
    uint64_t b = (imm8 >> 6) & 1u;
    uint64_t cd = (imm8 >> 4) & 0x3u;
    uint64_t efgh = imm8 & 0xFu;
    if (is_double) {
        uint64_t exponent = ((b ^ 1u) << 10) | ((b != 0 ? 0xFFu : 0u) << 2) | cd;
        return (sign << 63) | (exponent << 52) | (efgh << 48);
    }
    uint64_t exponent = ((b ^ 1u) << 7) | ((b != 0 ? 0x1Fu : 0u) << 2) | cd;
    return (sign << 31) | (exponent << 23) | (efgh << 19);
}

uint64_t advanced_simd_expand_immediate(bool op, uint32_t cmode, uint32_t imm8) {
    auto replicate32 = [](uint32_t value) -> uint64_t {
        return static_cast<uint64_t>(value) | (static_cast<uint64_t>(value) << 32);
    };
    auto replicate16 = [](uint32_t value) -> uint64_t {
        uint64_t v = value & 0xFFFFu;
        return v | (v << 16) | (v << 32) | (v << 48);
    };
    switch (cmode >> 1) {
        case 0b000: return replicate32(imm8);
        case 0b001: return replicate32(imm8 << 8);
        case 0b010: return replicate32(imm8 << 16);
        case 0b011: return replicate32(imm8 << 24);
        case 0b100: return replicate16(imm8);
        case 0b101: return replicate16(imm8 << 8);
        case 0b110:
            return replicate32((cmode & 1) == 0 ? ((imm8 << 8) | 0xFFu) : ((imm8 << 16) | 0xFFFFu));
        default:
            if ((cmode & 1) == 0 && !op)
                return static_cast<uint64_t>(imm8) * 0x0101010101010101ull;
            if ((cmode & 1) == 0) {
                uint64_t result = 0;
                for (int bit = 0; bit < 8; ++bit)
                    if (imm8 & (1u << bit)) result |= 0xFFull << (bit * 8);
                return result;
            }
            {
                uint64_t b6 = (imm8 >> 6) & 1u;
                uint32_t imm32 = (((imm8 >> 7) & 1u) << 31) | ((b6 ^ 1u) << 30) |
                                 ((b6 != 0 ? 0x1Fu : 0u) << 25) | ((imm8 & 0x3Fu) << 19);
                return replicate32(imm32);
            }
    }
}

// VFPDecoder.decodeDataProcessing (VFPInstruction.swift)
ARMInstruction decode_vfp_data_processing(uint32_t word, ARMCondition condition) {
    ARMInstruction out;
    out.type = ARMInstructionType::VFPDataProcessing;
    out.condition = condition;
    VFPDataProcessingInstruction& ins = out.vfp_data_processing;
    ins.condition = condition;
    bool is_double = wb(word, 8);
    int vd = static_cast<int>(wf(word, 15, 12)), d_bit = wb(word, 22) ? 1 : 0;
    int vn = static_cast<int>(wf(word, 19, 16)), n_bit = wb(word, 7) ? 1 : 0;
    int vm = static_cast<int>(wf(word, 3, 0)), m_bit = wb(word, 5) ? 1 : 0;
    int single_d = (vd << 1) | d_bit, double_d = (d_bit << 4) | vd;
    int single_m = (vm << 1) | m_bit, double_m = (m_bit << 4) | vm;
    ins.is_double = is_double;
    ins.d = is_double ? double_d : single_d;
    ins.n = is_double ? ((n_bit << 4) | vn) : ((vn << 1) | n_bit);
    ins.m = is_double ? double_m : single_m;
    bool op = wb(word, 6);

    bool b23 = wb(word, 23), b21 = wb(word, 21), b20 = wb(word, 20);
    if (!b23 && !b21 && !b20) {
        ins.operation = VFPDataProcessingInstruction::Operation::MultiplyAccumulate;
        ins.negate_product = op;
    } else if (!b23 && !b21 && b20) {
        ins.operation = VFPDataProcessingInstruction::Operation::MultiplyAccumulate;
        ins.negate_product = op;
        ins.negate_accumulator = true;
    } else if (!b23 && b21 && !b20) {
        ins.operation = op ? VFPDataProcessingInstruction::Operation::NegatedMultiply
                           : VFPDataProcessingInstruction::Operation::Multiply;
    } else if (!b23 && b21 && b20) {
        ins.operation = op ? VFPDataProcessingInstruction::Operation::Subtract
                           : VFPDataProcessingInstruction::Operation::Add;
    } else if (b23 && !b21 && !b20) {
        if (op) return unsupported_extended();
        ins.operation = VFPDataProcessingInstruction::Operation::Divide;
    } else if (b23 && b21 && b20) {
        // "other" data-processing group below
    } else {
        return unsupported_extended(); // VFPv4 fused multiply-add
    }

    if (!(b23 && b21 && b20)) return out;

    if (!op) {
        uint32_t imm8 = (wf(word, 19, 16) << 4) | wf(word, 3, 0);
        if (wf(word, 7, 4) != 0) return unsupported_extended();
        ins.operation = VFPDataProcessingInstruction::Operation::MoveImmediate;
        ins.immediate = vfp_expand_immediate(imm8, is_double);
        ins.m = 0;
        return out;
    }
    uint32_t opc2 = wf(word, 19, 16);
    bool top = wb(word, 7);
    switch (opc2) {
        case 0b0000:
            ins.operation = top ? VFPDataProcessingInstruction::Operation::Absolute
                                : VFPDataProcessingInstruction::Operation::Move;
            break;
        case 0b0001:
            ins.operation = top ? VFPDataProcessingInstruction::Operation::SquareRoot
                                : VFPDataProcessingInstruction::Operation::Negate;
            break;
        case 0b0100:
            ins.operation = VFPDataProcessingInstruction::Operation::Compare;
            break;
        case 0b0101:
            if (wf(word, 5, 0) != 0) return unsupported_extended();
            ins.operation = VFPDataProcessingInstruction::Operation::Compare;
            ins.with_zero = true;
            ins.m = 0;
            break;
        case 0b0111:
            if (!top) return unsupported_extended();
            ins.operation = VFPDataProcessingInstruction::Operation::ConvertPrecision;
            ins.d = is_double ? single_d : double_d;
            break;
        case 0b1000:
            ins.operation = VFPDataProcessingInstruction::Operation::ConvertFromInteger;
            ins.convert_signed = top;
            ins.m = single_m;
            break;
        case 0b1100:
        case 0b1101:
            ins.operation = VFPDataProcessingInstruction::Operation::ConvertToInteger;
            ins.convert_signed = opc2 == 0b1101;
            ins.round_toward_zero = top;
            ins.d = single_d;
            break;
        case 0b0010:
        case 0b0011:
            return unsupported_extended(); // half precision
        default:
            return (opc2 & 0b1010) == 0b1010 ? unsupported_extended() : unsupported_extended();
    }
    return out;
}

// NEONDecoder.decodeThreeSame
ARMInstruction decode_neon_three_same(uint32_t w, bool u, bool q, int size, int d, int n, int m) {
    if (q && ((d | n | m) & 1) != 0) return unsupported_extended();
    bool b = wb(w, 4);
    bool float_size = (size & 0b10) == 0;
    int esize = 8 << size;
    bool allows64 = false;
    NEONInstruction::SameOp op = NEONInstruction::SameOp::Add;
    switch (wf(w, 11, 8) << 1 | (b ? 1u : 0u)) {
        case (0b0000u << 1): op = NEONInstruction::SameOp::HalvingAdd; break;
        case (0b0000u << 1 | 1u): op = NEONInstruction::SameOp::SaturatingAdd; allows64 = true; break;
        case (0b0001u << 1): op = NEONInstruction::SameOp::RoundingHalvingAdd; break;
        case (0b0001u << 1 | 1u):
            switch (size) {
                case 0: op = u ? NEONInstruction::SameOp::ExclusiveOr : NEONInstruction::SameOp::And; break;
                case 1: op = u ? NEONInstruction::SameOp::BitwiseSelect : NEONInstruction::SameOp::BitClear; break;
                case 2: op = u ? NEONInstruction::SameOp::BitwiseInsertIfTrue : NEONInstruction::SameOp::Or; break;
                default: op = u ? NEONInstruction::SameOp::BitwiseInsertIfFalse : NEONInstruction::SameOp::OrNot; break;
            }
            esize = 64; allows64 = true;
            break;
        case (0b0010u << 1): op = NEONInstruction::SameOp::HalvingSubtract; break;
        case (0b0010u << 1 | 1u): op = NEONInstruction::SameOp::SaturatingSubtract; allows64 = true; break;
        case (0b0011u << 1): op = NEONInstruction::SameOp::CompareGreater; break;
        case (0b0011u << 1 | 1u): op = NEONInstruction::SameOp::CompareGreaterOrEqual; break;
        case (0b0100u << 1): op = NEONInstruction::SameOp::ShiftLeft; allows64 = true; break;
        case (0b0100u << 1 | 1u): op = NEONInstruction::SameOp::SaturatingShiftLeft; allows64 = true; break;
        case (0b0101u << 1): op = NEONInstruction::SameOp::RoundingShiftLeft; allows64 = true; break;
        case (0b0101u << 1 | 1u): op = NEONInstruction::SameOp::SaturatingRoundingShiftLeft; allows64 = true; break;
        case (0b0110u << 1): op = NEONInstruction::SameOp::Maximum; break;
        case (0b0110u << 1 | 1u): op = NEONInstruction::SameOp::Minimum; break;
        case (0b0111u << 1): op = NEONInstruction::SameOp::AbsoluteDifference; break;
        case (0b0111u << 1 | 1u): op = NEONInstruction::SameOp::AbsoluteDifferenceAccumulate; break;
        case (0b1000u << 1): op = u ? NEONInstruction::SameOp::Subtract : NEONInstruction::SameOp::Add; allows64 = true; break;
        case (0b1000u << 1 | 1u): op = u ? NEONInstruction::SameOp::CompareEqual : NEONInstruction::SameOp::Test; break;
        case (0b1001u << 1): op = u ? NEONInstruction::SameOp::MultiplySubtract : NEONInstruction::SameOp::MultiplyAccumulate; break;
        case (0b1001u << 1 | 1u):
            if (u && size != 0) return unsupported_extended();
            op = u ? NEONInstruction::SameOp::PolynomialMultiply : NEONInstruction::SameOp::Multiply;
            break;
        case (0b1010u << 1):
        case (0b1010u << 1 | 1u):
            if (q) return unsupported_extended();
            op = b ? NEONInstruction::SameOp::PairwiseMinimum : NEONInstruction::SameOp::PairwiseMaximum;
            break;
        case (0b1011u << 1):
            if (size == 0 || size == 3) return unsupported_extended();
            op = u ? NEONInstruction::SameOp::SaturatingRoundingDoublingMultiplyHigh
                   : NEONInstruction::SameOp::SaturatingDoublingMultiplyHigh;
            break;
        case (0b1011u << 1 | 1u):
            if (u || q) return unsupported_extended();
            op = NEONInstruction::SameOp::PairwiseAdd;
            break;
        case (0b1100u << 1):
        case (0b1100u << 1 | 1u):
            return unsupported_extended(); // VFPv4 VFMA/VFMS
        case (0b1101u << 1):
            op = float_size ? (u ? NEONInstruction::SameOp::FloatPairwiseAdd : NEONInstruction::SameOp::FloatAdd)
                            : (u ? NEONInstruction::SameOp::FloatAbsoluteDifference : NEONInstruction::SameOp::FloatSubtract);
            if (op == NEONInstruction::SameOp::FloatPairwiseAdd && q) return unsupported_extended();
            esize = 32;
            break;
        case (0b1101u << 1 | 1u):
            if (!u) op = float_size ? NEONInstruction::SameOp::FloatMultiplyAccumulate
                                    : NEONInstruction::SameOp::FloatMultiplySubtract;
            else if (float_size) op = NEONInstruction::SameOp::FloatMultiply;
            else return unsupported_extended();
            esize = 32;
            break;
        case (0b1110u << 1):
            if (!u) {
                if (!float_size) return unsupported_extended();
                op = NEONInstruction::SameOp::FloatCompareEqual;
            } else {
                op = float_size ? NEONInstruction::SameOp::FloatCompareGreaterOrEqual
                                : NEONInstruction::SameOp::FloatCompareGreater;
            }
            esize = 32;
            break;
        case (0b1110u << 1 | 1u):
            if (!u) return unsupported_extended();
            op = float_size ? NEONInstruction::SameOp::FloatAbsoluteCompareGreaterOrEqual
                            : NEONInstruction::SameOp::FloatAbsoluteCompareGreater;
            esize = 32;
            break;
        case (0b1111u << 1):
            op = u ? (float_size ? NEONInstruction::SameOp::FloatPairwiseMaximum
                                 : NEONInstruction::SameOp::FloatPairwiseMinimum)
                   : (float_size ? NEONInstruction::SameOp::FloatMaximum : NEONInstruction::SameOp::FloatMinimum);
            if (u && q) return unsupported_extended();
            esize = 32;
            break;
        case (0b1111u << 1 | 1u):
            if (u) return unsupported_extended();
            op = float_size ? NEONInstruction::SameOp::FloatReciprocalStep
                            : NEONInstruction::SameOp::FloatReciprocalSquareRootStep;
            esize = 32;
            break;
        default:
            return unsupported_extended();
    }
    if ((esize == 64 && size == 3 && !allows64) || (size == 3 && !allows64)) return unsupported_extended();
    switch (op) {
        case NEONInstruction::SameOp::FloatAdd: case NEONInstruction::SameOp::FloatSubtract:
        case NEONInstruction::SameOp::FloatPairwiseAdd: case NEONInstruction::SameOp::FloatAbsoluteDifference:
        case NEONInstruction::SameOp::FloatMultiplyAccumulate: case NEONInstruction::SameOp::FloatMultiplySubtract:
        case NEONInstruction::SameOp::FloatMultiply: case NEONInstruction::SameOp::FloatCompareEqual:
        case NEONInstruction::SameOp::FloatCompareGreaterOrEqual: case NEONInstruction::SameOp::FloatCompareGreater:
        case NEONInstruction::SameOp::FloatAbsoluteCompareGreaterOrEqual:
        case NEONInstruction::SameOp::FloatAbsoluteCompareGreater:
        case NEONInstruction::SameOp::FloatMaximum: case NEONInstruction::SameOp::FloatMinimum:
        case NEONInstruction::SameOp::FloatPairwiseMaximum: case NEONInstruction::SameOp::FloatPairwiseMinimum:
        case NEONInstruction::SameOp::FloatReciprocalStep: case NEONInstruction::SameOp::FloatReciprocalSquareRootStep:
            if ((size & 1) != 0) return unsupported_extended();
            break;
        default: break;
    }
    ARMInstruction out = unsupported_extended();
    set_neon(out, NEONInstruction::Operation::Same, esize, u, q, d, n, m);
    out.neon.same = op;
    return out;
}

ARMInstruction decode_neon_different_lengths(uint32_t w, bool u, int size, int d, int n, int m) {
    int esize = 8 << size;
    NEONInstruction::LongOp lon = NEONInstruction::LongOp::Add;
    NEONInstruction::WideOp wide = NEONInstruction::WideOp::Add;
    NEONInstruction::NarrowHighOp narrow = NEONInstruction::NarrowHighOp::Add;
    bool is_long = false, is_wide = false, is_narrow = false;
    switch (wf(w, 11, 8)) {
        case 0b0000: lon = NEONInstruction::LongOp::Add; is_long = true; break;
        case 0b0001: wide = NEONInstruction::WideOp::Add; is_wide = true; break;
        case 0b0010: lon = NEONInstruction::LongOp::Subtract; is_long = true; break;
        case 0b0011: wide = NEONInstruction::WideOp::Subtract; is_wide = true; break;
        case 0b0100: narrow = u ? NEONInstruction::NarrowHighOp::RoundingAdd : NEONInstruction::NarrowHighOp::Add; is_narrow = true; break;
        case 0b0101: lon = NEONInstruction::LongOp::AbsoluteDifferenceAccumulate; is_long = true; break;
        case 0b0110: narrow = u ? NEONInstruction::NarrowHighOp::RoundingSubtract : NEONInstruction::NarrowHighOp::Subtract; is_narrow = true; break;
        case 0b0111: lon = NEONInstruction::LongOp::AbsoluteDifference; is_long = true; break;
        case 0b1000: lon = NEONInstruction::LongOp::MultiplyAccumulate; is_long = true; break;
        case 0b1001: lon = NEONInstruction::LongOp::SaturatingDoublingMultiplyAccumulate; is_long = true; break;
        case 0b1010: lon = NEONInstruction::LongOp::MultiplySubtract; is_long = true; break;
        case 0b1011: lon = NEONInstruction::LongOp::SaturatingDoublingMultiplySubtract; is_long = true; break;
        case 0b1100: lon = NEONInstruction::LongOp::Multiply; is_long = true; break;
        case 0b1101: lon = NEONInstruction::LongOp::SaturatingDoublingMultiply; is_long = true; break;
        case 0b1110:
            if (!u || size == 0) return unsupported_extended();
            lon = NEONInstruction::LongOp::PolynomialMultiply; is_long = true;
            break;
        default: return unsupported_extended();
    }
    if (is_long) {
        switch (lon) {
            case NEONInstruction::LongOp::SaturatingDoublingMultiply:
            case NEONInstruction::LongOp::SaturatingDoublingMultiplyAccumulate:
            case NEONInstruction::LongOp::SaturatingDoublingMultiplySubtract:
                if (u || size == 0) return unsupported_extended();
                break;
            default: break;
        }
    }
    if (is_narrow && ((n | m) & 1) != 0) return unsupported_extended();
    if (is_wide && ((d | n) & 1) != 0) return unsupported_extended();
    if (is_long && (d & 1) != 0) return unsupported_extended();
    ARMInstruction out = unsupported_extended();
    set_neon(out, is_long ? NEONInstruction::Operation::Long
                          : (is_wide ? NEONInstruction::Operation::Wide : NEONInstruction::Operation::NarrowHigh),
             esize, u, false, d, n, m);
    out.neon.lon = lon;
    out.neon.wide = wide;
    out.neon.narrow = narrow;
    return out;
}

ARMInstruction decode_neon_by_scalar(uint32_t w, bool u, int size, int d, int n) {
    if (size != 1 && size != 2) return unsupported_extended();
    int vm = static_cast<int>(wf(w, 3, 0)), m_bit = wb(w, 5) ? 1 : 0;
    int m = size == 1 ? (vm & 0b111) : vm;
    int index = size == 1 ? ((m_bit << 1) | (vm >> 3)) : m_bit;
    NEONInstruction::ByScalarOp op = NEONInstruction::ByScalarOp::Multiply;
    bool is_long = false;
    switch (wf(w, 11, 8)) {
        case 0b0000: op = NEONInstruction::ByScalarOp::MultiplyAccumulate; break;
        case 0b0001: op = NEONInstruction::ByScalarOp::FloatMultiplyAccumulate; break;
        case 0b0010: op = NEONInstruction::ByScalarOp::MultiplyAccumulateLong; is_long = true; break;
        case 0b0011: op = NEONInstruction::ByScalarOp::SaturatingDoublingMultiplyAccumulateLong; is_long = true; break;
        case 0b0100: op = NEONInstruction::ByScalarOp::MultiplySubtract; break;
        case 0b0101: op = NEONInstruction::ByScalarOp::FloatMultiplySubtract; break;
        case 0b0110: op = NEONInstruction::ByScalarOp::MultiplySubtractLong; is_long = true; break;
        case 0b0111: op = NEONInstruction::ByScalarOp::SaturatingDoublingMultiplySubtractLong; is_long = true; break;
        case 0b1000: op = NEONInstruction::ByScalarOp::Multiply; break;
        case 0b1001: op = NEONInstruction::ByScalarOp::FloatMultiply; break;
        case 0b1010: op = NEONInstruction::ByScalarOp::MultiplyLong; is_long = true; break;
        case 0b1011: op = NEONInstruction::ByScalarOp::SaturatingDoublingMultiplyLong; is_long = true; break;
        case 0b1100: op = NEONInstruction::ByScalarOp::SaturatingDoublingMultiplyHigh; break;
        case 0b1101: op = NEONInstruction::ByScalarOp::SaturatingRoundingDoublingMultiplyHigh; break;
        default: return unsupported_extended();
    }
    switch (op) {
        case NEONInstruction::ByScalarOp::FloatMultiplyAccumulate:
        case NEONInstruction::ByScalarOp::FloatMultiplySubtract:
        case NEONInstruction::ByScalarOp::FloatMultiply:
            if (size != 2) return unsupported_extended();
            break;
        default: break;
    }
    bool quad = is_long ? false : u;
    bool uns = is_long ? u : false;
    switch (op) {
        case NEONInstruction::ByScalarOp::SaturatingDoublingMultiplyAccumulateLong:
        case NEONInstruction::ByScalarOp::SaturatingDoublingMultiplySubtractLong:
        case NEONInstruction::ByScalarOp::SaturatingDoublingMultiplyLong:
            if (u) return unsupported_extended();
            break;
        default: break;
    }
    if (is_long ? ((d & 1) != 0) : (quad && ((d | n) & 1) != 0)) return unsupported_extended();
    ARMInstruction out = unsupported_extended();
    set_neon(out, NEONInstruction::Operation::ByScalar, 8 << size, uns, quad, d, n, m);
    out.neon.by_scalar = op;
    out.neon.index = index;
    return out;
}

ARMInstruction decode_neon_shift(uint32_t w, bool u, int d, int m) {
    bool l = wb(w, 7);
    int imm6 = static_cast<int>(wf(w, 21, 16));
    bool q = wb(w, 6);
    int esize;
    if (l) esize = 64;
    else if ((imm6 & 0b100000) != 0) esize = 32;
    else if ((imm6 & 0b010000) != 0) esize = 16;
    else if ((imm6 & 0b001000) != 0) esize = 8;
    else return unsupported_extended();
    int right = (l ? 64 : 2 * esize) - imm6;
    int left = imm6 - (l ? 0 : esize);
    NEONInstruction::ShiftOp op = NEONInstruction::ShiftOp::ShiftRight;
    int amount = 0;
    bool narrow = false, widen = false;
    switch (wf(w, 11, 8)) {
        case 0b0000: op = NEONInstruction::ShiftOp::ShiftRight; amount = right; break;
        case 0b0001: op = NEONInstruction::ShiftOp::ShiftRightAccumulate; amount = right; break;
        case 0b0010: op = NEONInstruction::ShiftOp::RoundingShiftRight; amount = right; break;
        case 0b0011: op = NEONInstruction::ShiftOp::RoundingShiftRightAccumulate; amount = right; break;
        case 0b0100:
            if (!u) return unsupported_extended();
            op = NEONInstruction::ShiftOp::ShiftRightInsert; amount = right; break;
        case 0b0101:
            op = u ? NEONInstruction::ShiftOp::ShiftLeftInsert : NEONInstruction::ShiftOp::ShiftLeft;
            amount = left; break;
        case 0b0110:
            if (!u) return unsupported_extended();
            op = NEONInstruction::ShiftOp::SaturatingShiftLeftUnsigned; amount = left; break;
        case 0b0111: op = NEONInstruction::ShiftOp::SaturatingShiftLeft; amount = left; break;
        case 0b1000:
            if (l) return unsupported_extended();
            op = u ? (q ? NEONInstruction::ShiftOp::SaturatingRoundingShiftRightUnsignedNarrow
                        : NEONInstruction::ShiftOp::SaturatingShiftRightUnsignedNarrow)
                   : (q ? NEONInstruction::ShiftOp::RoundingShiftRightNarrow
                        : NEONInstruction::ShiftOp::ShiftRightNarrow);
            amount = right; narrow = true; break;
        case 0b1001:
            if (l) return unsupported_extended();
            op = q ? NEONInstruction::ShiftOp::SaturatingRoundingShiftRightNarrow
                   : NEONInstruction::ShiftOp::SaturatingShiftRightNarrow;
            amount = right; narrow = true; break;
        case 0b1010:
            if (l || q) return unsupported_extended();
            op = NEONInstruction::ShiftOp::ShiftLeftLong; amount = left; widen = true; break;
        case 0b1110:
        case 0b1111:
            return unsupported_extended(); // fixed-point VCVT
        default: return unsupported_extended();
    }
    if (narrow && ((m & 1) != 0)) return unsupported_extended();
    if (widen && ((d & 1) != 0)) return unsupported_extended();
    if (!narrow && !widen && q && ((d | m) & 1) != 0) return unsupported_extended();
    ARMInstruction out = unsupported_extended();
    set_neon(out, NEONInstruction::Operation::Shift, esize, u, narrow || widen ? false : q,
             d, 0, m);
    out.neon.shift = op;
    out.neon.index = amount;
    return out;
}

ARMInstruction decode_neon_misc(uint32_t w, bool q, int d, int m) {
    int size = static_cast<int>(wf(w, 19, 18));
    int esize = 8 << size;
    int b = static_cast<int>(wf(w, 10, 6));
    auto same = [&](NEONInstruction::MiscOp op, int e, bool uns) -> ARMInstruction {
        if (q && ((d | m) & 1) != 0) return unsupported_extended();
        ARMInstruction out = unsupported_extended();
        set_neon(out, NEONInstruction::Operation::Misc, e, uns, q, d, 0, m);
        out.neon.misc = op;
        return out;
    };
    switch (wf(w, 17, 16)) {
        case 0b00:
            switch (b >> 1) {
                case 0b0000: return size == 3 ? unsupported_extended() : same(NEONInstruction::MiscOp::Reverse64, esize, false);
                case 0b0001: return size >= 2 ? unsupported_extended() : same(NEONInstruction::MiscOp::Reverse32, esize, false);
                case 0b0010: return size != 0 ? unsupported_extended() : same(NEONInstruction::MiscOp::Reverse16, esize, false);
                case 0b0100: case 0b0101:
                    return size == 3 ? unsupported_extended() : same(NEONInstruction::MiscOp::PairwiseAddLong, esize, wb(w, 7));
                case 0b1000: return size == 3 ? unsupported_extended() : same(NEONInstruction::MiscOp::CountLeadingSignBits, esize, false);
                case 0b1001: return size == 3 ? unsupported_extended() : same(NEONInstruction::MiscOp::CountLeadingZeros, esize, false);
                case 0b1010: return size != 0 ? unsupported_extended() : same(NEONInstruction::MiscOp::CountOnes, esize, false);
                case 0b1011: return size != 0 ? unsupported_extended() : same(NEONInstruction::MiscOp::Not, 64, false);
                case 0b1100: case 0b1101:
                    return size == 3 ? unsupported_extended() : same(NEONInstruction::MiscOp::PairwiseAddAccumulateLong, esize, wb(w, 7));
                case 0b1110: return size == 3 ? unsupported_extended() : same(NEONInstruction::MiscOp::SaturatingAbsolute, esize, false);
                case 0b1111: return size == 3 ? unsupported_extended() : same(NEONInstruction::MiscOp::SaturatingNegate, esize, false);
                default: return unsupported_extended();
            }
        case 0b01: {
            bool float_op = wb(w, 10);
            if (size == 3 || (float_op && size != 2)) return unsupported_extended();
            int e = float_op ? 32 : esize;
            switch (wf(w, 9, 7)) {
                case 0b000: return same(NEONInstruction::MiscOp::CompareGreaterThanZero, e, float_op);
                case 0b001: return same(NEONInstruction::MiscOp::CompareGreaterOrEqualZero, e, float_op);
                case 0b010: return same(NEONInstruction::MiscOp::CompareEqualZero, e, float_op);
                case 0b011: return same(NEONInstruction::MiscOp::CompareLessOrEqualZero, e, float_op);
                case 0b100: return same(NEONInstruction::MiscOp::CompareLessThanZero, e, float_op);
                case 0b110: return same(NEONInstruction::MiscOp::Absolute, e, float_op);
                case 0b111: return same(NEONInstruction::MiscOp::Negate, e, float_op);
                default: return unsupported_extended();
            }
        }
        case 0b10:
            switch (b >> 1) {
                case 0b0000: return size != 0 ? unsupported_extended() : same(NEONInstruction::MiscOp::Swap, 64, false);
                case 0b0001: return size == 3 ? unsupported_extended() : same(NEONInstruction::MiscOp::Transpose, esize, false);
                case 0b0010: return (size == 3 || (!q && size == 2)) ? unsupported_extended() : same(NEONInstruction::MiscOp::Unzip, esize, false);
                case 0b0011: return (size == 3 || (!q && size == 2)) ? unsupported_extended() : same(NEONInstruction::MiscOp::Zip, esize, false);
                case 0b0100: case 0b0101: {
                    if (size == 3 || ((m & 1) != 0)) return unsupported_extended();
                    NEONInstruction::MiscOp op;
                    if (b == 0b01000) op = NEONInstruction::MiscOp::MoveNarrow;
                    else if (b == 0b01001) op = NEONInstruction::MiscOp::SaturatingMoveUnsignedNarrow;
                    else op = NEONInstruction::MiscOp::SaturatingMoveNarrow;
                    ARMInstruction out = unsupported_extended();
                    set_neon(out, NEONInstruction::Operation::Misc, esize, b == 0b01011, false, d, 0, m);
                    out.neon.misc = op;
                    return out;
                }
                case 0b0110:
                    if ((b & 1) != 0 || size == 3 || ((d & 1) != 0)) return unsupported_extended();
                    {
                        ARMInstruction out = unsupported_extended();
                        set_neon(out, NEONInstruction::Operation::Misc, esize, false, false, d, 0, m);
                        out.neon.misc = NEONInstruction::MiscOp::ShiftLeftLongByElementSize;
                        return out;
                    }
                default: return unsupported_extended();
            }
        default:
            if (size != 2) return unsupported_extended();
            switch (b >> 1) {
                case 0b1000: case 0b1010: return same(NEONInstruction::MiscOp::ReciprocalEstimate, 32, wb(w, 8));
                case 0b1001: case 0b1011: return same(NEONInstruction::MiscOp::ReciprocalSquareRootEstimate, 32, wb(w, 8));
                case 0b1100: case 0b1101: return same(NEONInstruction::MiscOp::ConvertToFloat, 32, wb(w, 7));
                case 0b1110: case 0b1111: return same(NEONInstruction::MiscOp::ConvertFromFloat, 32, wb(w, 7));
                default: return unsupported_extended();
            }
    }
}

// NEONDecoder.decodeDataProcessing
ARMInstruction decode_neon_data_processing(uint32_t w) {
    bool u = wb(w, 24);
    int d = (wb(w, 22) ? 16 : 0) | static_cast<int>(wf(w, 15, 12));
    int n = (wb(w, 7) ? 16 : 0) | static_cast<int>(wf(w, 19, 16));
    int m = (wb(w, 5) ? 16 : 0) | static_cast<int>(wf(w, 3, 0));
    bool q = wb(w, 6);
    int size = static_cast<int>(wf(w, 21, 20));
    if (!wb(w, 23)) return decode_neon_three_same(w, u, q, size, d, n, m);
    if (wb(w, 4)) return decode_neon_shift(w, u, d, m);
    if (size != 3)
        return q ? decode_neon_by_scalar(w, u, size, d, n)
                 : decode_neon_different_lengths(w, u, size, d, n, m);
    if (!u) return unsupported_extended();
    if (!wb(w, 11)) return decode_neon_misc(w, q, d, m);
    if (wf(w, 11, 10) == 0b10) {
        int length = static_cast<int>(wf(w, 9, 8)) + 1;
        if (n + length > 32) return unsupported_extended();
        ARMInstruction out = unsupported_extended();
        set_neon(out, NEONInstruction::Operation::TableLookup, 8, true, false, d, n, m);
        out.neon.flag = wb(w, 6);
        out.neon.index = length;
        return out;
    }
    if (wf(w, 11, 7) == 0b11000) {
        uint32_t imm4 = wf(w, 19, 16);
        int esize, index;
        if ((imm4 & 1) != 0) { esize = 8; index = static_cast<int>(imm4 >> 1); }
        else if ((imm4 & 0b10) != 0) { esize = 16; index = static_cast<int>(imm4 >> 2); }
        else if ((imm4 & 0b100) != 0) { esize = 32; index = static_cast<int>(imm4 >> 3); }
        else return unsupported_extended();
        if (q && ((d & 1) != 0)) return unsupported_extended();
        ARMInstruction out = unsupported_extended();
        set_neon(out, NEONInstruction::Operation::DuplicateScalar, esize, true, q, d, 0, m);
        out.neon.index = index;
        return out;
    }
    return unsupported_extended();
}

// NEONDecoder.decodeStructureLoadStore
ARMInstruction decode_neon_structure_load_store(uint32_t w) {
    bool is_load = wb(w, 21);
    int d = (wb(w, 22) ? 16 : 0) | static_cast<int>(wf(w, 15, 12));
    int rn = static_cast<int>(wf(w, 19, 16));
    int rm = static_cast<int>(wf(w, 3, 0));
    if (rn == 15) return unsupported_extended();
    auto make = [&](int elements, int esize, NEONStructureLoadStoreInstruction::Form form,
                    int registers_count, int spacing, int lane_index, int last) -> ARMInstruction {
        if (last >= 32) return unsupported_extended();
        ARMInstruction out;
        out.type = ARMInstructionType::NeonStructureLoadStore;
        out.neon_structure_load_store = NEONStructureLoadStoreInstruction();
        NEONStructureLoadStoreInstruction& ins = out.neon_structure_load_store;
        ins.is_load = is_load;
        ins.elements = elements;
        ins.esize = esize;
        ins.form = form;
        ins.form_registers = registers_count;
        ins.spacing = spacing;
        ins.lane_index = lane_index;
        ins.d = d;
        ins.rn = rn;
        ins.rm = rm;
        return out;
    };
    if (!wb(w, 23)) {
        int size = static_cast<int>(wf(w, 7, 6));
        int esize = 8 << size;
        int elements = 0, registers_count = 0, spacing = 0;
        switch (wf(w, 11, 8)) {
            case 0b0111: elements = 1; registers_count = 1; spacing = 1; break;
            case 0b1010: elements = 1; registers_count = 2; spacing = 1; break;
            case 0b0110: elements = 1; registers_count = 3; spacing = 1; break;
            case 0b0010: elements = 1; registers_count = 4; spacing = 1; break;
            case 0b1000: elements = 2; registers_count = 1; spacing = 1; break;
            case 0b1001: elements = 2; registers_count = 1; spacing = 2; break;
            case 0b0011: elements = 2; registers_count = 2; spacing = 2; break;
            case 0b0100: elements = 3; registers_count = 1; spacing = 1; break;
            case 0b0101: elements = 3; registers_count = 1; spacing = 2; break;
            case 0b0000: elements = 4; registers_count = 1; spacing = 1; break;
            case 0b0001: elements = 4; registers_count = 1; spacing = 2; break;
            default: return unsupported_extended();
        }
        if (size == 3 && elements != 1) return unsupported_extended();
        int last = elements == 1 ? d + registers_count - 1
                                 : d + (registers_count - 1) + (elements - 1) * spacing;
        return make(elements, esize, NEONStructureLoadStoreInstruction::Form::Multiple,
                    registers_count, spacing, 0, last);
    }
    int elements = static_cast<int>(wf(w, 9, 8)) + 1;
    if (wf(w, 11, 10) == 0b11) {
        if (!is_load) return unsupported_extended();
        int size = static_cast<int>(wf(w, 7, 6));
        bool t = wb(w, 5);
        int esize = size == 3 ? (elements == 4 ? 32 : 0) : (8 << size);
        if (esize == 0) return unsupported_extended();
        if (elements == 1) {
            int registers_count = t ? 2 : 1;
            return make(1, esize, NEONStructureLoadStoreInstruction::Form::AllLanes,
                        registers_count, 1, 0, d + registers_count - 1);
        }
        int spacing = t ? 2 : 1;
        return make(elements, esize, NEONStructureLoadStoreInstruction::Form::AllLanes,
                    1, spacing, 0, d + (elements - 1) * spacing);
    }
    int size = static_cast<int>(wf(w, 11, 10));
    int index_align = static_cast<int>(wf(w, 7, 4));
    int esize = 8 << size;
    int index, spacing;
    switch (size) {
        case 0: index = index_align >> 1; spacing = 1; break;
        case 1: index = index_align >> 2; spacing = (elements > 1 && (index_align & 0b10) != 0) ? 2 : 1; break;
        default: index = index_align >> 3; spacing = (elements > 1 && (index_align & 0b100) != 0) ? 2 : 1; break;
    }
    return make(elements, esize, NEONStructureLoadStoreInstruction::Form::SingleLane,
                1, spacing, index, d + (elements - 1) * spacing);
}

// MediaDecoder.decode / decodeMiscellaneous
ARMInstruction decode_media_misc(uint32_t w, ARMCondition condition) {
    uint32_t op = wf(w, 22, 21);
    int rn = static_cast<int>(wf(w, 19, 16)), rd = static_cast<int>(wf(w, 15, 12));
    int rs = static_cast<int>(wf(w, 11, 8)), rm = static_cast<int>(wf(w, 3, 0));
    ARMInstruction out;
    auto make = [&](MediaInstruction::Operation operation) -> ARMInstruction {
        out.type = ARMInstructionType::Media;
        out.media = MediaInstruction();
        out.media.condition = condition;
        out.media.operation = operation;
        return out;
    };
    if (wb(w, 7) && !wb(w, 4)) {
        bool n_top = wb(w, 5), m_top = wb(w, 6);
        switch (op) {
            case 0b00:
                make(MediaInstruction::Operation::HalfwordMultiply);
                out.media.d = rn; out.media.a = rd; out.media.n = rm; out.media.m = rs;
                out.media.n_top = n_top; out.media.m_top = m_top;
                return out;
            case 0b01:
                if (n_top && rd != 0) return unsupported_extended();
                make(MediaInstruction::Operation::HalfwordMultiply);
                out.media.d = rn; out.media.a = n_top ? 15 : rd; out.media.n = rm; out.media.m = rs;
                out.media.m_top = m_top; out.media.wide = true;
                return out;
            case 0b10:
                make(MediaInstruction::Operation::HalfwordMultiply);
                out.media.d = rn; out.media.a = rd; out.media.n = rm; out.media.m = rs;
                out.media.n_top = n_top; out.media.m_top = m_top; out.media.long_op = true;
                return out;
            default:
                if (rd != 0) return unsupported_extended();
                make(MediaInstruction::Operation::HalfwordMultiply);
                out.media.d = rn; out.media.a = 15; out.media.n = rm; out.media.m = rs;
                out.media.n_top = n_top; out.media.m_top = m_top;
                return out;
        }
    }
    if (wf(w, 7, 4) == 0b0101 && rs == 0) {
        make(MediaInstruction::Operation::SaturatingAdd);
        out.media.d = rd; out.media.n = rn; out.media.m = rm;
        out.media.subtract = (op & 0b01) != 0;
        out.media.doubling = (op & 0b10) != 0;
        return out;
    }
    return unsupported_extended();
}

ARMInstruction decode_media_instructions(uint32_t w, ARMCondition condition) {
    int rn = static_cast<int>(wf(w, 19, 16)), rd = static_cast<int>(wf(w, 15, 12));
    int rs = static_cast<int>(wf(w, 11, 8)), rm = static_cast<int>(wf(w, 3, 0));

    // The four instructions the ARM decoder already has execution helpers
    // for (its media-space decoding is otherwise left to this fallback).
    if (wf(w, 27, 20) == 0b01100110 && wf(w, 7, 5) == 0b111 && wf(w, 11, 8) == 0b1111) {
        ARMInstruction out;
        out.type = ARMInstructionType::UQSub8;
        out.condition = condition;
        out.uqsub8 = UQSub8Instruction();
        out.uqsub8.condition = condition;
        out.uqsub8.rd = rd; out.uqsub8.rn = rn; out.uqsub8.rm = rm;
        return out;
    }
    if (wf(w, 27, 20) == 0b01101011 && wf(w, 11, 8) == 0b1111 &&
        wf(w, 7, 4) == 0b0011 && wf(w, 19, 16) == 0b1111) {
        ARMInstruction out;
        out.type = ARMInstructionType::Rev;
        out.condition = condition;
        out.rev = RevInstruction();
        out.rev.condition = condition;
        out.rev.rd = rd; out.rev.rm = rm;
        return out;
    }
    if (wf(w, 27, 21) == 0b0111110) {
        uint32_t msb = wf(w, 20, 16), lsb = wf(w, 11, 7);
        if (msb < lsb) return unsupported_extended();
        ARMInstruction out;
        out.type = ARMInstructionType::BitFieldInsert;
        out.condition = condition;
        out.bit_field_insert = BitFieldInsertInstruction();
        out.bit_field_insert.condition = condition;
        out.bit_field_insert.rd = rd;
        out.bit_field_insert.source_register = rm == 0b1111 ? -1 : rm;
        out.bit_field_insert.lsb = static_cast<int>(lsb);
        out.bit_field_insert.width = static_cast<int>(msb - lsb + 1);
        return out;
    }
    if (wf(w, 27, 21) == 0b0111111 && wf(w, 6, 4) == 0b101 &&
        wf(w, 11, 7) + wf(w, 20, 16) < 32) {
        ARMInstruction out;
        out.type = ARMInstructionType::BitFieldExtract;
        out.condition = condition;
        out.bit_field_extract = BitFieldExtractInstruction();
        out.bit_field_extract.condition = condition;
        out.bit_field_extract.rd = rd;
        out.bit_field_extract.rn = rm;
        out.bit_field_extract.lsb = static_cast<int>(wf(w, 11, 7));
        out.bit_field_extract.width = static_cast<int>(wf(w, 20, 16) + 1);
        return out;
    }

    uint32_t op1 = wf(w, 24, 20), op2 = wf(w, 7, 5);
    ARMInstruction out;
    auto make = [&](MediaInstruction::Operation operation) -> ARMInstruction {
        out.type = ARMInstructionType::Media;
        out.media = MediaInstruction();
        out.media.condition = condition;
        out.media.operation = operation;
        return out;
    };
    switch (op1 >> 3) {
        case 0b00: {
            MediaInstruction::ParallelKind kind;
            switch (op1 & 0b111) {
                case 0b001: kind = MediaInstruction::ParallelKind::Signed; break;
                case 0b010: kind = MediaInstruction::ParallelKind::Saturating; break;
                case 0b011: kind = MediaInstruction::ParallelKind::Halving; break;
                case 0b101: kind = MediaInstruction::ParallelKind::Unsigned; break;
                case 0b110: kind = MediaInstruction::ParallelKind::UnsignedSaturating; break;
                case 0b111: kind = MediaInstruction::ParallelKind::UnsignedHalving; break;
                default: return unsupported_extended();
            }
            MediaInstruction::ParallelOperation pop;
            switch (op2) {
                case 0b000: pop = MediaInstruction::ParallelOperation::Add16; break;
                case 0b001: pop = MediaInstruction::ParallelOperation::AddSubtractExchange; break;
                case 0b010: pop = MediaInstruction::ParallelOperation::SubtractAddExchange; break;
                case 0b011: pop = MediaInstruction::ParallelOperation::Subtract16; break;
                case 0b100: pop = MediaInstruction::ParallelOperation::Add8; break;
                case 0b111: pop = MediaInstruction::ParallelOperation::Subtract8; break;
                default: return unsupported_extended();
            }
            if (rs != 15) return unsupported_extended();
            make(MediaInstruction::Operation::Parallel);
            out.media.parallel_op = pop;
            out.media.parallel_kind = kind;
            out.media.d = rd; out.media.n = rn; out.media.m = rm;
            return out;
        }
        case 0b01: {
            uint32_t op1b = wf(w, 22, 20);
            uint32_t imm5 = wf(w, 11, 7);
            if (op1b == 0b000 && (op2 & 0b001) == 0) {
                bool top = wb(w, 6);
                make(MediaInstruction::Operation::PackHalfword);
                out.media.d = rd; out.media.n = rn; out.media.m = rm;
                out.media.top = top;
                out.media.shift = static_cast<int>(top && imm5 == 0 ? 32 : imm5);
                return out;
            }
            if (op2 == 0b011) {
                MediaInstruction::ExtendKind kind;
                switch (op1b) {
                    case 0b000: kind = MediaInstruction::ExtendKind::SignedBytePair; break;
                    case 0b010: kind = MediaInstruction::ExtendKind::SignedByte; break;
                    case 0b011: kind = MediaInstruction::ExtendKind::SignedHalfword; break;
                    case 0b100: kind = MediaInstruction::ExtendKind::UnsignedBytePair; break;
                    case 0b110: kind = MediaInstruction::ExtendKind::UnsignedByte; break;
                    case 0b111: kind = MediaInstruction::ExtendKind::UnsignedHalfword; break;
                    default: return unsupported_extended();
                }
                if (wf(w, 9, 8) != 0) return unsupported_extended();
                make(MediaInstruction::Operation::Extend);
                out.media.extend_kind = kind;
                out.media.rotation = static_cast<int>(wf(w, 11, 10) * 8);
                out.media.accumulate = rn != 15;
                out.media.d = rd; out.media.n = rn; out.media.m = rm;
                return out;
            }
            if (op1b == 0b000 && op2 == 0b101 && wf(w, 11, 8) == 0b1111) {
                make(MediaInstruction::Operation::Select);
                out.media.d = rd; out.media.n = rn; out.media.m = rm;
                return out;
            }
            if ((op1b & 0b010) == 0b010 && (op2 & 0b001) == 0) {
                bool signed_op = (op1b & 0b100) == 0;
                uint32_t sat_imm = wf(w, 20, 16);
                bool asr = wb(w, 6);
                make(MediaInstruction::Operation::Saturate);
                out.media.signed_op = signed_op;
                out.media.bits = static_cast<int>(signed_op ? sat_imm + 1 : sat_imm);
                out.media.arithmetic_right = asr;
                out.media.shift = static_cast<int>(asr && imm5 == 0 ? 32 : imm5);
                out.media.d = rd; out.media.n = rm;
                return out;
            }
            if ((op1b == 0b010 || op1b == 0b110) && op2 == 0b001) {
                bool signed_op = op1b == 0b010;
                uint32_t sat_imm = wf(w, 19, 16);
                make(MediaInstruction::Operation::Saturate16);
                out.media.signed_op = signed_op;
                out.media.bits = static_cast<int>(signed_op ? sat_imm + 1 : sat_imm);
                out.media.d = rd; out.media.n = rm;
                return out;
            }
            if ((op1b == 0b011 && op2 == 0b101) || (op1b == 0b111 && op2 == 0b001) ||
                (op1b == 0b111 && op2 == 0b101)) {
                make(op1b == 0b011 ? MediaInstruction::Operation::Reverse16
                                   : (op2 == 0b001 ? MediaInstruction::Operation::ReverseBits
                                                   : MediaInstruction::Operation::ReverseSignedHalfword));
                out.media.d = rd; out.media.n = rm;
                return out;
            }
            return unsupported_extended();
        }
        case 0b10: {
            int d = rn, a = rd, m = rs, n = rm;
            switch ((op1 & 0b111) << 3 | (op2 >> 1)) {
                case (0b000u << 3 | 0b00u): case (0b000u << 3 | 0b01u):
                case (0b100u << 3 | 0b00u): case (0b100u << 3 | 0b01u):
                    make(MediaInstruction::Operation::DualMultiply);
                    out.media.d = d; out.media.a = a; out.media.n = n; out.media.m = m;
                    out.media.subtract = ((op1 & 0b111) == 0b000 ? false : true) || (op2 >> 1) == 0b01;
                    out.media.exchange = wb(w, 5);
                    out.media.long_op = (op1 & 0b111) == 0b100;
                    return out;
                case (0b101u << 3 | 0b00u):
                    make(MediaInstruction::Operation::MostSignificantMultiply);
                    out.media.d = d; out.media.a = a; out.media.n = n; out.media.m = m;
                    out.media.round = wb(w, 5);
                    return out;
                case (0b101u << 3 | 0b11u):
                    if (a == 15) return unsupported_extended();
                    make(MediaInstruction::Operation::MostSignificantMultiply);
                    out.media.d = d; out.media.a = a; out.media.n = n; out.media.m = m;
                    out.media.subtract = true; out.media.round = wb(w, 5);
                    return out;
                default: return unsupported_extended(); // SDIV/UDIV: not on A8
            }
        }
        default:
            if (op1 == 0b11000 && op2 == 0b000) {
                make(MediaInstruction::Operation::SumOfAbsoluteDifferences);
                out.media.d = rn; out.media.a = rd; out.media.n = rm; out.media.m = rs;
                return out;
            }
            if ((op1 & 0b11110) == 0b11010 && (op2 & 0b11) == 0b10) {
                int lsb = static_cast<int>(wf(w, 11, 7));
                int width = static_cast<int>(wf(w, 20, 16)) + 1;
                if (lsb + width > 32) return unsupported_extended();
                make(MediaInstruction::Operation::SignedBitFieldExtract);
                out.media.d = rd; out.media.n = rm;
                out.media.lsb = lsb; out.media.width = width;
                return out;
            }
            return unsupported_extended();
    }
}

// ARMDecoder.decodeCoprocessorBlock's VFP/NEON part
ARMInstruction decode_coprocessor_extended(uint32_t w, ARMCondition condition) {
    if (wf(w, 27, 25) == 0b110 && wf(w, 11, 9) == 0b101) {
        bool p = wb(w, 24), u = wb(w, 23), d_bit = wb(w, 22), wb_bit = wb(w, 21), l = wb(w, 20);
        bool is_double = wb(w, 8);
        int vd = static_cast<int>(wf(w, 15, 12));
        int rn = static_cast<int>(wf(w, 19, 16));
        int imm8 = static_cast<int>(wf(w, 7, 0));
        int first = is_double ? ((d_bit ? 16 : 0) | vd) : ((vd << 1) | (d_bit ? 1 : 0));
        if (!p && !u) {
            if (!d_bit || wb_bit || wf(w, 7, 6) != 0 || !wb(w, 4)) return unsupported_extended();
            bool m = wb(w, 5);
            int vm = static_cast<int>(wf(w, 3, 0));
            ARMInstruction out;
            out.type = ARMInstructionType::VFPTwoRegisterTransfer;
            out.condition = condition;
            out.vfp_two_register_transfer = VFPTwoRegisterTransferInstruction();
            VFPTwoRegisterTransferInstruction& ins = out.vfp_two_register_transfer;
            ins.condition = condition;
            ins.to_core = l;
            ins.is_double = is_double;
            ins.rt = vd;
            ins.rt2 = rn;
            ins.extension_register = is_double ? ((m ? 16 : 0) | vm) : ((vm << 1) | (m ? 1 : 0));
            return out;
        }
        ExtensionRegisterLoadStoreInstruction::Addressing addressing;
        int register_count = is_double ? imm8 / 2 : imm8;
        int word_count = imm8;
        bool add_offset = true;
        if (p && !wb_bit) {
            addressing = ExtensionRegisterLoadStoreInstruction::Addressing::Offset;
            add_offset = u;
            register_count = 1;
            word_count = is_double ? 2 : 1;
        } else if (!p && u) {
            addressing = ExtensionRegisterLoadStoreInstruction::Addressing::IncrementAfter;
        } else if (p && !u && wb_bit) {
            addressing = ExtensionRegisterLoadStoreInstruction::Addressing::DecrementBefore;
        } else {
            return unsupported_extended();
        }
        if (register_count <= 0 || first + register_count > 32) return unsupported_extended();
        ARMInstruction out;
        out.type = ARMInstructionType::ExtensionRegisterLoadStore;
        out.condition = condition;
        out.extension_register_load_store = ExtensionRegisterLoadStoreInstruction();
        ExtensionRegisterLoadStoreInstruction& ins = out.extension_register_load_store;
        ins.condition = condition;
        ins.is_load = l;
        ins.is_double = is_double;
        ins.rn = rn;
        ins.first_register = first;
        ins.register_count = register_count;
        ins.word_count = word_count;
        ins.addressing = addressing;
        ins.add_offset = add_offset;
        ins.increment_writeback = addressing == ExtensionRegisterLoadStoreInstruction::Addressing::IncrementAfter && wb_bit;
        return out;
    }
    if (wf(w, 27, 24) == 0b1110 && !wb(w, 4) && wf(w, 11, 9) == 0b101)
        return decode_vfp_data_processing(w, condition);
    return unsupported_extended();
}

// ARMDecoder.decodeUnconditionalSpace's Advanced SIMD part
ARMInstruction decode_unconditional_extended(uint32_t w) {
    // One register and a modified immediate.
    if (wf(w, 31, 25) == 0b1111001 && wb(w, 23) && wf(w, 21, 19) == 0 && !wb(w, 7) && wb(w, 4)) {
        bool op = wb(w, 5);
        uint32_t cmode = wf(w, 11, 8);
        bool quad = wb(w, 6);
        int vd = static_cast<int>((wb(w, 22) ? 0b10000u : 0u) | wf(w, 15, 12));
        if (quad && ((vd & 1) != 0)) return unsupported_extended();
        uint32_t imm8 = (wb(w, 24) ? 0x80u : 0u) | (wf(w, 18, 16) << 4) | wf(w, 3, 0);
        bool orr_bic_shape = ((cmode & 0b1001) == 0b0001) || ((cmode & 0b1101) == 0b1001);
        NEONModifiedImmediateInstruction::Operation operation;
        if (!op) operation = orr_bic_shape ? NEONModifiedImmediateInstruction::Operation::Orr
                                           : NEONModifiedImmediateInstruction::Operation::Move;
        else if (cmode == 0b1111) return unsupported_extended();
        else if (cmode == 0b1110) operation = NEONModifiedImmediateInstruction::Operation::Move;
        else operation = orr_bic_shape ? NEONModifiedImmediateInstruction::Operation::Bic
                                       : NEONModifiedImmediateInstruction::Operation::MoveNot;
        ARMInstruction out;
        out.type = ARMInstructionType::NeonModifiedImmediate;
        out.neon_modified_immediate = NEONModifiedImmediateInstruction();
        out.neon_modified_immediate.operation = operation;
        out.neon_modified_immediate.vd = vd;
        out.neon_modified_immediate.is_quad = quad;
        out.neon_modified_immediate.imm64 = advanced_simd_expand_immediate(op, cmode, imm8);
        return out;
    }
    // VLD1/VST1 (multiple single elements).
    if (wf(w, 27, 23) == 0b01000 && !wb(w, 20)) {
        int register_count = 0;
        switch (wf(w, 11, 8)) {
            case 0b0111: register_count = 1; break;
            case 0b1010: register_count = 2; break;
            case 0b0110: register_count = 3; break;
            case 0b0010: register_count = 4; break;
            default: return decode_neon_structure_load_store(w);
        }
        int rm = static_cast<int>(wf(w, 3, 0));
        ElementLoadStoreInstruction::Writeback writeback;
        if (rm == 0b1111) writeback = ElementLoadStoreInstruction::Writeback::None;
        else if (rm == 0b1101) writeback = ElementLoadStoreInstruction::Writeback::ByTransferSize;
        else writeback = ElementLoadStoreInstruction::Writeback::Register;
        int d = wb(w, 22) ? 16 : 0;
        if (d + static_cast<int>(wf(w, 15, 12)) + register_count > 32) return unsupported_extended();
        ARMInstruction out;
        out.type = ARMInstructionType::ElementLoadStore;
        out.element_load_store = ElementLoadStoreInstruction();
        out.element_load_store.is_load = wb(w, 21);
        out.element_load_store.rn = static_cast<int>(wf(w, 19, 16));
        out.element_load_store.first_register = d | static_cast<int>(wf(w, 15, 12));
        out.element_load_store.register_count = register_count;
        out.element_load_store.writeback = writeback;
        out.element_load_store.rm = rm;
        return out;
    }
    if (wf(w, 27, 23) == 0b01001 && !wb(w, 20)) return decode_neon_structure_load_store(w);

    // VREV16/VREV32/VREV64.
    if (wf(w, 31, 23) == 0b111100111 && wf(w, 21, 20) == 0b11 && wf(w, 17, 16) == 0 &&
        wf(w, 11, 9) == 0 && !wb(w, 4)) {
        VREVInstruction::GroupSize group;
        switch (wf(w, 8, 7)) {
            case 0: group = VREVInstruction::GroupSize::Bits64; break;
            case 1: group = VREVInstruction::GroupSize::Bits32; break;
            case 2: group = VREVInstruction::GroupSize::Bits16; break;
            default: return unsupported_extended();
        }
        uint32_t size_field = wf(w, 19, 18);
        if (size_field == 0b11) return unsupported_extended();
        bool quad = wb(w, 6);
        int d_field = (wb(w, 22) ? 16 : 0) | static_cast<int>(wf(w, 15, 12));
        int m_field = (wb(w, 5) ? 16 : 0) | static_cast<int>(wf(w, 3, 0));
        ARMInstruction out;
        out.type = ARMInstructionType::ReverseElements;
        out.reverse_elements = VREVInstruction();
        out.reverse_elements.group_size = group;
        out.reverse_elements.element_bits = 8 << size_field;
        out.reverse_elements.vd = quad ? d_field >> 1 : d_field;
        out.reverse_elements.vm = quad ? m_field >> 1 : m_field;
        out.reverse_elements.is_quad = quad;
        return out;
    }

    // Bitwise three-same: VEOR / VORR (and a fallback into the generic decoder).
    if (wf(w, 31, 25) == 0b1111001 && !wb(w, 23) && wf(w, 11, 8) == 0b0001 && wb(w, 4)) {
        bool quad = wb(w, 6);
        int d_field = (wb(w, 22) ? 16 : 0) | static_cast<int>(wf(w, 15, 12));
        int n_field = (wb(w, 7) ? 16 : 0) | static_cast<int>(wf(w, 19, 16));
        int m_field = (wb(w, 5) ? 16 : 0) | static_cast<int>(wf(w, 3, 0));
        int vd = quad ? d_field >> 1 : d_field;
        int vn = quad ? n_field >> 1 : n_field;
        int vm = quad ? m_field >> 1 : m_field;
        if (wb(w, 24) && wf(w, 21, 20) == 0) {
            ARMInstruction out;
            out.type = ARMInstructionType::BitwiseExclusiveOr;
            out.bitwise_exclusive_or = VEORInstruction();
            out.bitwise_exclusive_or.vd = vd; out.bitwise_exclusive_or.vn = vn;
            out.bitwise_exclusive_or.vm = vm; out.bitwise_exclusive_or.is_quad = quad;
            return out;
        }
        if (!wb(w, 24) && wf(w, 21, 20) == 0b10) {
            ARMInstruction out;
            out.type = ARMInstructionType::BitwiseOr;
            out.bitwise_or = VORRInstruction();
            out.bitwise_or.vd = vd; out.bitwise_or.vn = vn;
            out.bitwise_or.vm = vm; out.bitwise_or.is_quad = quad;
            return out;
        }
        return decode_neon_data_processing(w);
    }

    // VADD.I<size>.
    if (wf(w, 31, 25) == 0b1111001 && !wb(w, 23) && wf(w, 11, 8) == 0b1000 && !wb(w, 24) && !wb(w, 4)) {
        uint32_t size = wf(w, 21, 20);
        if (size > 3) return decode_neon_data_processing(w);
        bool quad = wb(w, 6);
        int d_field = (wb(w, 22) ? 16 : 0) | static_cast<int>(wf(w, 15, 12));
        int n_field = (wb(w, 7) ? 16 : 0) | static_cast<int>(wf(w, 19, 16));
        int m_field = (wb(w, 5) ? 16 : 0) | static_cast<int>(wf(w, 3, 0));
        ARMInstruction out;
        out.type = ARMInstructionType::IntegerAdd;
        out.integer_add = VADDInstruction();
        out.integer_add.size = static_cast<VADDInstruction::ElementSize>(size);
        out.integer_add.vd = quad ? d_field >> 1 : d_field;
        out.integer_add.vn = quad ? n_field >> 1 : n_field;
        out.integer_add.vm = quad ? m_field >> 1 : m_field;
        out.integer_add.is_quad = quad;
        return out;
    }

    // VEXT.
    if (wf(w, 31, 24) == 0b11110010 && wb(w, 23) && wf(w, 21, 20) == 0b11 && !wb(w, 4)) {
        bool quad = wb(w, 6);
        int d_field = (wb(w, 22) ? 16 : 0) | static_cast<int>(wf(w, 15, 12));
        int n_field = (wb(w, 7) ? 16 : 0) | static_cast<int>(wf(w, 19, 16));
        int m_field = (wb(w, 5) ? 16 : 0) | static_cast<int>(wf(w, 3, 0));
        ARMInstruction out;
        out.type = ARMInstructionType::VectorExtract;
        out.vector_extract = VEXTInstruction();
        out.vector_extract.vd = quad ? d_field >> 1 : d_field;
        out.vector_extract.vn = quad ? n_field >> 1 : n_field;
        out.vector_extract.vm = quad ? m_field >> 1 : m_field;
        out.vector_extract.is_quad = quad;
        out.vector_extract.byte_offset = static_cast<int>(wf(w, 11, 8));
        return out;
    }

    // VSHL/VSHR immediate.
    if (wf(w, 31, 25) == 0b1111001 && wb(w, 23) && wb(w, 4) && !wb(w, 7)) {
        uint32_t opc = wf(w, 11, 8);
        bool uns = wb(w, 24);
        VectorShiftImmediateInstruction::Direction direction;
        if (opc == 0b0101 && !uns) direction = VectorShiftImmediateInstruction::Direction::Left;
        else if (opc == 0b0000) direction = VectorShiftImmediateInstruction::Direction::Right;
        else return decode_neon_data_processing(w);
        int imm6 = static_cast<int>(wf(w, 21, 16));
        int element_bits;
        if ((imm6 & 0b100000) != 0) element_bits = 32;
        else if ((imm6 & 0b010000) != 0) element_bits = 16;
        else if ((imm6 & 0b001000) != 0) element_bits = 8;
        else return decode_neon_data_processing(w);
        int amount = direction == VectorShiftImmediateInstruction::Direction::Left
                         ? imm6 - element_bits : 2 * element_bits - imm6;
        bool quad = wb(w, 6);
        int d_field = (wb(w, 22) ? 16 : 0) | static_cast<int>(wf(w, 15, 12));
        int m_field = (wb(w, 5) ? 16 : 0) | static_cast<int>(wf(w, 3, 0));
        ARMInstruction out;
        out.type = ARMInstructionType::VectorShiftImmediate;
        out.vector_shift_immediate = VectorShiftImmediateInstruction();
        out.vector_shift_immediate.direction = direction;
        out.vector_shift_immediate.unsigned_op = uns;
        out.vector_shift_immediate.element_bits = element_bits;
        out.vector_shift_immediate.shift_amount = amount;
        out.vector_shift_immediate.vd = quad ? d_field >> 1 : d_field;
        out.vector_shift_immediate.vm = quad ? m_field >> 1 : m_field;
        out.vector_shift_immediate.is_quad = quad;
        return out;
    }

    if (wf(w, 31, 25) == 0b1111001) return decode_neon_data_processing(w);
    return unsupported_extended();
}

} // namespace

ARMInstruction arm_decode_extended(uint32_t word) {
    uint32_t cond_bits = wf(word, 31, 28);
    if (cond_bits != 0b1111) {
        ARMCondition condition = arm_condition_from_bits(cond_bits);
        switch (wf(word, 27, 26)) {
            case 0b00:
                if (!wb(word, 25) && ((wb(word, 7) && !wb(word, 4)) || wf(word, 7, 4) == 0b0101))
                    return decode_media_misc(word, condition);
                return unsupported_extended();
            case 0b01:
                return decode_media_instructions(word, condition);
            case 0b11:
                return decode_coprocessor_extended(word, condition);
            default:
                return unsupported_extended();
        }
    }
    return decode_unconditional_extended(word);
}

//=============================================================================
// VFPv3 execution
//=============================================================================

uint32_t ARMv7CPU::singleRegister(int index) const {
    uint64_t value = registers.d(index >> 1);
    return static_cast<uint32_t>(value >> (32 * (index & 1)));
}

void ARMv7CPU::setSingleRegister(int index, uint32_t value) {
    int reg = index >> 1;
    uint64_t shift = 32u * static_cast<uint64_t>(index & 1);
    uint64_t mask = 0xFFFFFFFFull << shift;
    registers.set_d(reg, (registers.d(reg) & ~mask) | (static_cast<uint64_t>(value) << shift));
}

bool ARMv7CPU::instructionNeedsFPU(const ARMInstruction& inst) {
    switch (inst.type) {
        case ARMInstructionType::VFPDataProcessing:
        case ARMInstructionType::ExtensionRegisterLoadStore:
        case ARMInstructionType::VFPTwoRegisterTransfer:
            return true;
        case ARMInstructionType::BitwiseExclusiveOr:
        case ARMInstructionType::NeonModifiedImmediate:
        case ARMInstructionType::BitwiseOr:
        case ARMInstructionType::IntegerAdd:
        case ARMInstructionType::VectorExtract:
        case ARMInstructionType::VectorShiftImmediate:
        case ARMInstructionType::ElementLoadStore:
        case ARMInstructionType::ReverseElements:
        case ARMInstructionType::Neon:
        case ARMInstructionType::NeonStructureLoadStore:
            return true; // unconditional Advanced SIMD instructions
        default:
            return false;
    }
}

void ARMv7CPU::executeVFPRegisterTransfer(const CoprocessorRegisterTransferInstruction& instr) {
    const uint32_t fpsid = 0x410330C3u, mvfr0 = 0x11110222u, mvfr1 = 0x00011100u;
    const uint32_t enableBit = 1u << 30;

    if (instr.coprocessor == 10 && instr.opc1 == 0b111) {
        // VMRS/VMSR. FPSID/MVFR/FPEXC stay accessible while disabled —
        // that's how the kernel turns the unit back on.
        int reg = instr.crn;
        bool isFpscr = reg == 0b0001;
        bool privileged = (cpsr.raw_value() & ModeBitsMask) != UserModeBits;
        if (!(isFpscr || privileged) || (isFpscr && !fpuEnabled())) {
            raiseUndefinedInstruction();
            return;
        }
        if (instr.is_load) {
            uint32_t value = 0;
            switch (reg) {
                case 0b0000: value = fpsid; break;
                case 0b0001: value = registers.fpscr(); break;
                case 0b0110: value = mvfr1; break;
                case 0b0111: value = mvfr0; break;
                case 0b1000: value = registers.fpexc(); break;
                default: raiseUndefinedInstruction(); return;
            }
            if (instr.rt == Registers::PcIndex) {
                // VMRS APSR_nzcv, FPSCR: only the NZCV flags are written.
                if (!isFpscr) { raiseUndefinedInstruction(); return; }
                cpsr.set_raw_value((cpsr.raw_value() & 0x0FFFFFFFu) | (value & 0xF0000000u));
            } else {
                registers[instr.rt] = value;
            }
        } else {
            uint32_t value = instr.rt == Registers::PcIndex ? registers.pc_for_operand_read()
                                                            : registers[instr.rt];
            switch (reg) {
                case 0b0001: registers.set_fpscr(value); break;
                case 0b1000: registers.set_fpexc(value & enableBit); break;
                case 0b0000: case 0b0110: case 0b0111: break; // read-only
                default: raiseUndefinedInstruction(); break;
            }
        }
        return;
    }

    if (!fpuEnabled()) { raiseUndefinedInstruction(); return; }

    int n_bit = (instr.opc2 >> 2) & 1;
    if (instr.coprocessor == 10) {
        if (instr.opc1 != 0 || (instr.opc2 & 0b11) != 0 || instr.crm != 0) {
            raiseUndefinedInstruction();
            return;
        }
        int s = (instr.crn << 1) | n_bit;
        if (instr.is_load) registers[instr.rt] = singleRegister(s);
        else setSingleRegister(s, registers[instr.rt]);
        return;
    }

    // Coprocessor 11: scalars. The D register is N:Vn.
    int d_index = (n_bit << 4) | instr.crn;
    int selector = ((instr.opc1 & 0b11) << 2) | (instr.opc2 & 0b11);
    if (!instr.is_load && (instr.opc1 & 0b100) != 0) {
        executeVDUPFromCore(d_index, instr.opc1, instr.opc2, instr.rt);
        return;
    }
    int size, lane;
    if ((selector & 0b1000) != 0) { size = 8; lane = selector & 0b111; }
    else if ((selector & 0b0001) != 0) { size = 16; lane = (selector >> 1) & 0b11; }
    else if ((selector & 0b0011) == 0) { size = 32; lane = (selector >> 2) & 1; }
    else { raiseUndefinedInstruction(); return; }
    uint64_t shift = static_cast<uint64_t>(size * lane);
    uint64_t mask = size == 32 ? 0xFFFFFFFFull : ((1ull << size) - 1ull);
    if (instr.is_load) {
        bool uns = (instr.opc1 & 0b100) != 0;
        if (uns && size == 32) { raiseUndefinedInstruction(); return; }
        uint64_t raw = (registers.d(d_index) >> shift) & mask;
        if (uns || size == 32) {
            registers[instr.rt] = static_cast<uint32_t>(raw);
        } else {
            uint64_t signBit = 1ull << (size - 1);
            uint64_t value = (raw ^ signBit) - signBit;
            registers[instr.rt] = static_cast<uint32_t>(static_cast<int64_t>(value));
        }
    } else {
        uint64_t old = registers.d(d_index);
        uint64_t field = (static_cast<uint64_t>(registers[instr.rt]) & mask) << shift;
        registers.set_d(d_index, (old & ~(mask << shift)) | field);
    }
}

void ARMv7CPU::executeVDUPFromCore(int d_index, int opc1, int opc2, int rt) {
    int b = (opc1 >> 1) & 1, e = opc2 & 1;
    bool is_quad = (opc1 & 1) != 0;
    uint64_t value = registers[rt];
    uint64_t pattern;
    switch (b << 1 | e) {
        case 0b00: pattern = value | (value << 32); break;
        case 0b01: pattern = (value & 0xFFFFu) * 0x0001000100010001ull; break;
        case 0b10: pattern = (value & 0xFFu) * 0x0101010101010101ull; break;
        default: raiseUndefinedInstruction(); return;
    }
    if (is_quad && ((d_index & 1) != 0)) { raiseUndefinedInstruction(); return; }
    registers.set_d(d_index, pattern);
    if (is_quad) registers.set_d(d_index + 1, pattern);
}

void ARMv7CPU::executeExtensionRegisterLoadStore(const ExtensionRegisterLoadStoreInstruction& instr) {
    uint32_t base = instr.rn == Registers::PcIndex
                        ? ((currentInstructionAddress + (cpsr.thumb_state() ? 4u : 8u)) & ~3u)
                        : registers[instr.rn];
    uint32_t span = static_cast<uint32_t>(instr.word_count) * 4u;
    uint32_t start = base;
    switch (instr.addressing) {
        case ExtensionRegisterLoadStoreInstruction::Addressing::Offset:
            start = instr.add_offset ? base + span : base - span;
            break;
        case ExtensionRegisterLoadStoreInstruction::Addressing::IncrementAfter:
            break;
        case ExtensionRegisterLoadStoreInstruction::Addressing::DecrementBefore:
            start = base - span;
            break;
    }
    uint32_t address = start;
    try {
        for (int index = instr.first_register; index < instr.first_register + instr.register_count; ++index) {
            if (instr.is_double) {
                uint32_t low = readData(address, 4);
                uint32_t high = readData(address + 4, 4);
                if (instr.is_load) registers.set_d(index, static_cast<uint64_t>(low) | (static_cast<uint64_t>(high) << 32));
                else {
                    uint64_t value = registers.d(index);
                    writeData(static_cast<uint32_t>(value), address, 4);
                    writeData(static_cast<uint32_t>(value >> 32), address + 4, 4);
                }
                address += 8;
            } else {
                if (instr.is_load) setSingleRegister(index, readData(address, 4));
                else writeData(singleRegister(index), address, 4);
                address += 4;
            }
        }
    } catch (const MemoryAccessError& error) {
        if (!raiseDataAbort(error, address))
            lastError = CPUError{ CPUError::Kind::MemoryFault, 0, address, error, "" };
        return;
    } catch (...) {
        lastError = CPUError{ CPUError::Kind::MemoryFault, 0, address,
                              MemoryAccessError(MemoryAccessError::Kind::UnmappedAddress, address), "" };
        return;
    }
    switch (instr.addressing) {
        case ExtensionRegisterLoadStoreInstruction::Addressing::IncrementAfter:
            if (instr.increment_writeback) registers[instr.rn] = base + span;
            break;
        case ExtensionRegisterLoadStoreInstruction::Addressing::DecrementBefore:
            registers[instr.rn] = base - span;
            break;
        default: break;
    }
}

void ARMv7CPU::executeVFPTwoRegisterTransfer(const VFPTwoRegisterTransferInstruction& instr) {
    if (instr.is_double) {
        if (instr.to_core) {
            uint64_t value = registers.d(instr.extension_register);
            registers[instr.rt] = static_cast<uint32_t>(value);
            registers[instr.rt2] = static_cast<uint32_t>(value >> 32);
        } else {
            registers.set_d(instr.extension_register,
                            static_cast<uint64_t>(registers[instr.rt]) |
                            (static_cast<uint64_t>(registers[instr.rt2]) << 32));
        }
    } else {
        if (instr.to_core) {
            registers[instr.rt] = singleRegister(instr.extension_register);
            registers[instr.rt2] = singleRegister(instr.extension_register + 1);
        } else {
            setSingleRegister(instr.extension_register, registers[instr.rt]);
            setSingleRegister(instr.extension_register + 1, registers[instr.rt2]);
        }
    }
}

namespace {

inline uint32_t f32_bits(float v) { uint32_t b; std::memcpy(&b, &v, 4); return b; }
inline float f32_from(uint32_t b) { float v; std::memcpy(&v, &b, 4); return v; }
inline uint64_t f64_bits(double v) { uint64_t b; std::memcpy(&b, &v, 8); return b; }
inline double f64_from(uint64_t b) { double v; std::memcpy(&v, &b, 8); return v; }

template <typename T> struct VFPTraits;
template <> struct VFPTraits<float> {
    using Bits = uint32_t;
    static Bits bits(float v) { return f32_bits(v); }
    static float from(Bits b) { return f32_from(b); }
    static constexpr Bits sign = 0x80000000u, exp = 0x7F800000u;
    static constexpr Bits quiet = 0x00400000u, payload = 0x003FFFFFu;
    static constexpr Bits default_nan = 0x7FC00000u;
};
template <> struct VFPTraits<double> {
    using Bits = uint64_t;
    static Bits bits(double v) { return f64_bits(v); }
    static double from(Bits b) { return f64_from(b); }
    static constexpr Bits sign = 0x8000000000000000ull, exp = 0x7FF0000000000000ull;
    static constexpr Bits quiet = 0x0008000000000000ull, payload = 0x0007FFFFFFFFFFFFull;
    static constexpr Bits default_nan = 0x7FF8000000000000ull;
};

template <typename T> bool vfp_is_signaling_nan(T v) {
    using Tr = VFPTraits<T>;
    typename Tr::Bits b = Tr::bits(v);
    return (b & Tr::exp) == Tr::exp && (b & Tr::quiet) == 0 && (b & Tr::payload) != 0;
}
template <typename T> T vfp_quieted(T v) {
    using Tr = VFPTraits<T>;
    return Tr::from(Tr::bits(v) | Tr::quiet);
}
template <typename T> T vfp_default_nan() { return VFPTraits<T>::from(VFPTraits<T>::default_nan); }
template <typename T> T vfp_negated(T v) {
    using Tr = VFPTraits<T>;
    return Tr::from(Tr::bits(v) ^ Tr::sign);
}

template <typename T> T vfp_flush_input(T value, bool fz) {
    if (fz && std::fpclassify(value) == FP_SUBNORMAL)
        return std::signbit(value) ? static_cast<T>(-0.0) : static_cast<T>(0.0);
    return value;
}
template <typename T> T vfp_flush_output(T value, bool fz, bool dn) {
    if (std::isnan(value) && dn) return vfp_default_nan<T>();
    return vfp_flush_input(value, fz);
}
template <typename T> bool vfp_process_nans(T a, T b, bool dn, T& out) {
    bool as = vfp_is_signaling_nan(a), bs = vfp_is_signaling_nan(b);
    if (!as && !bs && !std::isnan(a) && !std::isnan(b)) return false;
    T nan = as ? a : (bs ? b : (std::isnan(a) ? a : b));
    out = dn ? vfp_default_nan<T>() : vfp_quieted(nan);
    return true;
}
template <typename T, typename Op> T vfp_binary(T a, T b, Op op, bool fz, bool dn) {
    T nan;
    if (vfp_process_nans(a, b, dn, nan)) return nan;
    return vfp_flush_output(op(a, b), fz, dn);
}

enum class FPRounding { Nearest, Up, Down, TowardZero };

/// Swift's roundToSingle: static_cast<float>(double) is nearest-even, then
/// directed modes move by one float ULP when that isn't the exact result.
float round_to_single(double value, FPRounding mode) {
    int saved = fegetround();
    fesetround(FE_TONEAREST);
    float nearest = static_cast<float>(value);
    fesetround(saved);
    if (mode == FPRounding::Nearest || static_cast<double>(nearest) == value) return nearest;
    bool above = static_cast<double>(nearest) > value;
    switch (mode) {
        case FPRounding::Up:   return above ? nearest : std::nextafter(nearest, INFINITY);
        case FPRounding::Down: return above ? std::nextafter(nearest, -INFINITY) : nearest;
        case FPRounding::TowardZero:
        default:
            return (value > 0) == above ? (above ? std::nextafter(nearest, -INFINITY)
                                                : std::nextafter(nearest, INFINITY)) : nearest;
    }
}

} // namespace

void ARMv7CPU::executeVFPDataProcessing(const VFPDataProcessingInstruction& instr) {
    uint32_t fpscr = registers.fpscr();
    bool fz = (fpscr & (1u << 24)) != 0;
    bool dn = (fpscr & (1u << 25)) != 0;
    FPRounding rounding;
    switch ((fpscr >> 22) & 0b11) {
        case 0b01: rounding = FPRounding::Up; break;
        case 0b10: rounding = FPRounding::Down; break;
        case 0b11: rounding = FPRounding::TowardZero; break;
        default: rounding = FPRounding::Nearest; break;
    }
    int savedRound = fegetround();
    switch (rounding) {
        case FPRounding::Up: fesetround(FE_UPWARD); break;
        case FPRounding::Down: fesetround(FE_DOWNWARD); break;
        case FPRounding::TowardZero: fesetround(FE_TOWARDZERO); break;
        default: fesetround(FE_TONEAREST); break;
    }

    auto read_double = [&](int index) {
        return vfp_flush_input(f64_from(registers.d(index)), fz);
    };
    auto read_single = [&](int index) {
        return vfp_flush_input(f32_from(singleRegister(index)), fz);
    };
    auto write_double = [&](int index, double value) { registers.set_d(index, f64_bits(value)); };
    auto write_single = [&](int index, float value) { setSingleRegister(index, f32_bits(value)); };

    using Op = VFPDataProcessingInstruction::Operation;
    switch (instr.operation) {
        case Op::MultiplyAccumulate:
        case Op::Multiply:
        case Op::NegatedMultiply:
        case Op::Add:
        case Op::Subtract:
        case Op::Divide: {
            auto arithmetic = [&](auto tag) {
                using T = decltype(tag);
                auto read = [&](int i) -> T {
                    if constexpr (std::is_same_v<T, double>) return read_double(i);
                    else return read_single(i);
                };
                auto write = [&](int i, T v) {
                    if constexpr (std::is_same_v<T, double>) write_double(i, v);
                    else write_single(i, v);
                };
                switch (instr.operation) {
                    case Op::MultiplyAccumulate: {
                        T product = vfp_binary(read(instr.n), read(instr.m), std::multiplies<T>(), fz, dn);
                        if (instr.negate_product) product = vfp_negated(product);
                        T acc = read(instr.d);
                        if (instr.negate_accumulator) acc = vfp_negated(acc);
                        write(instr.d, vfp_binary(acc, product, std::plus<T>(), fz, dn));
                        break;
                    }
                    case Op::Multiply:
                        write(instr.d, vfp_binary(read(instr.n), read(instr.m), std::multiplies<T>(), fz, dn));
                        break;
                    case Op::NegatedMultiply:
                        write(instr.d, vfp_negated(vfp_binary(read(instr.n), read(instr.m), std::multiplies<T>(), fz, dn)));
                        break;
                    case Op::Add:
                        write(instr.d, vfp_binary(read(instr.n), read(instr.m), std::plus<T>(), fz, dn));
                        break;
                    case Op::Subtract:
                        write(instr.d, vfp_binary(read(instr.n), read(instr.m), std::minus<T>(), fz, dn));
                        break;
                    case Op::Divide:
                        write(instr.d, vfp_binary(read(instr.n), read(instr.m), std::divides<T>(), fz, dn));
                        break;
                    default: break;
                }
            };
            if (instr.is_double) arithmetic(double{});
            else arithmetic(float{});
            break;
        }
        case Op::MoveImmediate:
            if (instr.is_double) registers.set_d(instr.d, instr.immediate);
            else setSingleRegister(instr.d, static_cast<uint32_t>(instr.immediate));
            break;
        case Op::Move:
            if (instr.is_double) registers.set_d(instr.d, registers.d(instr.m));
            else setSingleRegister(instr.d, singleRegister(instr.m));
            break;
        case Op::Absolute:
            if (instr.is_double) registers.set_d(instr.d, registers.d(instr.m) & ~(1ull << 63));
            else setSingleRegister(instr.d, singleRegister(instr.m) & ~(1u << 31));
            break;
        case Op::Negate:
            if (instr.is_double) registers.set_d(instr.d, registers.d(instr.m) ^ (1ull << 63));
            else setSingleRegister(instr.d, singleRegister(instr.m) ^ (1u << 31));
            break;
        case Op::SquareRoot:
            if (instr.is_double) {
                double x = read_double(instr.m);
                double nan;
                write_double(instr.d, std::isnan(x) ? (vfp_process_nans(x, x, dn, nan) ? nan : x)
                                                    : vfp_flush_output(std::sqrt(x), fz, dn));
            } else {
                float x = read_single(instr.m);
                float nan;
                write_single(instr.d, std::isnan(x) ? (vfp_process_nans(x, x, dn, nan) ? nan : x)
                                                    : vfp_flush_output(std::sqrt(x), fz, dn));
            }
            break;
        case Op::Compare: {
            double a = instr.is_double ? read_double(instr.d) : static_cast<double>(read_single(instr.d));
            double b = instr.with_zero ? 0.0
                                       : (instr.is_double ? read_double(instr.m)
                                                          : static_cast<double>(read_single(instr.m)));
            uint32_t nzcv;
            if (std::isnan(a) || std::isnan(b)) nzcv = 0b0011;
            else if (a == b) nzcv = 0b0110;
            else if (a < b) nzcv = 0b1000;
            else nzcv = 0b0010;
            registers.set_fpscr((fpscr & 0x0FFFFFFFu) | (nzcv << 28));
            break;
        }
        case Op::ConvertPrecision: {
            fesetround(FE_TONEAREST);
            if (instr.is_double) {
                float converted = static_cast<float>(read_double(instr.m));
                write_single(instr.d, vfp_flush_output(converted, fz, dn));
            } else {
                double converted = static_cast<double>(read_single(instr.m));
                write_double(instr.d, vfp_flush_output(converted, fz, dn));
            }
            fesetround(rounding == FPRounding::Up ? FE_UPWARD :
                       rounding == FPRounding::Down ? FE_DOWNWARD :
                       rounding == FPRounding::TowardZero ? FE_TOWARDZERO : FE_TONEAREST);
            break;
        }
        case Op::ConvertFromInteger: {
            uint32_t raw = singleRegister(instr.m);
            double exact = instr.convert_signed ? static_cast<double>(static_cast<int32_t>(raw))
                                                : static_cast<double>(raw);
            if (instr.is_double) write_double(instr.d, vfp_flush_output(exact, fz, dn));
            else write_single(instr.d, vfp_flush_output(round_to_single(exact, rounding), fz, dn));
            break;
        }
        case Op::ConvertToInteger: {
            if (instr.round_toward_zero) fesetround(FE_TOWARDZERO); // VCVTR
            double value = instr.is_double ? read_double(instr.m)
                                           : static_cast<double>(read_single(instr.m));
            double rounded = std::nearbyint(value);
            uint32_t result;
            if (std::isnan(value)) result = 0;
            else if (instr.convert_signed) {
                if (rounded >= 2147483647.0) result = 0x7FFFFFFFu;
                else if (rounded <= -2147483648.0) result = 0x80000000u;
                else result = static_cast<uint32_t>(static_cast<int32_t>(rounded));
            } else {
                if (rounded >= 4294967295.0) result = 0xFFFFFFFFu;
                else if (rounded <= 0.0) result = 0;
                else result = static_cast<uint32_t>(rounded);
            }
            setSingleRegister(instr.d, result);
            if (instr.round_toward_zero)
                fesetround(rounding == FPRounding::Up ? FE_UPWARD :
                           rounding == FPRounding::Down ? FE_DOWNWARD :
                           rounding == FPRounding::TowardZero ? FE_TOWARDZERO : FE_TONEAREST);
            break;
        }
    }
    fesetround(savedRound);
}

//=============================================================================
// Advanced SIMD (NEON) execution
//=============================================================================

void ARMv7CPU::neonElements(int first, int count, int esize, uint64_t* out) const {
    int per_register = 64 / esize;
    uint64_t m = neonMask(esize);
    for (int r = 0; r < count; ++r) {
        uint64_t value = registers.d((first + r) & 31);
        for (int e = 0; e < per_register; ++e)
            out[r * per_register + e] = (value >> (e * esize)) & m;
    }
}

void ARMv7CPU::neonSetElements(int first, const uint64_t* values, int count, int esize) {
    int per_register = 64 / esize;
    uint64_t m = neonMask(esize);
    for (int r = 0; r < count / per_register; ++r) {
        uint64_t value = 0;
        for (int e = 0; e < per_register; ++e)
            value |= (values[r * per_register + e] & m) << (e * esize);
        registers.set_d((first + r) & 31, value);
    }
}

uint64_t ARMv7CPU::neonSaturate(int64_t value, int esize, bool unsigned_op) {
    uint64_t m = neonMask(esize);
    if (unsigned_op) {
        int64_t maximum = esize >= 64 ? INT64_MAX : static_cast<int64_t>((1ull << esize) - 1ull);
        if (value < 0) { noteNeonSaturation(); return 0; }
        if (esize < 64 && value > maximum) { noteNeonSaturation(); return static_cast<uint64_t>(maximum); }
        return static_cast<uint64_t>(value);
    }
    int64_t maximum = esize >= 64 ? INT64_MAX : ((int64_t(1) << (esize - 1)) - 1);
    int64_t minimum = esize >= 64 ? INT64_MIN : -(int64_t(1) << (esize - 1));
    if (value > maximum) { noteNeonSaturation(); return static_cast<uint64_t>(maximum) & m; }
    if (value < minimum) { noteNeonSaturation(); return static_cast<uint64_t>(value) & m; }
    return static_cast<uint64_t>(value) & m;
}

uint64_t ARMv7CPU::neonSaturatingAdd(uint64_t a, uint64_t b, int esize, bool unsigned_op, bool subtract) {
    if (esize < 64) {
        int64_t x = unsigned_op ? static_cast<int64_t>(a) : neonSigned(a, esize);
        int64_t y = unsigned_op ? static_cast<int64_t>(b) : neonSigned(b, esize);
        int64_t value = subtract ? x - y : x + y;
        return neonSaturate(value, esize, unsigned_op);
    }
    if (unsigned_op) {
        if (subtract) {
            if (b > a) { noteNeonSaturation(); return 0; }
            return a - b;
        }
        uint64_t sum = a + b;
        if (sum < a) { noteNeonSaturation(); return UINT64_MAX; }
        return sum;
    }
    int64_t x = static_cast<int64_t>(a), y = static_cast<int64_t>(b);
    bool overflow = subtract ? ((y < 0 && x > INT64_MAX + y) || (y > 0 && x < INT64_MIN + y))
                             : ((y > 0 && x > INT64_MAX - y) || (y < 0 && x < INT64_MIN - y));
    int64_t result = subtract ? x - y : x + y;
    if (overflow) { noteNeonSaturation(); return static_cast<uint64_t>(x >= 0 ? INT64_MAX : INT64_MIN); }
    return static_cast<uint64_t>(result);
}

uint64_t ARMv7CPU::neonShiftByRegister(uint64_t value, uint64_t shift_element, int esize,
                                       bool unsigned_op, bool rounding, bool saturating) {
    int shift = static_cast<int8_t>(shift_element & 0xFFu);
    uint64_t m = neonMask(esize);
    if (shift >= 0) {
        if (!saturating) return shift >= esize ? 0 : (value << shift) & m;
        if (value == 0) return 0;
        if (unsigned_op) {
            if (shift >= esize) { noteNeonSaturation(); return m; }
            uint64_t shifted = (value << shift) & m;
            if ((shifted >> shift) != value) { noteNeonSaturation(); return m; }
            return shifted;
        }
        int64_t x = neonSigned(value, esize);
        int64_t maximum = esize >= 64 ? INT64_MAX : ((int64_t(1) << (esize - 1)) - 1);
        uint64_t minimum_bits = static_cast<uint64_t>(~maximum) & m;
        if (shift >= esize - 1) {
            if (x == 0) return 0;
            noteNeonSaturation();
            return x > 0 ? static_cast<uint64_t>(maximum) : minimum_bits;
        }
        int64_t shifted = x << shift;
        if ((shifted >> shift) != x || neonSigned(static_cast<uint64_t>(shifted) & m, esize) != shifted) {
            noteNeonSaturation();
            return x > 0 ? static_cast<uint64_t>(maximum) : minimum_bits;
        }
        return static_cast<uint64_t>(shifted) & m;
    }
    int right = -shift;
    if (unsigned_op) {
        if (right > esize) return 0;
        if (right == esize) return rounding ? ((value >> (esize - 1)) & 1ull) : 0;
        uint64_t base = value >> right;
        return rounding ? (base + ((value >> (right - 1)) & 1ull)) & m : base;
    }
    int64_t x = neonSigned(value, esize);
    if (right >= esize) {
        if (rounding) return 0;
        return x < 0 ? m : 0;
    }
    int64_t base = x >> right;
    int64_t result = rounding ? base + ((x >> (right - 1)) & 1) : base;
    return static_cast<uint64_t>(result) & m;
}

uint64_t ARMv7CPU::neonSaturatingRoundingShift(uint64_t value, uint64_t shift_element, int esize, bool unsigned_op) {
    int shift = static_cast<int8_t>(shift_element & 0xFFu);
    if (shift >= 0)
        return neonShiftByRegister(value, shift_element, esize, unsigned_op, false, true);
    return neonShiftByRegister(value, shift_element, esize, unsigned_op, true, false);
}

uint64_t ARMv7CPU::neonDoublingMultiplyHigh(uint64_t a, uint64_t b, int esize, bool rounding) {
    int64_t x = neonSigned(a, esize), y = neonSigned(b, esize);
    int64_t minimum = -(int64_t(1) << (esize - 1));
    if (x == minimum && y == minimum) {
        noteNeonSaturation();
        return neonMask(esize) >> 1;
    }
    int64_t product = 2 * x * y; // |x*y| < 2^62 for esize <= 32
    if (rounding) product += int64_t(1) << (esize - 1);
    return static_cast<uint64_t>(product >> esize) & neonMask(esize);
}

uint64_t ARMv7CPU::neonSaturatingDoubledProduct(int64_t x, int64_t y, int bits) {
    // Portable signed product via unsigned magnitudes (no __int128), so
    // this builds on MSVC/MinGW too.
    uint64_t abs_x = static_cast<uint64_t>(x < 0 ? -static_cast<int64_t>(x) : x);
    uint64_t abs_y = static_cast<uint64_t>(y < 0 ? -static_cast<int64_t>(y) : y);
    uint64_t product = abs_x * abs_y;
    const bool negative = (x < 0) != (y < 0);
    const uint64_t limit = negative ? (static_cast<uint64_t>(1) << 63)
                                    : static_cast<uint64_t>(INT64_MAX);
    if (product > limit / 2) {
        noteNeonSaturation();
        return neonMask(bits) >> 1;
    }
    const uint64_t doubled = product * 2;
    const int64_t signed_doubled = negative ? -static_cast<int64_t>(doubled) : static_cast<int64_t>(doubled);
    return neonSaturate(signed_doubled, bits, false);
}

uint64_t ARMv7CPU::neonPolynomialMultiply(uint64_t a, uint64_t b, int esize) {
    uint64_t result = 0;
    for (int bit = 0; bit < esize; ++bit)
        if (((b >> bit) & 1ull) != 0) result ^= a << bit;
    return result;
}

float ARMv7CPU::neonFloat(uint64_t bits) {
    float value = f32_from(static_cast<uint32_t>(bits));
    if (std::fpclassify(value) == FP_SUBNORMAL)
        return std::signbit(value) ? -0.0f : 0.0f;
    return value;
}

uint64_t ARMv7CPU::neonBits(float value) {
    if (std::isnan(value)) return 0x7FC00000ull;
    if (std::fpclassify(value) == FP_SUBNORMAL) return std::signbit(value) ? 0x80000000ull : 0ull;
    return f32_bits(value);
}

float ARMv7CPU::neonFloatMaxMin(float a, float b, bool maximum) {
    if (std::isnan(a) || std::isnan(b)) return std::numeric_limits<float>::quiet_NaN();
    if (a == 0.0f && b == 0.0f) {
        bool an = std::signbit(a), bn = std::signbit(b);
        return maximum ? ((an && bn) ? -0.0f : 0.0f) : ((an || bn) ? -0.0f : 0.0f);
    }
    return maximum ? std::max(a, b) : std::min(a, b);
}

double ARMv7CPU::recipEstimate(double a) {
    double q = std::floor(a * 512.0);
    double r = 1.0 / ((q + 0.5) / 512.0);
    double s = std::floor(r * 256.0 + 0.5);
    return s / 256.0;
}

double ARMv7CPU::recipSqrtEstimate(double a) {
    double q, r;
    if (a < 0.5) {
        q = std::floor(a * 512.0);
        r = 1.0 / std::sqrt((q + 0.5) / 512.0);
    } else {
        q = std::floor(a * 256.0);
        r = 1.0 / std::sqrt((q + 0.5) / 256.0);
    }
    double s = std::floor(r * 256.0 + 0.5);
    return s / 256.0;
}

uint64_t ARMv7CPU::floatReciprocalEstimate(uint64_t bits) {
    float value = neonFloat(bits);
    if (std::isnan(value)) return 0x7FC00000ull;
    if (std::isinf(value)) return std::signbit(value) ? 0x80000000ull : 0ull;
    if (value == 0.0f) return std::signbit(value) ? 0xFF800000ull : 0x7F800000ull;
    uint32_t raw = static_cast<uint32_t>(bits);
    int exponent = static_cast<int>((raw >> 23) & 0xFFu);
    if (exponent >= 253) return raw & 0x80000000u; // underflows to a flushed zero
    float scaled = f32_from((raw & 0x007FFFFFu) | 0x3F000000u);
    uint32_t estimate = f32_bits(static_cast<float>(recipEstimate(static_cast<double>(scaled))));
    return static_cast<uint64_t>((raw & 0x80000000u) | ((253u - static_cast<uint32_t>(exponent)) << 23) |
                                 (estimate & 0x007FFFFFu));
}

uint64_t ARMv7CPU::floatReciprocalSquareRootEstimate(uint64_t bits) {
    float value = neonFloat(bits);
    if (std::isnan(value) || (value < 0.0f && value != 0.0f)) return 0x7FC00000ull;
    if (value == 0.0f) return std::signbit(value) ? 0xFF800000ull : 0x7F800000ull;
    if (std::isinf(value)) return 0ull;
    uint32_t raw = static_cast<uint32_t>(bits);
    uint32_t exponent = (raw >> 23) & 0xFFu;
    uint32_t scaled_exponent = (exponent & 1u) == 0 ? 126u : 125u;
    float scaled = f32_from((raw & 0x007FFFFFu) | (scaled_exponent << 23));
    uint32_t estimate = f32_bits(static_cast<float>(recipSqrtEstimate(static_cast<double>(scaled))));
    return static_cast<uint64_t>(((380u - exponent) / 2u) << 23 | (estimate & 0x007FFFFFu));
}

void ARMv7CPU::executeNEONModifiedImmediate(const NEONModifiedImmediateInstruction& instr) {
    int count = instr.is_quad ? 2 : 1;
    for (int i = 0; i < count; ++i) {
        int d = (instr.vd + i) & 31;
        uint64_t old = registers.d(d);
        switch (instr.operation) {
            case NEONModifiedImmediateInstruction::Operation::Move:    registers.set_d(d, instr.imm64); break;
            case NEONModifiedImmediateInstruction::Operation::MoveNot: registers.set_d(d, ~instr.imm64); break;
            case NEONModifiedImmediateInstruction::Operation::Orr:     registers.set_d(d, old | instr.imm64); break;
            case NEONModifiedImmediateInstruction::Operation::Bic:     registers.set_d(d, old & ~instr.imm64); break;
        }
    }
}

void ARMv7CPU::executeBitwiseExclusiveOr(const VEORInstruction& instr) {
    int count = instr.is_quad ? 2 : 1;
    for (int i = 0; i < count; ++i)
        registers.set_d((instr.vd + i) & 31,
                        registers.d((instr.vn + i) & 31) ^ registers.d((instr.vm + i) & 31));
}

void ARMv7CPU::executeBitwiseOr(const VORRInstruction& instr) {
    int count = instr.is_quad ? 2 : 1;
    for (int i = 0; i < count; ++i)
        registers.set_d((instr.vd + i) & 31,
                        registers.d((instr.vn + i) & 31) | registers.d((instr.vm + i) & 31));
}

void ARMv7CPU::executeIntegerAdd(const VADDInstruction& instr) {
    int lane_bits;
    switch (instr.size) {
        case VADDInstruction::ElementSize::Bits8: lane_bits = 8; break;
        case VADDInstruction::ElementSize::Bits16: lane_bits = 16; break;
        case VADDInstruction::ElementSize::Bits32: lane_bits = 32; break;
        case VADDInstruction::ElementSize::Bits64: lane_bits = 64; break;
        default: lane_bits = 32; break;
    }
    int lane_count = 64 / lane_bits;
    uint64_t m = neonMask(lane_bits);
    int count = instr.is_quad ? 2 : 1;
    for (int lane = 0; lane < count; ++lane) {
        uint64_t a = registers.d((instr.vn + lane) & 31);
        uint64_t b = registers.d((instr.vm + lane) & 31);
        uint64_t result = 0;
        for (int e = 0; e < lane_count; ++e) {
            int offset = e * lane_bits;
            uint64_t sum = ((a >> offset) + (b >> offset)) & m;
            result |= sum << offset;
        }
        registers.set_d((instr.vd + lane) & 31, result);
    }
}

void ARMv7CPU::executeVectorExtract(const VEXTInstruction& instr) {
    int count = instr.is_quad ? 2 : 1;
    int dn = instr.vn & 31, dm = instr.vm & 31, dd = instr.vd & 31;
    int total = count * 8;
    auto byte = [&](int index) -> uint64_t {
        uint64_t source = index < total ? registers.d((dn + index / 8) & 31)
                                        : registers.d((dm + (index - total) / 8) & 31);
        return (source >> ((index % 8) * 8)) & 0xFFull;
    };
    uint64_t r0 = 0, r1 = 0;
    for (int position = 0; position < 8; ++position) {
        r0 |= byte(instr.byte_offset + position) << (position * 8);
        if (count == 2) r1 |= byte(instr.byte_offset + 8 + position) << (position * 8);
    }
    registers.set_d(dd, r0);
    if (count == 2) registers.set_d((dd + 1) & 31, r1);
}

void ARMv7CPU::executeVectorShiftImmediate(const VectorShiftImmediateInstruction& instr) {
    uint64_t m = neonMask(instr.element_bits);
    int lane_count = 64 / instr.element_bits;
    int count = instr.is_quad ? 2 : 1;
    for (int lane = 0; lane < count; ++lane) {
        uint64_t source = registers.d((instr.vm + lane) & 31);
        uint64_t result = 0;
        for (int e = 0; e < lane_count; ++e) {
            int offset = e * instr.element_bits;
            uint64_t value = (source >> offset) & m;
            uint64_t shifted;
            if (instr.direction == VectorShiftImmediateInstruction::Direction::Left) {
                shifted = instr.shift_amount >= 64 ? 0 : (value << instr.shift_amount) & m;
            } else if (instr.unsigned_op) {
                shifted = value >> instr.shift_amount;
            } else {
                uint64_t sign_bit = 1ull << (instr.element_bits - 1);
                uint64_t extended = (value & sign_bit) != 0 ? (value | ~m) : value;
                shifted = static_cast<uint64_t>(static_cast<int64_t>(extended) >> instr.shift_amount) & m;
            }
            result |= shifted << offset;
        }
        registers.set_d((instr.vd + lane) & 31, result);
    }
}

void ARMv7CPU::executeElementLoadStore(const ElementLoadStoreInstruction& instr) {
    uint32_t base = operandValue(instr.rn);
    uint32_t address = base;
    try {
        for (int i = 0; i < instr.register_count; ++i) {
            int reg = (instr.first_register + i) & 31;
            if (instr.is_load) {
                uint32_t low = readData(address, 4);
                uint32_t high = readData(address + 4, 4);
                registers.set_d(reg, static_cast<uint64_t>(low) | (static_cast<uint64_t>(high) << 32));
            } else {
                uint64_t value = registers.d(reg);
                writeData(static_cast<uint32_t>(value), address, 4);
                writeData(static_cast<uint32_t>(value >> 32), address + 4, 4);
            }
            address += 8;
        }
    } catch (const MemoryAccessError& error) {
        if (!raiseDataAbort(error, address))
            lastError = CPUError{ CPUError::Kind::MemoryFault, 0, address, error, "" };
        return;
    } catch (...) {
        lastError = CPUError{ CPUError::Kind::MemoryFault, 0, address,
                              MemoryAccessError(MemoryAccessError::Kind::UnmappedAddress, address), "" };
        return;
    }
    switch (instr.writeback) {
        case ElementLoadStoreInstruction::Writeback::None: break;
        case ElementLoadStoreInstruction::Writeback::ByTransferSize:
            registers[instr.rn] = base + static_cast<uint32_t>(instr.register_count) * 8u;
            break;
        case ElementLoadStoreInstruction::Writeback::Register:
            registers[instr.rn] = base + operandValue(instr.rm);
            break;
    }
}

void ARMv7CPU::executeReverseElements(const VREVInstruction& instr) {
    int group_bits;
    switch (instr.group_size) {
        case VREVInstruction::GroupSize::Bits64: group_bits = 64; break;
        case VREVInstruction::GroupSize::Bits32: group_bits = 32; break;
        case VREVInstruction::GroupSize::Bits16: group_bits = 16; break;
        default: group_bits = 64; break;
    }
    int element_bits = instr.element_bits;
    int per_group = group_bits / element_bits;
    int groups = 64 / group_bits;
    uint64_t element_mask = neonMask(element_bits);
    int count = instr.is_quad ? 2 : 1;
    for (int lane = 0; lane < count; ++lane) {
        uint64_t source = registers.d((instr.vm + lane) & 31);
        uint64_t result = 0;
        for (int group = 0; group < groups; ++group) {
            for (int e = 0; e < per_group; ++e) {
                int source_shift = group * group_bits + e * element_bits;
                int destination = per_group - 1 - e;
                int destination_shift = group * group_bits + destination * element_bits;
                uint64_t value = (source >> source_shift) & element_mask;
                result |= value << destination_shift;
            }
        }
        registers.set_d((instr.vd + lane) & 31, result);
    }
}

void ARMv7CPU::executeNEON(const NEONInstruction& instr) {
    // Advanced SIMD uses the standard FPSCR: nearest rounding, denormals
    // flushed, NaN results replaced by the default NaN (neonBits).
    int savedRound = fegetround();
    fesetround(FE_TONEAREST);
    switch (instr.operation) {
        case NEONInstruction::Operation::Same: executeNEONSameLength(instr); break;
        case NEONInstruction::Operation::Long: executeNEONLong(instr); break;
        case NEONInstruction::Operation::Wide: executeNEONWide(instr); break;
        case NEONInstruction::Operation::NarrowHigh: executeNEONNarrowHigh(instr); break;
        case NEONInstruction::Operation::ByScalar: executeNEONByScalar(instr); break;
        case NEONInstruction::Operation::Shift: executeNEONShift(instr); break;
        case NEONInstruction::Operation::Misc: executeNEONMisc(instr); break;
        case NEONInstruction::Operation::TableLookup: executeNEONTableLookup(instr); break;
        case NEONInstruction::Operation::DuplicateScalar: {
            uint64_t scalar[32];
            neonElements(instr.m, 1, instr.esize, scalar);
            int regs = instr.is_quad ? 2 : 1;
            int count = regs * 64 / instr.esize;
            uint64_t repeated[32];
            for (int i = 0; i < count; ++i) repeated[i] = scalar[instr.index];
            neonSetElements(instr.d, repeated, count, instr.esize);
            break;
        }
    }
    fesetround(savedRound);
}

void ARMv7CPU::executeNEONSameLength(const NEONInstruction& instr) {
    using Op = NEONInstruction::SameOp;
    int regs = instr.is_quad ? 2 : 1;
    int esize = instr.esize;
    int total = regs * 64 / esize;
    uint64_t a[32], b[32], old[32], out[32] = {};
    neonElements(instr.n, regs, esize, a);
    neonElements(instr.m, regs, esize, b);
    neonElements(instr.d, regs, esize, old);
    uint64_t m = neonMask(esize);
    bool uns = instr.unsigned_op;
    uint64_t ones = m;
    auto ext = [&](uint64_t v) -> int64_t { return uns ? static_cast<int64_t>(v) : neonSigned(v, esize); };
    auto less = [&](uint64_t x, uint64_t y) -> bool {
        return uns ? x < y : neonSigned(x, esize) < neonSigned(y, esize);
    };
    auto pairwise = [&](auto f) {
        int half = total / 2;
        for (int i = 0; i < half; ++i) {
            out[i] = f(a[2 * i], a[2 * i + 1]);
            out[half + i] = f(b[2 * i], b[2 * i + 1]);
        }
    };
    auto float_op = [&](auto f) {
        for (int i = 0; i < total; ++i)
            out[i] = neonBits(f(neonFloat(a[i]), neonFloat(b[i]), neonFloat(old[i])));
    };
    auto float_compare = [&](auto f) {
        for (int i = 0; i < total; ++i)
            out[i] = f(neonFloat(a[i]), neonFloat(b[i])) ? ones : 0;
    };
    auto abs_diff = [&](int64_t d) -> uint64_t {
        return d < 0 ? (0ull - static_cast<uint64_t>(d)) : static_cast<uint64_t>(d);
    };

    switch (instr.same) {
        case Op::HalvingAdd:
            for (int i = 0; i < total; ++i) out[i] = static_cast<uint64_t>((ext(a[i]) + ext(b[i])) >> 1) & m;
            break;
        case Op::RoundingHalvingAdd:
            for (int i = 0; i < total; ++i) out[i] = static_cast<uint64_t>((ext(a[i]) + ext(b[i]) + 1) >> 1) & m;
            break;
        case Op::HalvingSubtract:
            for (int i = 0; i < total; ++i) out[i] = static_cast<uint64_t>((ext(a[i]) - ext(b[i])) >> 1) & m;
            break;
        case Op::SaturatingAdd:
        case Op::SaturatingSubtract:
            for (int i = 0; i < total; ++i)
                out[i] = neonSaturatingAdd(a[i], b[i], esize, uns, instr.same == Op::SaturatingSubtract);
            break;
        case Op::CompareGreater:
            for (int i = 0; i < total; ++i) out[i] = less(b[i], a[i]) ? ones : 0;
            break;
        case Op::CompareGreaterOrEqual:
            for (int i = 0; i < total; ++i) out[i] = !less(a[i], b[i]) ? ones : 0;
            break;
        case Op::ShiftLeft:
        case Op::RoundingShiftLeft:
        case Op::SaturatingShiftLeft:
        case Op::SaturatingRoundingShiftLeft: {
            bool rounding = instr.same == Op::RoundingShiftLeft || instr.same == Op::SaturatingRoundingShiftLeft;
            bool saturating = instr.same == Op::SaturatingShiftLeft || instr.same == Op::SaturatingRoundingShiftLeft;
            for (int i = 0; i < total; ++i)
                out[i] = saturating && rounding
                             ? neonSaturatingRoundingShift(b[i], a[i], esize, uns)
                             : neonShiftByRegister(b[i], a[i], esize, uns, rounding, saturating);
            break;
        }
        case Op::Maximum:
            for (int i = 0; i < total; ++i) out[i] = less(a[i], b[i]) ? b[i] : a[i];
            break;
        case Op::Minimum:
            for (int i = 0; i < total; ++i) out[i] = less(a[i], b[i]) ? a[i] : b[i];
            break;
        case Op::AbsoluteDifference:
        case Op::AbsoluteDifferenceAccumulate:
            for (int i = 0; i < total; ++i) {
                uint64_t difference = abs_diff(ext(a[i]) - ext(b[i])) & m;
                out[i] = instr.same == Op::AbsoluteDifferenceAccumulate ? (old[i] + difference) & m : difference;
            }
            break;
        case Op::Add:
            for (int i = 0; i < total; ++i) out[i] = (a[i] + b[i]) & m;
            break;
        case Op::Subtract:
            for (int i = 0; i < total; ++i) out[i] = (a[i] - b[i]) & m;
            break;
        case Op::Test:
            for (int i = 0; i < total; ++i) out[i] = (a[i] & b[i]) != 0 ? ones : 0;
            break;
        case Op::CompareEqual:
            for (int i = 0; i < total; ++i) out[i] = a[i] == b[i] ? ones : 0;
            break;
        case Op::Multiply:
            for (int i = 0; i < total; ++i) out[i] = (a[i] * b[i]) & m;
            break;
        case Op::MultiplyAccumulate:
            for (int i = 0; i < total; ++i) out[i] = (old[i] + a[i] * b[i]) & m;
            break;
        case Op::MultiplySubtract:
            for (int i = 0; i < total; ++i) out[i] = (old[i] - a[i] * b[i]) & m;
            break;
        case Op::PolynomialMultiply:
            for (int i = 0; i < total; ++i) out[i] = neonPolynomialMultiply(a[i], b[i], esize) & m;
            break;
        case Op::PairwiseMaximum: pairwise([&](uint64_t x, uint64_t y) { return less(x, y) ? y : x; }); break;
        case Op::PairwiseMinimum: pairwise([&](uint64_t x, uint64_t y) { return less(x, y) ? x : y; }); break;
        case Op::PairwiseAdd:     pairwise([&](uint64_t x, uint64_t y) { return (x + y) & m; }); break;
        case Op::SaturatingDoublingMultiplyHigh:
        case Op::SaturatingRoundingDoublingMultiplyHigh:
            for (int i = 0; i < total; ++i)
                out[i] = neonDoublingMultiplyHigh(a[i], b[i], esize,
                                                  instr.same == Op::SaturatingRoundingDoublingMultiplyHigh);
            break;
        case Op::And:                 for (int i = 0; i < total; ++i) out[i] = a[i] & b[i]; break;
        case Op::BitClear:            for (int i = 0; i < total; ++i) out[i] = a[i] & ~b[i]; break;
        case Op::Or:                  for (int i = 0; i < total; ++i) out[i] = a[i] | b[i]; break;
        case Op::OrNot:               for (int i = 0; i < total; ++i) out[i] = a[i] | ~b[i]; break;
        case Op::ExclusiveOr:         for (int i = 0; i < total; ++i) out[i] = a[i] ^ b[i]; break;
        case Op::BitwiseSelect:       for (int i = 0; i < total; ++i) out[i] = (old[i] & a[i]) | (~old[i] & b[i]); break;
        case Op::BitwiseInsertIfTrue: for (int i = 0; i < total; ++i) out[i] = (a[i] & b[i]) | (old[i] & ~b[i]); break;
        case Op::BitwiseInsertIfFalse:for (int i = 0; i < total; ++i) out[i] = (old[i] & b[i]) | (a[i] & ~b[i]); break;
        case Op::FloatAdd:            float_op([](float x, float y, float) { return x + y; }); break;
        case Op::FloatSubtract:       float_op([](float x, float y, float) { return x - y; }); break;
        case Op::FloatAbsoluteDifference:
            float_op([](float x, float y, float) { return std::fabs(x - y); }); break;
        case Op::FloatMultiply:       float_op([](float x, float y, float) { return x * y; }); break;
        case Op::FloatMultiplyAccumulate:
            float_op([&](float x, float y, float acc) { return acc + neonFloat(neonBits(x * y)); }); break;
        case Op::FloatMultiplySubtract:
            float_op([&](float x, float y, float acc) { return acc - neonFloat(neonBits(x * y)); }); break;
        case Op::FloatPairwiseAdd:
            pairwise([&](uint64_t x, uint64_t y) { return neonBits(neonFloat(x) + neonFloat(y)); }); break;
        case Op::FloatCompareEqual:            float_compare([](float x, float y) { return x == y; }); break;
        case Op::FloatCompareGreaterOrEqual:   float_compare([](float x, float y) { return x >= y; }); break;
        case Op::FloatCompareGreater:          float_compare([](float x, float y) { return x > y; }); break;
        case Op::FloatAbsoluteCompareGreaterOrEqual:
            float_compare([](float x, float y) { return std::fabs(x) >= std::fabs(y); }); break;
        case Op::FloatAbsoluteCompareGreater:
            float_compare([](float x, float y) { return std::fabs(x) > std::fabs(y); }); break;
        case Op::FloatMaximum:
            float_op([&](float x, float y, float) { return neonFloatMaxMin(x, y, true); }); break;
        case Op::FloatMinimum:
            float_op([&](float x, float y, float) { return neonFloatMaxMin(x, y, false); }); break;
        case Op::FloatPairwiseMaximum:
            pairwise([&](uint64_t x, uint64_t y) { return neonBits(neonFloatMaxMin(neonFloat(x), neonFloat(y), true)); }); break;
        case Op::FloatPairwiseMinimum:
            pairwise([&](uint64_t x, uint64_t y) { return neonBits(neonFloatMaxMin(neonFloat(x), neonFloat(y), false)); }); break;
        case Op::FloatReciprocalStep:
            float_op([&](float x, float y, float) {
                if ((std::isinf(x) && y == 0.0f) || (x == 0.0f && std::isinf(y))) return 2.0f;
                return 2.0f - neonFloat(neonBits(x * y));
            });
            break;
        case Op::FloatReciprocalSquareRootStep:
            float_op([&](float x, float y, float) {
                if ((std::isinf(x) && y == 0.0f) || (x == 0.0f && std::isinf(y))) return 1.5f;
                return (3.0f - neonFloat(neonBits(x * y))) / 2.0f;
            });
            break;
    }
    neonSetElements(instr.d, out, total, esize);
}

void ARMv7CPU::executeNEONLong(const NEONInstruction& instr) {
    using Op = NEONInstruction::LongOp;
    int esize = instr.esize, wide = 2 * esize;
    uint64_t a[32], b[32], old[32], out[32] = {};
    neonElements(instr.n, 1, esize, a);
    neonElements(instr.m, 1, esize, b);
    neonElements(instr.d, 2, wide, old);
    uint64_t m = neonMask(wide);
    bool uns = instr.unsigned_op;
    int total = 64 / esize;
    auto ext = [&](uint64_t v) -> int64_t { return uns ? static_cast<int64_t>(v) : neonSigned(v, esize); };
    for (int i = 0; i < total; ++i) {
        int64_t x = ext(a[i]), y = ext(b[i]);
        switch (instr.lon) {
            case Op::Add: out[i] = static_cast<uint64_t>(x + y) & m; break;
            case Op::Subtract: out[i] = static_cast<uint64_t>(x - y) & m; break;
            case Op::AbsoluteDifference: {
                int64_t d = x - y;
                out[i] = (d < 0 ? (0ull - static_cast<uint64_t>(d)) : static_cast<uint64_t>(d)) & m;
                break;
            }
            case Op::AbsoluteDifferenceAccumulate: {
                int64_t d = x - y;
                uint64_t mag = d < 0 ? (0ull - static_cast<uint64_t>(d)) : static_cast<uint64_t>(d);
                out[i] = (old[i] + mag) & m;
                break;
            }
            case Op::Multiply: out[i] = static_cast<uint64_t>(x * y) & m; break;
            case Op::MultiplyAccumulate: out[i] = (old[i] + static_cast<uint64_t>(x * y)) & m; break;
            case Op::MultiplySubtract: out[i] = (old[i] - static_cast<uint64_t>(x * y)) & m; break;
            case Op::PolynomialMultiply: out[i] = neonPolynomialMultiply(a[i], b[i], esize) & m; break;
            case Op::SaturatingDoublingMultiply:
                out[i] = neonSaturatingDoubledProduct(x, y, wide);
                break;
            case Op::SaturatingDoublingMultiplyAccumulate:
                out[i] = neonSaturatingAdd(old[i], neonSaturatingDoubledProduct(x, y, wide), wide, false, false);
                break;
            case Op::SaturatingDoublingMultiplySubtract:
                out[i] = neonSaturatingAdd(old[i], neonSaturatingDoubledProduct(x, y, wide), wide, false, true);
                break;
        }
    }
    neonSetElements(instr.d, out, total, wide);
}

void ARMv7CPU::executeNEONWide(const NEONInstruction& instr) {
    int esize = instr.esize, wide = 2 * esize;
    uint64_t a[32], b[32], out[32] = {};
    neonElements(instr.n, 2, wide, a);
    neonElements(instr.m, 1, esize, b);
    uint64_t m = neonMask(wide);
    int total = 64 / esize;
    for (int i = 0; i < total; ++i) {
        uint64_t y = static_cast<uint64_t>(instr.unsigned_op ? static_cast<int64_t>(b[i])
                                                             : neonSigned(b[i], esize));
        out[i] = (instr.wide == NEONInstruction::WideOp::Add ? a[i] + y : a[i] - y) & m;
    }
    neonSetElements(instr.d, out, total, wide);
}

void ARMv7CPU::executeNEONNarrowHigh(const NEONInstruction& instr) {
    using Op = NEONInstruction::NarrowHighOp;
    int esize = instr.esize, wide = 2 * esize;
    uint64_t a[32], b[32], out[32] = {};
    neonElements(instr.n, 2, wide, a);
    neonElements(instr.m, 2, wide, b);
    uint64_t round = (instr.narrow == Op::RoundingAdd || instr.narrow == Op::RoundingSubtract)
                         ? (1ull << (esize - 1)) : 0;
    int total = 2 * 64 / wide;
    for (int i = 0; i < total; ++i) {
        uint64_t result = (instr.narrow == Op::Add || instr.narrow == Op::RoundingAdd)
                              ? a[i] + b[i] : a[i] - b[i];
        out[i] = ((result + round) & neonMask(wide)) >> esize;
    }
    neonSetElements(instr.d, out, total, esize);
}

void ARMv7CPU::executeNEONByScalar(const NEONInstruction& instr) {
    using Op = NEONInstruction::ByScalarOp;
    int esize = instr.esize;
    uint64_t scalar[32];
    neonElements(instr.m, 1, esize, scalar);
    uint64_t s = scalar[instr.index];
    bool long_form = false;
    switch (instr.by_scalar) {
        case Op::MultiplyAccumulateLong: case Op::MultiplySubtractLong: case Op::MultiplyLong:
        case Op::SaturatingDoublingMultiplyAccumulateLong:
        case Op::SaturatingDoublingMultiplySubtractLong: case Op::SaturatingDoublingMultiplyLong:
            long_form = true;
            break;
        default: break;
    }
    if (!long_form) {
        int regs = instr.is_quad ? 2 : 1;
        int total = regs * 64 / esize;
        uint64_t a[32], old[32], out[32] = {};
        neonElements(instr.n, regs, esize, a);
        neonElements(instr.d, regs, esize, old);
        uint64_t m = neonMask(esize);
        float sf = neonFloat(s);
        for (int i = 0; i < total; ++i) {
            switch (instr.by_scalar) {
                case Op::Multiply: out[i] = (a[i] * s) & m; break;
                case Op::MultiplyAccumulate: out[i] = (old[i] + a[i] * s) & m; break;
                case Op::MultiplySubtract: out[i] = (old[i] - a[i] * s) & m; break;
                case Op::FloatMultiply:
                    out[i] = neonBits(neonFloat(a[i]) * sf); break;
                case Op::FloatMultiplyAccumulate:
                    out[i] = neonBits(neonFloat(old[i]) + neonFloat(neonBits(neonFloat(a[i]) * sf))); break;
                case Op::FloatMultiplySubtract:
                    out[i] = neonBits(neonFloat(old[i]) - neonFloat(neonBits(neonFloat(a[i]) * sf))); break;
                default:
                    out[i] = neonDoublingMultiplyHigh(a[i], s, esize,
                             instr.by_scalar == Op::SaturatingRoundingDoublingMultiplyHigh);
                    break;
            }
        }
        neonSetElements(instr.d, out, total, esize);
        return;
    }
    int wide = 2 * esize;
    uint64_t a[32], old[32], out[32] = {};
    neonElements(instr.n, 1, esize, a);
    neonElements(instr.d, 2, wide, old);
    uint64_t wm = neonMask(wide);
    int total = 64 / esize;
    auto ext = [&](uint64_t v) -> int64_t { return instr.unsigned_op ? static_cast<int64_t>(v) : neonSigned(v, esize); };
    int64_t y = ext(s);
    for (int i = 0; i < total; ++i) {
        int64_t product = ext(a[i]) * y;
        switch (instr.by_scalar) {
            case Op::MultiplyLong: out[i] = static_cast<uint64_t>(product) & wm; break;
            case Op::MultiplyAccumulateLong: out[i] = (old[i] + static_cast<uint64_t>(product)) & wm; break;
            case Op::MultiplySubtractLong: out[i] = (old[i] - static_cast<uint64_t>(product)) & wm; break;
            case Op::SaturatingDoublingMultiplyLong:
                out[i] = neonSaturatingDoubledProduct(ext(a[i]), y, wide); break;
            case Op::SaturatingDoublingMultiplyAccumulateLong:
                out[i] = neonSaturatingAdd(old[i], neonSaturatingDoubledProduct(ext(a[i]), y, wide), wide, false, false);
                break;
            default:
                out[i] = neonSaturatingAdd(old[i], neonSaturatingDoubledProduct(ext(a[i]), y, wide), wide, false, true);
                break;
        }
    }
    neonSetElements(instr.d, out, total, wide);
}

void ARMv7CPU::executeNEONShift(const NEONInstruction& instr) {
    using Op = NEONInstruction::ShiftOp;
    int esize = instr.esize;
    bool uns = instr.unsigned_op;
    int amount = instr.index;
    switch (instr.shift) {
        case Op::ShiftRightNarrow: case Op::RoundingShiftRightNarrow:
        case Op::SaturatingShiftRightNarrow: case Op::SaturatingRoundingShiftRightNarrow:
        case Op::SaturatingShiftRightUnsignedNarrow: case Op::SaturatingRoundingShiftRightUnsignedNarrow: {
            int wide = 2 * esize;
            uint64_t source[32], out[32] = {};
            neonElements(instr.m, 2, wide, source);
            int total = 2 * 64 / wide;
            bool rounding = instr.shift == Op::RoundingShiftRightNarrow ||
                            instr.shift == Op::SaturatingRoundingShiftRightNarrow ||
                            instr.shift == Op::SaturatingRoundingShiftRightUnsignedNarrow;
            bool signed_input = instr.shift == Op::SaturatingShiftRightUnsignedNarrow ||
                                instr.shift == Op::SaturatingRoundingShiftRightUnsignedNarrow || !uns;
            for (int i = 0; i < total; ++i) {
                int64_t value;
                if (signed_input) {
                    int64_t x = neonSigned(source[i], wide);
                    value = rounding ? ((x >> (amount - 1)) + 1) >> 1 : (x >> amount);
                } else {
                    uint64_t x = source[i];
                    value = static_cast<int64_t>(rounding ? ((x >> (amount - 1)) + 1) >> 1
                                                          : (x >> amount));
                }
                switch (instr.shift) {
                    case Op::ShiftRightNarrow: case Op::RoundingShiftRightNarrow:
                        out[i] = static_cast<uint64_t>(value) & neonMask(esize); break;
                    case Op::SaturatingShiftRightUnsignedNarrow:
                    case Op::SaturatingRoundingShiftRightUnsignedNarrow:
                        out[i] = neonSaturate(value, esize, true); break;
                    default:
                        out[i] = neonSaturate(value, esize, uns); break;
                }
            }
            neonSetElements(instr.d, out, total, esize);
            return;
        }
        case Op::ShiftLeftLong: {
            int wide = 2 * esize;
            uint64_t source[32], out[32] = {};
            neonElements(instr.m, 1, esize, source);
            int total = 64 / esize;
            for (int i = 0; i < total; ++i) {
                uint64_t extended = uns ? source[i] : static_cast<uint64_t>(neonSigned(source[i], esize));
                out[i] = (extended << amount) & neonMask(wide);
            }
            neonSetElements(instr.d, out, total, wide);
            return;
        }
        default: break;
    }
    int regs = instr.is_quad ? 2 : 1;
    int total = regs * 64 / esize;
    uint64_t source[32], old[32], out[32] = {};
    neonElements(instr.m, regs, esize, source);
    neonElements(instr.d, regs, esize, old);
    uint64_t m = neonMask(esize);
    for (int i = 0; i < total; ++i) {
        uint64_t x = source[i];
        switch (instr.shift) {
            case Op::ShiftRight: case Op::ShiftRightAccumulate:
            case Op::RoundingShiftRight: case Op::RoundingShiftRightAccumulate: {
                bool rounding = instr.shift == Op::RoundingShiftRight ||
                                instr.shift == Op::RoundingShiftRightAccumulate;
                uint64_t shifted = neonShiftByRegister(x, static_cast<uint64_t>(static_cast<int64_t>(-amount)),
                                                       esize, uns, rounding, false);
                bool accumulate = instr.shift == Op::ShiftRightAccumulate ||
                                  instr.shift == Op::RoundingShiftRightAccumulate;
                out[i] = accumulate ? (old[i] + shifted) & m : shifted;
                break;
            }
            case Op::ShiftRightInsert: {
                uint64_t insert_mask = amount >= esize ? 0 : (m >> amount);
                out[i] = (old[i] & ~insert_mask & m) | (amount >= esize ? 0 : (x >> amount));
                break;
            }
            case Op::ShiftLeft:
                out[i] = amount >= esize ? 0 : (x << amount) & m;
                break;
            case Op::ShiftLeftInsert: {
                uint64_t insert_mask = (m << amount) & m;
                out[i] = (old[i] & ~insert_mask & m) | ((x << amount) & m);
                break;
            }
            case Op::SaturatingShiftLeft:
                out[i] = neonShiftByRegister(x, static_cast<uint64_t>(amount), esize, uns, false, true);
                break;
            case Op::SaturatingShiftLeftUnsigned: {
                int64_t value = neonSigned(x, esize);
                if (value < 0) { noteNeonSaturation(); out[i] = 0; }
                else out[i] = neonShiftByRegister(static_cast<uint64_t>(value), static_cast<uint64_t>(amount),
                                                  esize, true, false, true);
                break;
            }
            default: break;
        }
    }
    neonSetElements(instr.d, out, total, esize);
}

void ARMv7CPU::executeNEONMisc(const NEONInstruction& instr) {
    using Op = NEONInstruction::MiscOp;
    int esize = instr.esize;
    int regs = instr.is_quad ? 2 : 1;
    uint64_t m = neonMask(esize);
    bool uns = instr.unsigned_op;
    switch (instr.misc) {
        case Op::Swap:
            for (int r = 0; r < regs; ++r) {
                uint64_t t = registers.d((instr.d + r) & 31);
                registers.set_d((instr.d + r) & 31, registers.d((instr.m + r) & 31));
                registers.set_d((instr.m + r) & 31, t);
            }
            return;
        case Op::Transpose: {
            uint64_t x[32], y[32];
            neonElements(instr.d, regs, esize, x);
            neonElements(instr.m, regs, esize, y);
            int total = regs * 64 / esize;
            for (int e = 0; e < total; e += 2) {
                uint64_t t = x[e + 1]; x[e + 1] = y[e]; y[e] = t;
            }
            neonSetElements(instr.d, x, total, esize);
            neonSetElements(instr.m, y, total, esize);
            return;
        }
        case Op::Unzip: case Op::Zip: {
            uint64_t x[32], y[32], nx[32], ny[32];
            neonElements(instr.d, regs, esize, x);
            neonElements(instr.m, regs, esize, y);
            int total = regs * 64 / esize;
            auto joined = [&](int i) -> uint64_t { return i < total ? x[i] : y[i - total]; };
            if (instr.misc == Op::Unzip) {
                for (int e = 0; e < total; ++e) { nx[e] = joined(2 * e); ny[e] = joined(2 * e + 1); }
            } else {
                for (int e = 0; e < total; ++e) {
                    int pair = e * 2;
                    if (pair < total) { nx[pair] = x[e]; nx[pair + 1] = y[e]; }
                    else { ny[pair - total] = x[e]; ny[pair - total + 1] = y[e]; }
                }
            }
            neonSetElements(instr.d, nx, total, esize);
            neonSetElements(instr.m, ny, total, esize);
            return;
        }
        case Op::MoveNarrow: case Op::SaturatingMoveNarrow: case Op::SaturatingMoveUnsignedNarrow: {
            int wide = 2 * esize;
            uint64_t source[32], out[32] = {};
            neonElements(instr.m, 2, wide, source);
            int total = 2 * 64 / wide;
            for (int i = 0; i < total; ++i) {
                uint64_t value = source[i];
                if (instr.misc == Op::MoveNarrow) out[i] = value & m;
                else if (instr.misc == Op::SaturatingMoveUnsignedNarrow)
                    out[i] = neonSaturate(neonSigned(value, wide), esize, true);
                else if (!uns) out[i] = neonSaturate(neonSigned(value, wide), esize, false);
                else if (value > m) { noteNeonSaturation(); out[i] = m; }
                else out[i] = value;
            }
            neonSetElements(instr.d, out, total, esize);
            return;
        }
        case Op::ShiftLeftLongByElementSize: {
            int wide = 2 * esize;
            uint64_t source[32], out[32] = {};
            neonElements(instr.m, 1, esize, source);
            int total = 64 / esize;
            for (int i = 0; i < total; ++i) out[i] = (source[i] << esize) & neonMask(wide);
            neonSetElements(instr.d, out, total, wide);
            return;
        }
        case Op::PairwiseAddLong: case Op::PairwiseAddAccumulateLong: {
            int wide = 2 * esize;
            uint64_t source[32], out[32] = {};
            neonElements(instr.m, regs, esize, source);
            neonElements(instr.d, regs, wide, out);
            int total = regs * 64 / wide;
            for (int i = 0; i < total; ++i) {
                int64_t x = uns ? static_cast<int64_t>(source[2 * i]) : neonSigned(source[2 * i], esize);
                int64_t y = uns ? static_cast<int64_t>(source[2 * i + 1]) : neonSigned(source[2 * i + 1], esize);
                uint64_t sum = static_cast<uint64_t>(x + y);
                out[i] = (instr.misc == Op::PairwiseAddAccumulateLong ? out[i] + sum : sum) & neonMask(wide);
            }
            neonSetElements(instr.d, out, total, wide);
            return;
        }
        default: break;
    }

    uint64_t source[32], out[32] = {};
    neonElements(instr.m, regs, esize, source);
    int total = regs * 64 / esize;
    auto count_zeros = [](uint64_t v) -> int { int n = 0; while (v != 0) { v >>= 1; ++n; } return 64 - n; };
    auto count_ones = [](uint64_t v) -> int { int n = 0; while (v != 0) { n += v & 1; v >>= 1; } return n; };
    for (int i = 0; i < total; ++i) {
        uint64_t x = source[i];
        int64_t s = neonSigned(x, esize);
        float f = neonFloat(x);
        switch (instr.misc) {
            case Op::Reverse64: case Op::Reverse32: case Op::Reverse16: {
                int group = instr.misc == Op::Reverse64 ? 64 : instr.misc == Op::Reverse32 ? 32 : 16;
                int per_group = group / esize;
                int group_start = (i / per_group) * per_group;
                out[i] = source[group_start + per_group - 1 - (i - group_start)];
                break;
            }
            case Op::CountLeadingSignBits: {
                uint64_t shifted = x << (64 - esize);
                uint64_t value = static_cast<int64_t>(shifted) >= 0 ? shifted : ~shifted;
                out[i] = static_cast<uint64_t>(std::min(count_zeros(value), esize) - 1);
                break;
            }
            case Op::CountLeadingZeros:
                out[i] = x == 0 ? static_cast<uint64_t>(esize)
                                : static_cast<uint64_t>(count_zeros(x) - (64 - esize));
                break;
            case Op::CountOnes: out[i] = static_cast<uint64_t>(count_ones(x)); break;
            case Op::Not: out[i] = ~x & m; break;
            case Op::SaturatingAbsolute: {
                uint64_t magnitude = s < 0 ? (0ull - static_cast<uint64_t>(s)) : static_cast<uint64_t>(s);
                out[i] = neonSaturate(static_cast<int64_t>(magnitude), esize, false);
                break;
            }
            case Op::SaturatingNegate:
                out[i] = neonSaturate(-s, esize, false); break;
            case Op::CompareGreaterThanZero:
                out[i] = (instr.flag ? f > 0.0f : s > 0) ? m : 0; break;
            case Op::CompareGreaterOrEqualZero:
                out[i] = (instr.flag ? f >= 0.0f : s >= 0) ? m : 0; break;
            case Op::CompareEqualZero:
                out[i] = (instr.flag ? f == 0.0f : s == 0) ? m : 0; break;
            case Op::CompareLessOrEqualZero:
                out[i] = (instr.flag ? f <= 0.0f : s <= 0) ? m : 0; break;
            case Op::CompareLessThanZero:
                out[i] = (instr.flag ? f < 0.0f : s < 0) ? m : 0; break;
            case Op::Absolute:
                out[i] = instr.flag ? (x & 0x7FFFFFFFull)
                                    : ((s < 0 ? (0ull - static_cast<uint64_t>(s)) : static_cast<uint64_t>(s)) & m);
                break;
            case Op::Negate:
                out[i] = instr.flag ? (x ^ 0x80000000ull) : (static_cast<uint64_t>(0ull - static_cast<uint64_t>(s)) & m);
                break;
            case Op::ReciprocalEstimate:
                if (instr.flag) out[i] = floatReciprocalEstimate(x);
                else if ((x & 0x80000000ull) == 0) out[i] = 0xFFFFFFFFull;
                else {
                    double estimate = recipEstimate(static_cast<double>(x >> 23) / 512.0);
                    uint64_t scaled = static_cast<uint64_t>(estimate * 256.0);
                    if (scaled > 0xFFFFFFFFull) scaled = 0xFFFFFFFFull;
                    out[i] = (scaled << 23) & 0xFFFFFFFFull;
                }
                break;
            case Op::ReciprocalSquareRootEstimate:
                if (instr.flag) out[i] = floatReciprocalSquareRootEstimate(x);
                else if ((x & 0xC0000000ull) == 0) out[i] = 0xFFFFFFFFull;
                else {
                    double estimate = recipSqrtEstimate(static_cast<double>(x >> 23) / 512.0);
                    uint64_t scaled = static_cast<uint64_t>(estimate * 256.0);
                    if (scaled > 0xFFFFFFFFull) scaled = 0xFFFFFFFFull;
                    out[i] = (scaled << 23) & 0xFFFFFFFFull;
                }
                break;
            case Op::ConvertToFloat:
                out[i] = neonBits(uns ? static_cast<float>(static_cast<uint32_t>(x))
                                      : static_cast<float>(static_cast<int32_t>(x)));
                break;
            case Op::ConvertFromFloat:
                if (std::isnan(f)) out[i] = 0;
                else if (uns) {
                    if (f <= 0.0f) out[i] = 0;
                    else if (f >= 4294967296.0f) out[i] = 0xFFFFFFFFull;
                    else out[i] = static_cast<uint64_t>(static_cast<uint32_t>(f));
                } else {
                    if (f >= 2147483648.0f) out[i] = 0x7FFFFFFFull;
                    else if (f < -2147483648.0f) out[i] = 0x80000000ull;
                    else out[i] = static_cast<uint64_t>(static_cast<uint32_t>(static_cast<int32_t>(f)));
                }
                break;
            default: break;
        }
    }
    neonSetElements(instr.d, out, total, esize);
}

void ARMv7CPU::executeNEONTableLookup(const NEONInstruction& instr) {
    int length = instr.index;
    uint64_t table[32], indices[32], old[32], out[32] = {};
    neonElements(instr.n, length, 8, table);
    neonElements(instr.m, 1, 8, indices);
    neonElements(instr.d, 1, 8, old);
    for (int i = 0; i < 8; ++i) {
        int index = static_cast<int>(indices[i]);
        out[i] = index < length * 8 ? table[index] : (instr.flag ? old[i] : 0);
    }
    neonSetElements(instr.d, out, 8, 8);
}

void ARMv7CPU::executeNEONStructureLoadStore(const NEONStructureLoadStoreInstruction& instr) {
    using Form = NEONStructureLoadStoreInstruction::Form;
    uint32_t base = registers[instr.rn];
    int ebytes = instr.esize / 8;
    uint32_t address = base;
    int transferred = 0;

    auto load_element = [&](uint32_t at) -> uint64_t {
        uint64_t value = 0;
        for (int byte = 0; byte < ebytes; ++byte)
            value |= static_cast<uint64_t>(readData(at + static_cast<uint32_t>(byte), 1))
                     << (byte * 8);
        return value;
    };
    auto store_element = [&](uint64_t value, uint32_t at) {
        for (int byte = 0; byte < ebytes; ++byte)
            writeData(static_cast<uint8_t>(value >> (byte * 8)), at + static_cast<uint32_t>(byte), 1);
    };
    auto mask = neonMask(instr.esize);
    auto set_lane = [&](int reg, int lane, uint64_t value) {
        uint64_t shift = static_cast<uint64_t>(lane * instr.esize);
        uint64_t lane_mask = mask << shift;
        int index = reg & 31;
        registers.set_d(index, (registers.d(index) & ~lane_mask) | ((value << static_cast<unsigned>(shift)) & lane_mask));
    };
    auto lane = [&](int reg, int lane_index) -> uint64_t {
        return (registers.d(reg & 31) >> (lane_index * instr.esize)) & mask;
    };

    try {
        switch (instr.form) {
            case Form::Multiple: {
                int lanes = 64 / instr.esize;
                for (int r = 0; r < instr.form_registers; ++r) {
                    for (int e = 0; e < lanes; ++e) {
                        for (int k = 0; k < instr.elements; ++k) {
                            int reg = instr.d + r + k * instr.spacing;
                            if (instr.is_load) set_lane(reg, e, load_element(address));
                            else store_element(lane(reg, e), address);
                            address += static_cast<uint32_t>(ebytes);
                            transferred += ebytes;
                        }
                    }
                }
                break;
            }
            case Form::SingleLane:
                for (int k = 0; k < instr.elements; ++k) {
                    int reg = instr.d + k * instr.spacing;
                    if (instr.is_load) set_lane(reg, instr.lane_index, load_element(address));
                    else store_element(lane(reg, instr.lane_index), address);
                    address += static_cast<uint32_t>(ebytes);
                    transferred += ebytes;
                }
                break;
            case Form::AllLanes:
                for (int k = 0; k < instr.elements; ++k) {
                    uint64_t value = load_element(address);
                    uint64_t replicated = 0;
                    int lanes = 64 / instr.esize;
                    for (int e = 0; e < lanes; ++e) replicated |= value << (e * instr.esize);
                    for (int r = 0; r < instr.form_registers; ++r)
                        registers.set_d((instr.d + k * instr.spacing + r) & 31, replicated);
                    address += static_cast<uint32_t>(ebytes);
                    transferred += ebytes;
                }
                break;
        }
    } catch (const MemoryAccessError& error) {
        if (!raiseDataAbort(error, address))
            lastError = CPUError{ CPUError::Kind::MemoryFault, 0, address, error, "" };
        return;
    } catch (...) {
        lastError = CPUError{ CPUError::Kind::MemoryFault, 0, address,
                              MemoryAccessError(MemoryAccessError::Kind::UnmappedAddress, address), "" };
        return;
    }
    if (instr.rm == 15) return;
    if (instr.rm == 13) registers[instr.rn] = base + static_cast<uint32_t>(transferred);
    else registers[instr.rn] = base + operandValue(instr.rm);
}

//=============================================================================
// ARMv6 media / DSP instructions
//=============================================================================

namespace {

std::pair<int64_t, bool> media_saturated(int64_t value, int bits, bool signed_op) {
    if (signed_op) {
        int64_t maximum = (int64_t(1) << (bits - 1)) - 1;
        int64_t minimum = -(int64_t(1) << (bits - 1));
        if (value > maximum) return { maximum, true };
        if (value < minimum) return { minimum, true };
        return { value, false };
    }
    int64_t maximum = bits == 0 ? 0 : ((int64_t(1) << bits) - 1);
    if (value > maximum) return { maximum, true };
    if (value < 0) return { 0, true };
    return { value, false };
}

inline uint64_t wrapping_add64(uint64_t a, uint64_t b) { return a + b; }
inline uint64_t wrapping_sub64(uint64_t a, uint64_t b) { return a - b; }
inline int64_t as_i64(uint64_t v) { return static_cast<int64_t>(v); }

} // namespace

void ARMv7CPU::executeMedia(const MediaInstruction& instr) {
    const uint32_t ge_shift = 16;
    uint32_t n = operandValue(instr.n);
    uint32_t m = operandValue(instr.m);
    uint32_t result = 0;
    using Op = MediaInstruction::Operation;

    switch (instr.operation) {
        case Op::Parallel:
            result = mediaParallel(instr.parallel_op, instr.parallel_kind, n, m);
            break;
        case Op::Extend: {
            uint32_t rotated = instr.rotation == 0
                                   ? m : ((m >> instr.rotation) | (m << (32 - instr.rotation)));
            uint32_t base = instr.accumulate ? n : 0;
            switch (instr.extend_kind) {
                case MediaInstruction::ExtendKind::SignedByte:
                    result = base + static_cast<uint32_t>(static_cast<int32_t>(static_cast<int8_t>(rotated)));
                    break;
                case MediaInstruction::ExtendKind::SignedHalfword:
                    result = base + static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(rotated)));
                    break;
                case MediaInstruction::ExtendKind::UnsignedByte:
                    result = base + (rotated & 0xFFu); break;
                case MediaInstruction::ExtendKind::UnsignedHalfword:
                    result = base + (rotated & 0xFFFFu); break;
                case MediaInstruction::ExtendKind::SignedBytePair:
                case MediaInstruction::ExtendKind::UnsignedBytePair: {
                    bool signed_half = instr.extend_kind == MediaInstruction::ExtendKind::SignedBytePair;
                    auto half = [&](uint32_t byte) -> uint32_t {
                        return signed_half ? static_cast<uint32_t>(static_cast<uint16_t>(
                                                 static_cast<int16_t>(static_cast<int8_t>(byte))))
                                           : byte & 0xFFu;
                    };
                    uint32_t low = ((base & 0xFFFFu) + half(rotated)) & 0xFFFFu;
                    uint32_t high = ((base >> 16) + half(rotated >> 16)) & 0xFFFFu;
                    result = (high << 16) | low;
                    break;
                }
            }
            break;
        }
        case Op::PackHalfword:
            if (instr.top) {
                uint32_t shifted = instr.shift >= 32 ? static_cast<uint32_t>(static_cast<int32_t>(m) >> 31)
                                                     : static_cast<uint32_t>(static_cast<int32_t>(m) >> instr.shift);
                result = (n & 0xFFFF0000u) | (shifted & 0xFFFFu);
            } else {
                result = (n & 0xFFFFu) | ((m << instr.shift) & 0xFFFF0000u);
            }
            break;
        case Op::Saturate: {
            int32_t shifted = instr.arithmetic_right
                                  ? (static_cast<int32_t>(n) >> std::min(instr.shift, 31))
                                  : static_cast<int32_t>(n << instr.shift);
            auto saturated = media_saturated(shifted, instr.bits, instr.signed_op);
            if (saturated.second) cpsr.set_raw_value(cpsr.raw_value() | (1u << 27));
            result = static_cast<uint32_t>(saturated.first);
            break;
        }
        case Op::Saturate16: {
            bool clamped = false;
            auto half = [&](uint32_t h) -> uint32_t {
                auto saturated = media_saturated(static_cast<int16_t>(h), instr.bits, instr.signed_op);
                clamped = clamped || saturated.second;
                return static_cast<uint32_t>(saturated.first) & 0xFFFFu;
            };
            result = (half(n >> 16) << 16) | half(n);
            if (clamped) cpsr.set_raw_value(cpsr.raw_value() | (1u << 27));
            break;
        }
        case Op::Select: {
            uint32_t ge = (cpsr.raw_value() >> ge_shift) & 0xFu;
            for (int byte = 0; byte < 4; ++byte) {
                uint32_t source = (ge & (1u << byte)) != 0 ? n : m;
                result |= source & (0xFFu << (byte * 8));
            }
            break;
        }
        case Op::Reverse16:
            result = ((n & 0x00FF00FFu) << 8) | ((n & 0xFF00FF00u) >> 8);
            break;
        case Op::ReverseSignedHalfword:
            result = static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(
                static_cast<uint16_t>(((n & 0xFFu) << 8) | ((n >> 8) & 0xFFu)))));
            break;
        case Op::ReverseBits: {
            uint32_t value = n;
            for (int i = 0; i < 32; ++i) { result = (result << 1) | (value & 1u); value >>= 1; }
            break;
        }
        case Op::DualMultiply: {
            uint32_t operand_m = instr.exchange ? ((m >> 16) | (m << 16)) : m;
            int64_t low = static_cast<int64_t>(static_cast<int16_t>(n)) *
                          static_cast<int64_t>(static_cast<int16_t>(operand_m));
            int64_t high = static_cast<int64_t>(static_cast<int16_t>(n >> 16)) *
                           static_cast<int64_t>(static_cast<int16_t>(operand_m >> 16));
            int64_t combined = instr.subtract ? low - high : low + high;
            if (instr.long_op) {
                uint64_t accumulator = (static_cast<uint64_t>(registers[instr.d]) << 32) |
                                        static_cast<uint64_t>(registers[instr.a]);
                uint64_t sum = as_i64(accumulator) + static_cast<uint64_t>(combined);
                registers[instr.a] = static_cast<uint32_t>(sum);
                registers[instr.d] = static_cast<uint32_t>(sum >> 32);
                return;
            }
            int64_t total = instr.a == 15 ? combined
                                          : combined + static_cast<int64_t>(static_cast<int32_t>(registers[instr.a]));
            if (total != static_cast<int64_t>(static_cast<int32_t>(total)))
                cpsr.set_raw_value(cpsr.raw_value() | (1u << 27));
            result = static_cast<uint32_t>(total);
            break;
        }
        case Op::MostSignificantMultiply: {
            int64_t product = static_cast<int64_t>(static_cast<int32_t>(n)) *
                              static_cast<int64_t>(static_cast<int32_t>(m));
            uint64_t value;
            if (instr.a == 15) value = static_cast<uint64_t>(product);
            else {
                uint64_t accumulator = static_cast<uint64_t>(static_cast<int64_t>(static_cast<int32_t>(registers[instr.a]))) << 32;
                value = instr.subtract ? wrapping_sub64(accumulator, static_cast<uint64_t>(product))
                                       : wrapping_add64(accumulator, static_cast<uint64_t>(product));
            }
            if (instr.round) value = wrapping_add64(value, 0x80000000ull);
            result = static_cast<uint32_t>(value >> 32);
            break;
        }
        case Op::SumOfAbsoluteDifferences: {
            uint32_t sum = instr.a == 15 ? 0 : registers[instr.a];
            for (int byte = 0; byte < 4; ++byte) {
                int x = static_cast<int>((n >> (byte * 8)) & 0xFFu);
                int y = static_cast<int>((m >> (byte * 8)) & 0xFFu);
                sum += static_cast<uint32_t>(std::abs(x - y));
            }
            result = sum;
            break;
        }
        case Op::HalfwordMultiply: {
            int64_t y = static_cast<int64_t>(static_cast<int16_t>(
                instr.m_top ? static_cast<uint16_t>(m >> 16) : static_cast<uint16_t>(m)));
            if (instr.wide) {
                int64_t product = (static_cast<int64_t>(static_cast<int32_t>(n)) * y) >> 16;
                int64_t total = instr.a == 15 ? product
                                              : product + static_cast<int64_t>(static_cast<int32_t>(registers[instr.a]));
                if (total != static_cast<int64_t>(static_cast<int32_t>(total)))
                    cpsr.set_raw_value(cpsr.raw_value() | (1u << 27));
                result = static_cast<uint32_t>(total);
            } else {
                int64_t x = static_cast<int64_t>(static_cast<int16_t>(
                    instr.n_top ? static_cast<uint16_t>(n >> 16) : static_cast<uint16_t>(n)));
                int64_t product = x * y;
                if (instr.long_op) {
                    uint64_t accumulator = (static_cast<uint64_t>(registers[instr.d]) << 32) |
                                           static_cast<uint64_t>(registers[instr.a]);
                    uint64_t sum = as_i64(accumulator) + static_cast<uint64_t>(product);
                    registers[instr.a] = static_cast<uint32_t>(sum);
                    registers[instr.d] = static_cast<uint32_t>(sum >> 32);
                    return;
                }
                int64_t total = instr.a == 15 ? product
                                              : product + static_cast<int64_t>(static_cast<int32_t>(registers[instr.a]));
                if (total != static_cast<int64_t>(static_cast<int32_t>(total)))
                    cpsr.set_raw_value(cpsr.raw_value() | (1u << 27));
                result = static_cast<uint32_t>(total);
            }
            break;
        }
        case Op::SaturatingAdd: {
            int64_t operand_n = static_cast<int64_t>(static_cast<int32_t>(n));
            if (instr.doubling) {
                auto doubled = media_saturated(operand_n * 2, 32, true);
                if (doubled.second) cpsr.set_raw_value(cpsr.raw_value() | (1u << 27));
                operand_n = doubled.first;
            }
            int64_t raw = instr.subtract ? static_cast<int64_t>(static_cast<int32_t>(m)) - operand_n
                                         : static_cast<int64_t>(static_cast<int32_t>(m)) + operand_n;
            auto saturated = media_saturated(raw, 32, true);
            if (saturated.second) cpsr.set_raw_value(cpsr.raw_value() | (1u << 27));
            result = static_cast<uint32_t>(saturated.first);
            break;
        }
        case Op::SignedBitFieldExtract: {
            uint32_t shifted = n >> instr.lsb;
            result = instr.width >= 32 ? shifted
                                       : static_cast<uint32_t>(static_cast<int32_t>(
                                             shifted << (32 - instr.width)) >> (32 - instr.width));
            break;
        }
    }
    registers[instr.d] = result;
}

uint32_t ARMv7CPU::mediaParallel(MediaInstruction::ParallelOperation op,
                                 MediaInstruction::ParallelKind kind, uint32_t n, uint32_t m) {
    using POp = MediaInstruction::ParallelOperation;
    using PKind = MediaInstruction::ParallelKind;
    bool signed_lanes = kind == PKind::Signed || kind == PKind::Saturating || kind == PKind::Halving;
    int lane_bits = (op == POp::Add8 || op == POp::Subtract8) ? 8 : 16;
    int lanes = 32 / lane_bits;
    uint32_t lane_mask = lane_bits == 8 ? 0xFFu : 0xFFFFu;
    auto lane = [&](uint32_t value, int i) -> int64_t {
        uint32_t raw = (value >> (i * lane_bits)) & lane_mask;
        if (!signed_lanes) return static_cast<int64_t>(raw);
        return lane_bits == 8 ? static_cast<int64_t>(static_cast<int8_t>(raw))
                              : static_cast<int64_t>(static_cast<int16_t>(raw));
    };
    int64_t results[4] = {};
    switch (op) {
        case POp::Add16: case POp::Add8:
            for (int i = 0; i < lanes; ++i) results[i] = lane(n, i) + lane(m, i);
            break;
        case POp::Subtract16: case POp::Subtract8:
            for (int i = 0; i < lanes; ++i) results[i] = lane(n, i) - lane(m, i);
            break;
        case POp::AddSubtractExchange:
            results[0] = lane(n, 0) - lane(m, 1);
            results[1] = lane(n, 1) + lane(m, 0);
            break;
        case POp::SubtractAddExchange:
            results[0] = lane(n, 0) + lane(m, 1);
            results[1] = lane(n, 1) - lane(m, 0);
            break;
    }
    uint32_t out = 0, ge = 0;
    for (int i = 0; i < lanes; ++i) {
        int64_t value = results[i];
        switch (kind) {
            case PKind::Saturating: case PKind::UnsignedSaturating:
                value = media_saturated(value, lane_bits, kind == PKind::Saturating).first;
                break;
            case PKind::Halving: case PKind::UnsignedHalving:
                value >>= 1;
                break;
            case PKind::Signed:
                if (value >= 0) ge |= (lane_bits == 8 ? (1u << i) : (0b11u << (2 * i)));
                break;
            case PKind::Unsigned: {
                bool is_add;
                switch (op) {
                    case POp::Add16: case POp::Add8: is_add = true; break;
                    case POp::Subtract16: case POp::Subtract8: is_add = false; break;
                    case POp::AddSubtractExchange: is_add = i == 1; break;
                    case POp::SubtractAddExchange: is_add = i == 0; break;
                    default: is_add = true; break;
                }
                bool flag = is_add ? value >= static_cast<int64_t>(lane_mask) + 1 : value >= 0;
                if (flag) ge |= (lane_bits == 8 ? (1u << i) : (0b11u << (2 * i)));
                break;
            }
        }
        out |= (static_cast<uint32_t>(value) & lane_mask) << (i * lane_bits);
    }
    if (kind == PKind::Signed || kind == PKind::Unsigned)
        cpsr.set_raw_value((cpsr.raw_value() & ~(0xFu << 16)) | ((ge & 0xFu) << 16));
    return out;
}

//=============================================================================
// Thumb-2 VFP / Advanced SIMD / media fallback
//=============================================================================

namespace {

/// MediaDecoder.decodeThumb, expressed as the equivalent ARM media
/// instruction so the same executor handles both instruction sets.
ARMInstruction decode_thumb_media(uint16_t hw0, uint16_t hw1) {
    int rn = hw0 & 0xF, rd = (hw1 >> 8) & 0xF, ra = (hw1 >> 12) & 0xF, rm = hw1 & 0xF;
    ARMInstruction out;
    auto make = [&](MediaInstruction::Operation operation) -> ARMInstruction {
        out.type = ARMInstructionType::Media;
        out.media = MediaInstruction();
        out.media.condition = ARMCondition::Always;
        out.media.operation = operation;
        out.media.d = rd; out.media.a = 15; out.media.n = rn; out.media.m = rm;
        return out;
    };
    uint32_t group = static_cast<uint32_t>(hw0) >> 4;
    if (group >= 0xFA8 && group <= 0xFAF && (hw1 >> 12) == 0xF) {
        uint32_t op1 = group & 0b111;
        uint32_t op2 = (hw1 >> 4) & 0xF;
        if ((op2 >> 3) == 0) {
            bool uns = (op2 & 0b0100) != 0;
            uint32_t variant = op2 & 0b11;
            MediaInstruction::ParallelKind kind;
            switch ((uns << 2) | variant) {
                case 0b000: kind = MediaInstruction::ParallelKind::Signed; break;
                case 0b001: kind = MediaInstruction::ParallelKind::Saturating; break;
                case 0b010: kind = MediaInstruction::ParallelKind::Halving; break;
                case 0b100: kind = MediaInstruction::ParallelKind::Unsigned; break;
                case 0b101: kind = MediaInstruction::ParallelKind::UnsignedSaturating; break;
                case 0b110: kind = MediaInstruction::ParallelKind::UnsignedHalving; break;
                default: return unsupported_extended();
            }
            MediaInstruction::ParallelOperation pop;
            switch (op1) {
                case 0b001: pop = MediaInstruction::ParallelOperation::Add16; break;
                case 0b010: pop = MediaInstruction::ParallelOperation::AddSubtractExchange; break;
                case 0b110: pop = MediaInstruction::ParallelOperation::SubtractAddExchange; break;
                case 0b101: pop = MediaInstruction::ParallelOperation::Subtract16; break;
                case 0b000: pop = MediaInstruction::ParallelOperation::Add8; break;
                case 0b100: pop = MediaInstruction::ParallelOperation::Subtract8; break;
                default: return unsupported_extended();
            }
            make(MediaInstruction::Operation::Parallel);
            out.media.parallel_kind = kind;
            out.media.parallel_op = pop;
            return out;
        }
        if ((op2 >> 2) == 0b10 && ((group & 0b1100) == 0b1000)) {
            switch (((group & 0b11) << 2) | (op2 & 0b11)) {
                case (0b00u << 2 | 0u): case (0b00u << 2 | 1u):
                case (0b00u << 2 | 2u): case (0b00u << 2 | 3u): {
                    uint32_t q = op2 & 0b11;
                    make(MediaInstruction::Operation::SaturatingAdd);
                    out.media.subtract = (q & 0b10) != 0;
                    out.media.doubling = (q & 0b01) != 0;
                    return out;
                }
                case (0b10u << 2 | 0u):
                    return make(MediaInstruction::Operation::Select);
                default: return unsupported_extended();
            }
        }
        return unsupported_extended();
    }
    if (group == 0xF30 || group == 0xF32 || group == 0xF38 || group == 0xF3A) {
        if ((hw1 & 0x8020) != 0) return unsupported_extended();
        bool signed_op = (hw0 & 0x0080) == 0;
        bool asr = (hw0 & 0x0020) != 0;
        int shift = static_cast<int>(((hw1 >> 12) & 0b111) << 2 | ((hw1 >> 6) & 0b11));
        if (asr && shift == 0) {
            if ((hw1 & 0x10) != 0) return unsupported_extended();
            int sat_imm = hw1 & 0xF;
            make(MediaInstruction::Operation::Saturate16);
            out.media.signed_op = signed_op;
            out.media.bits = signed_op ? sat_imm + 1 : sat_imm;
            return out;
        }
        int sat_imm = hw1 & 0x1F;
        make(MediaInstruction::Operation::Saturate);
        out.media.signed_op = signed_op;
        out.media.bits = signed_op ? sat_imm + 1 : sat_imm;
        out.media.arithmetic_right = asr;
        out.media.shift = shift;
        return out;
    }
    if (group >= 0xFB1 && group <= 0xFB7) {
        if ((hw1 & 0x00C0) != 0) return unsupported_extended();
        bool bit5 = (hw1 & 0x20) != 0, bit4 = (hw1 & 0x10) != 0;
        switch (group & 0b111) {
            case 0b001:
                make(MediaInstruction::Operation::HalfwordMultiply);
                out.media.a = ra;
                out.media.n_top = bit5; out.media.m_top = bit4;
                return out;
            case 0b010:
                if (bit5) return unsupported_extended();
                make(MediaInstruction::Operation::DualMultiply);
                out.media.a = ra; out.media.exchange = bit4;
                return out;
            case 0b011:
                if (bit5) return unsupported_extended();
                make(MediaInstruction::Operation::HalfwordMultiply);
                out.media.a = ra; out.media.m_top = bit4; out.media.wide = true;
                return out;
            case 0b100:
                if (bit5) return unsupported_extended();
                make(MediaInstruction::Operation::DualMultiply);
                out.media.a = ra; out.media.subtract = true; out.media.exchange = bit4;
                return out;
            case 0b101:
                if (bit5) return unsupported_extended();
                make(MediaInstruction::Operation::MostSignificantMultiply);
                out.media.a = ra; out.media.round = bit4;
                return out;
            case 0b110:
                if (bit5 || ra == 15) return unsupported_extended();
                make(MediaInstruction::Operation::MostSignificantMultiply);
                out.media.a = ra; out.media.subtract = true; out.media.round = bit4;
                return out;
            case 0b111:
                if (bit5 || bit4) return unsupported_extended();
                make(MediaInstruction::Operation::SumOfAbsoluteDifferences);
                out.media.a = ra;
                return out;
            default: return unsupported_extended();
        }
    }
    if (group >= 0xFB8 && group <= 0xFBF) {
        int rd_lo = ra, rd_hi = rd;
        uint32_t op2 = (hw1 >> 4) & 0xF;
        auto long_mul = [&](MultiplyKind kind) -> ARMInstruction {
            out.type = ARMInstructionType::Multiply;
            out.multiply = MultiplyInstruction();
            out.multiply.condition = ARMCondition::Always;
            out.multiply.kind = kind;
            out.multiply.set_flags = false;
            out.multiply.rd = rd_hi;
            out.multiply.ra = rd_lo;
            out.multiply.rm = rn;
            out.multiply.rs = rm;
            return out;
        };
        switch ((group & 0b111) << 4 | op2) {
            case 0b000u << 4 | 0u: return long_mul(MultiplyKind::Smull);
            case 0b010u << 4 | 0u: return long_mul(MultiplyKind::Umull);
            case 0b100u << 4 | 0u: return long_mul(MultiplyKind::Smlal);
            case 0b110u << 4 | 0u: return long_mul(MultiplyKind::Umlal);
            case 0b110u << 4 | 6u: return long_mul(MultiplyKind::Umaal);
            default: break;
        }
        if ((group & 0b111) == 0b100 && op2 >= 0b1000 && op2 <= 0b1011) {
            make(MediaInstruction::Operation::HalfwordMultiply);
            out.media.d = rd_hi; out.media.a = rd_lo; out.media.n = rn; out.media.m = rm;
            out.media.n_top = (op2 & 0b10) != 0; out.media.m_top = (op2 & 0b01) != 0;
            out.media.long_op = true;
            return out;
        }
        if (((group & 0b111) == 0b100 || (group & 0b111) == 0b101) && op2 >= 0b1100 && op2 <= 0b1101) {
            make(MediaInstruction::Operation::DualMultiply);
            out.media.d = rd_hi; out.media.a = rd_lo; out.media.n = rn; out.media.m = rm;
            out.media.subtract = (group & 0b111) == 0b101;
            out.media.exchange = (op2 & 1) != 0;
            out.media.long_op = true;
            return out;
        }
    }
    return unsupported_extended();
}

} // namespace

ARMInstruction ARMv7CPU::decodeThumbExtended(uint16_t hw0, uint16_t hw1) {
    uint32_t prefix = static_cast<uint32_t>(hw0) >> 11;
    auto arm_form = [](uint16_t h0, uint16_t h1) -> uint32_t {
        return 0xF2000000u | ((h0 & 0x1000u) ? (1u << 24) : 0u) |
               (static_cast<uint32_t>(h0 & 0xFFu) << 16) | static_cast<uint32_t>(h1);
    };
    uint32_t word = (static_cast<uint32_t>(hw1) << 16) | hw0;
    if (prefix == 0b11101) {
        uint32_t bits109 = (hw0 >> 9) & 0b11;
        if (bits109 == 0b10 && ((hw1 >> 9) & 0b111) == 0b101)
            return arm_decode_extended(word);
        if (bits109 == 0b11) {
            uint32_t bits118 = (hw0 >> 8) & 0xF;
            if (bits118 == 0b1110 && (hw1 & 0x10) != 0) {
                // Thumb MCR/MRC: the ARM encoding with cond AL.
                ARMInstruction out;
                out.type = ARMInstructionType::CoprocessorRegisterTransfer;
                out.condition = ARMCondition::Always;
                out.coprocessor_register_transfer = CoprocessorRegisterTransferInstruction();
                CoprocessorRegisterTransferInstruction& ins = out.coprocessor_register_transfer;
                ins.condition = ARMCondition::Always;
                ins.is_load = (hw0 & 0x10) != 0;
                ins.coprocessor = static_cast<int>((hw1 >> 8) & 0xF);
                ins.opc1 = static_cast<int>((hw0 >> 5) & 0b111);
                ins.rt = static_cast<int>((hw1 >> 12) & 0xF);
                ins.crn = static_cast<int>(hw0 & 0xF);
                ins.crm = static_cast<int>(hw1 & 0xF);
                ins.opc2 = static_cast<int>((hw1 >> 5) & 0b111);
                return out;
            }
            if (bits118 == 0b1110 && ((hw1 >> 9) & 0b111) == 0b101)
                return arm_decode_extended(word);
            if (bits118 == 0b1111)
                return arm_decode_extended(arm_form(hw0, hw1));
        }
    } else if (prefix == 0b11110) {
        if (((hw0 >> 8) & 0b11) == 0b11)
            return arm_decode_extended(arm_form(hw0, hw1));
        if (((hw0 >> 8) & 0b11) == 0b01 && (hw0 & 0x10) == 0)
            return arm_decode_extended(0xF4000000u | (static_cast<uint32_t>(hw0 & 0xFFu) << 16) |
                                       static_cast<uint32_t>(hw1));
    } else if (prefix == 0b11111) {
        if ((hw0 & 0x400) != 0 && ((hw0 >> 8) & 0b11) == 0b11)
            return arm_decode_extended(arm_form(hw0, hw1));
    }
    return decode_thumb_media(hw0, hw1);
}

} // namespace emulator
} // namespace podium
