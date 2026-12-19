#ifndef PODIUM_EMULATOR_ARM7_CPU_H
#define PODIUM_EMULATOR_ARM7_CPU_H

#include <cstdint>
#include <cstddef>
#include <set>
#include <vector>

#include "memory.h"
#include "cpu.h"
#include "arm_instruction.h"
#include "thumb_instruction.h"
#include "cp15_state.h"

namespace podium {
namespace emulator {

class JITEngine;
class DBTEngine;
struct CP15State;

struct CPUError {
    enum class Kind {
        UnsupportedInstruction,
        UndefinedInstruction,
        MemoryFault,
        UnimplementedHardwareFeature,
        None,
    };
    Kind kind = Kind::None;
    uint32_t rawWord = 0;
    uint32_t address = 0;
    MemoryAccessError memoryError{MemoryAccessError::Kind::UnmappedAddress, 0};
    std::string description;

    CPUError() = default;
    CPUError(Kind k, uint32_t rw, uint32_t addr, MemoryAccessError me, std::string desc)
        : kind(k), rawWord(rw), address(addr), memoryError(me), description(std::move(desc)) {}
};

class ARMv7CPU {
public:
    ARMv7CPU(MemoryBus& memory);
    ~ARMv7CPU();

    Registers registers;
    CPSR cpsr;
    CPUError lastError;
    CP15State cp15;

    // Mode bits
    static const uint32_t UserModeBits   = 0b10000;
    static const uint32_t SystemModeBits = 0b11111;
    static const uint32_t SVCModeBits    = 0b10011;
    static const uint32_t AbortModeBits  = 0b10111;
    static const uint32_t IRQModeBits    = 0b10010;
    static const uint32_t FIQModeBits    = 0b10001;
    static const uint32_t UndefModeBits  = 0b11011;

    static const uint32_t ModeBitsMask = 0x1F;

    bool irqAsserted = false;
    bool fiqAsserted = false;
    uint64_t retiredInstructionCount = 0;
    uint64_t idleInstructionsSkipped = 0;

    // Optional fast path: a JITEngine (emulator/jit/) used by runMaxUnits.
    // When null (or when the interpreter remains the authority for the
    // current state), runMaxUnits uses the interpreter loop.
    JITEngine* jit_engine = nullptr;

    uint64_t virtualTime() const { return retiredInstructionCount + idleInstructionsSkipped; }

    // Interrupt / device hook
    struct DeviceEventHandler {
        virtual ~DeviceEventHandler() {}
        virtual void deviceEventDueAt(uint64_t virtualTime) = 0;
    };
    DeviceEventHandler* deviceEventHandler = nullptr;
    uint64_t nextDeviceEventAt = UINT64_MAX;

    void setMemory(MemoryBus& mem) { memory = &mem; }
    MemoryBus& memoryRef() { return *memory; }

    // Execution
    void reset();
    void step();
    void run();
    int runMaxUnits(int maxUnits);
    void stop();

    // Initial state (LC_UNIXTHREAD)
    void loadInitialRegisters(const uint32_t values[16]);

    // SVC hook from user mode
    using SVCFilter = uint32_t (*)(ARMv7CPU*);
    SVCFilter userSupervisorCallFilter = nullptr;

private:
    // The dynarmic JIT engine drives the CPU through InterpreterFallback
    // (public step()) and takes supervisor calls synchronously; both paths
    // are part of the fast-path design in emulator/jit/README_jit.md.
    friend class DynarmicJITEngine;

    MemoryBus* memory = nullptr;
    bool isRunning = false;
    bool idleBlocked = false;
    uint32_t currentInstructionAddress = 0;
    uint8_t itState = 0;
    uint8_t currentInstructionITState = 0;
    bool currentThumbInstructionIsConditional = false;

    // Keyed by the low five mode bits (User/System alias to 0b10000), so
    // these need 32 entries, not 8 — Undef mode is 0b11011.
    uint32_t bankedSP[32] = {};
    uint32_t bankedLR[32] = {};
    uint32_t fiqR8toR12[5] = {};
    uint32_t sharedR8toR12[5] = {};
    uint32_t spsrForMode[32] = {};

    uint32_t exclusiveMonitorAddress = UINT32_MAX; // UINT32_MAX = none

    void switchProcessorMode(uint32_t oldModeBits, uint32_t newModeBits);
    void setSavedProgramStatus(uint32_t value, uint32_t modeBits);
    uint32_t savedProgramStatus(uint32_t modeBits) const;

    static uint32_t bankKey(uint32_t modeBits) {
        if (modeBits == UserModeBits || modeBits == SystemModeBits) return UserModeBits;
        return modeBits;
    }

    static bool mmuEnabledFromCP15(uint32_t sctlr) { return (sctlr & 1u) != 0; }

    // Fetch + execute
    void executeARM(uint32_t word, uint32_t instructionAddress);
    void executeThumb(uint16_t hw0, uint16_t hw1, uint32_t instructionAddress);
    void stepThumbPlaceholder();
    void executeInstruction(const ARMInstruction& inst, uint32_t rawWord, uint32_t instructionAddress);
    void executeThumbInstruction(const ThumbInstruction& inst, uint32_t instructionAddress);
    ARMInstruction decodeThumbExtended(uint16_t hw0, uint16_t hw1);

    // Data processing
    void executeDataProcessing(const DataProcessingInstruction& instr);
    void executeMovWide(const MovWideInstruction& instr);
    void executeMoveFromStatusRegister(const MRSInstruction& instr);
    void executeMoveToStatusRegister(const MSRInstruction& instr);
    void executeChangeProcessorState(const ChangeProcessorStateInstruction& instr);
    void executeUqsub8(const UQSub8Instruction& instr);
    void executeRev(const RevInstruction& instr);
    void executeBitFieldInsert(const BitFieldInsertInstruction& instr);
    void executeBitFieldExtract(const BitFieldExtractInstruction& instr);
    void executeMultiply(const MultiplyInstruction& instr);
    void executeClz(const ClzInstruction& instr);
    void executeCoprocessorRegisterTransfer(const CoprocessorRegisterTransferInstruction& instr);
    void executeStoreReturnState(const StoreReturnStateInstruction& instr);
    void executeReturnFromException(const ReturnFromExceptionInstruction& instr);

    // Branch
    void executeBranch(const BranchInstruction& instr);
    void executeBranchExchange(const BranchExchangeInstruction& instr, uint32_t instructionAddress);
    void executeBranchLinkExchangeImmediate(const BranchLinkExchangeImmediateInstruction& instr);

    // Load/store
    void executeLoadStore(const LoadStoreInstruction& instr);
    void executeHalfwordDataTransfer(const HalfwordDataTransferInstruction& instr);
    void executeLoadStoreDual(const LoadStoreDualInstruction& instr);
    void executeBlockDataTransfer(const BlockDataTransferInstruction& instr, uint32_t instructionAddress);
    void executeLoadExclusive(const LoadExclusiveInstruction& instr);
    void executeStoreExclusive(const StoreExclusiveInstruction& instr);
    void executeLoadExclusiveDouble(const LoadExclusiveDoubleInstruction& instr);
    void executeStoreExclusiveDouble(const StoreExclusiveDoubleInstruction& instr);

    // Memory helpers
    uint32_t readPhysical32(uint32_t physical);
    uint16_t readPhysical16(uint32_t physical);
    uint8_t readPhysical8(uint32_t physical);
    void writePhysical32(uint32_t value, uint32_t physical);
    void writePhysical16(uint16_t value, uint32_t physical);
    void writePhysical8(uint8_t value, uint32_t physical);
    uint32_t readData(uint32_t virtualAddress, int width);
    void writeData(uint32_t value, uint32_t virtualAddress, int width);

    uint32_t operandValue(int reg) const;
    uint32_t userBankRegister(int index) const;
    void setUserBankRegister(int index, uint32_t value);

    // VFP / Advanced SIMD register-file plumbing. S<n> aliases the low or
    // high half of D(n/2), exactly as it does on hardware.
    uint32_t singleRegister(int index) const;
    void setSingleRegister(int index, uint32_t value);
    bool fpuEnabled() const { return (registers.fpexc() & (1u << 30)) != 0; }
    static bool instructionNeedsFPU(const ARMInstruction& inst);

    // Exceptions
    void takeSupervisorCall();
    void raiseUndefinedInstruction();
    /// Returns false when the fault cannot be taken as a guest Data Abort
    /// (not a translation fault, or the MMU is off).  Callers must then
    /// report the error as a host-level CPUError.
    bool raiseDataAbort(const MemoryAccessError& error, uint32_t faultAddress);
    bool raisePrefetchAbort(const MemoryAccessError& error);
    void returnFromException(uint32_t address, uint32_t savedCPSR);
    void returnFromSupervisorCall(uint32_t result, bool success);
    void takeInterrupt(bool isFIQ);
    void serviceDevicesAndInterrupts();
    void waitForInterrupt();

    static uint32_t dataFaultStatus(TranslationFaultReason reason);

    // Thumb execution
    void executeThumbShiftImmediate(const ThumbShiftImmediateInstruction& instr);
    void executeThumbAddSub(const ThumbAddSubInstruction& instr, uint32_t instructionAddress);
    void executeThumbImmediate(const ThumbImmediateInstruction& instr);
    void executeThumbALU(const ThumbAluInstruction& instr);
    void executeThumbBranchExchange(const ThumbBranchExchangeInstruction& instr, uint32_t instructionAddress);
    void executeThumbLoadPCRelative(const ThumbLoadPCRelativeInstruction& instr, uint32_t instructionAddress);
    void executeThumbLoadStoreRegisterOffset(const ThumbLoadStoreRegisterOffsetInstruction& instr);
    void executeThumbLoadStoreImmediate(const ThumbLoadStoreImmediateInstruction& instr);
    void executeThumbBlockDataTransfer(const ThumbBlockDataTransferInstruction& instr);
    void executeThumbAdjustStack(const ThumbAdjustStackInstruction& instr);
    void executeThumbCompareBranch(const ThumbCompareBranchInstruction& instr, uint32_t instructionAddress);
    void executeThumbExtend(const ThumbExtendInstruction& instr);
    void executeThumbPushPop(const ThumbPushPopInstruction& instr);
    void executeThumbIt(const ThumbItInstruction& instr);
    void executeThumbReverseBytes(const ThumbReverseBytesInstruction& instr);
    void executeThumbConditionalBranch(const ThumbConditionalBranchInstruction& instr);
    void executeThumbBranch(const ThumbBranchInstruction& instr);
    void executeThumbBranchWide(const ThumbBranchWideInstruction& instr, uint32_t instructionAddress);
    void executeThumbBranchLink(const ThumbBranchLinkInstruction& instr, uint32_t instructionAddress);
    void executeThumbMovWide(const ThumbMovWideInstruction& instr);

    //-------------------------------------------------------------------------
    // VFPv3 / Advanced SIMD / ARMv6 media
    //-------------------------------------------------------------------------

    void executeVFPRegisterTransfer(const CoprocessorRegisterTransferInstruction& instr);
    void executeVDUPFromCore(int d_index, int opc1, int opc2, int rt);
    void executeVFPDataProcessing(const VFPDataProcessingInstruction& instr);
    void executeExtensionRegisterLoadStore(const ExtensionRegisterLoadStoreInstruction& instr);
    void executeVFPTwoRegisterTransfer(const VFPTwoRegisterTransferInstruction& instr);

    void executeNEONModifiedImmediate(const NEONModifiedImmediateInstruction& instr);
    void executeBitwiseExclusiveOr(const VEORInstruction& instr);
    void executeBitwiseOr(const VORRInstruction& instr);
    void executeIntegerAdd(const VADDInstruction& instr);
    void executeVectorExtract(const VEXTInstruction& instr);
    void executeVectorShiftImmediate(const VectorShiftImmediateInstruction& instr);
    void executeElementLoadStore(const ElementLoadStoreInstruction& instr);
    void executeReverseElements(const VREVInstruction& instr);

    void executeNEON(const NEONInstruction& instr);
    void executeNEONSameLength(const NEONInstruction& instr);
    void executeNEONLong(const NEONInstruction& instr);
    void executeNEONWide(const NEONInstruction& instr);
    void executeNEONNarrowHigh(const NEONInstruction& instr);
    void executeNEONByScalar(const NEONInstruction& instr);
    void executeNEONShift(const NEONInstruction& instr);
    void executeNEONMisc(const NEONInstruction& instr);
    void executeNEONTableLookup(const NEONInstruction& instr);
    void executeNEONStructureLoadStore(const NEONStructureLoadStoreInstruction& instr);

    void executeMedia(const MediaInstruction& instr);
    uint32_t mediaParallel(MediaInstruction::ParallelOperation op,
                           MediaInstruction::ParallelKind kind, uint32_t n, uint32_t m);

    // NEON element helpers (UInt64 lanes, lowest element first).
    static uint64_t neonMask(int bits) { return bits >= 64 ? ~0ull : ((1ull << bits) - 1ull); }
    static int64_t neonSigned(uint64_t value, int bits) {
        if (bits >= 64) return static_cast<int64_t>(value);
        return static_cast<int64_t>(value << (64 - bits)) >> (64 - bits);
    }
    void neonElements(int first, int count, int esize, uint64_t* out) const;
    void neonSetElements(int first, const uint64_t* values, int count, int esize);
    void noteNeonSaturation() { registers.set_fpscr(registers.fpscr() | (1u << 27)); }
    uint64_t neonSaturate(int64_t value, int esize, bool unsigned_op);
    uint64_t neonSaturatingAdd(uint64_t a, uint64_t b, int esize, bool unsigned_op, bool subtract);
    uint64_t neonShiftByRegister(uint64_t value, uint64_t shift_element, int esize,
                                 bool unsigned_op, bool rounding, bool saturating);
    uint64_t neonSaturatingRoundingShift(uint64_t value, uint64_t shift_element, int esize, bool unsigned_op);
    uint64_t neonDoublingMultiplyHigh(uint64_t a, uint64_t b, int esize, bool rounding);
    uint64_t neonSaturatingDoubledProduct(int64_t x, int64_t y, int bits);
    static uint64_t neonPolynomialMultiply(uint64_t a, uint64_t b, int esize);
    static float neonFloat(uint64_t bits);
    static uint64_t neonBits(float value);
    static float neonFloatMaxMin(float a, float b, bool maximum);
    static double recipEstimate(double a);
    static double recipSqrtEstimate(double a);
    static uint64_t floatReciprocalEstimate(uint64_t bits);
    static uint64_t floatReciprocalSquareRootEstimate(uint64_t bits);
};

} // namespace emulator
} // namespace podium

#endif // PODIUM_EMULATOR_ARM7_CPU_H
