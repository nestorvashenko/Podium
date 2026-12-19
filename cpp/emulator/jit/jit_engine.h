#ifndef PODIUM_EMULATOR_JIT_JIT_ENGINE_H
#define PODIUM_EMULATOR_JIT_JIT_ENGINE_H

namespace podium {
namespace emulator {

/// Fast-path engine for the CPU run loop (see cpp/emulator/jit/README_jit.md).
/// Implementations translate guest code ahead of time and execute it; the
/// interpreter (ARMv7CPU::step) remains the authority whenever the engine
/// has no fast path for the current state.
class JITEngine {
public:
    virtual ~JITEngine() = default;

    /// Execute up to max_units instructions. Returns the number of units
    /// run. The engine must leave the CPU state consistent with the
    /// interpreter on return.
    virtual int run_max_units(int max_units) = 0;
};

} // namespace emulator
} // namespace podium

#endif
