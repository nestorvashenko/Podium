# JIT Integration Design (Podium → dynarmic)

Status: **integrated on x86-64** (A32 frontend, dynarmic 6.7.0).
Host is `x86_64` (verified), so dynarmic's AArch64 engine cannot run here.


## Research summary (per the task)

* Repo: https://github.com/azahar-emu/dynarmic (shallow clone, depth 1).
* Host arch: `uname -m` → `x86_64`.
* dynarmic guest support (README): **v3/v4/v4T/v5TE/v6K/v6T2/v7A/32-bit v8**.
  `src/dynarmic/frontend/A32/*` is the ARM32 frontend; host backends are
  `src/dynarmic/backend/x64` (x86-64) and `backend/arm64` (AArch64).
  There is **no** `RawExecutor`, `set_code`, `set_entry_data`,
  `DirectConverterEngine` — those are from older dynarmic versions; this
  fork documents its API via `Dynarmic::A32::Jit` + `UserConfig` instead.
* Deps for the x86-64 A32 build: Boost 1.57+ (headers, icl/variant used),
  fmt, mcl 0.1.14+, tsl-robin-map, xbyak 7, Zydis/Zycore — **bundled** in
  `/tmp/opencode/dynarmic/externals` (submodules inited).
* Build: `cmake -S dynarmic -B /tmp/opencode/dynarmic-build`
  `-DDYNARMIC_TESTS=OFF -DDYNARMIC_FRONTENDS="A32"` → `libdynarmic.a`.
  Dynarmic requires C++20 (`CMAKE_CXX_STANDARD 20` in its top CMakeLists);
  the system toolchain is g++ 15.2, fine.

### `Dynarmic::A32::Jit` API (exact)

```cpp
Dynarmic::A32::Jit jit(UserConfig conf);
HaltReason Jit::Run();              // runs until halt / cycles exhausted
HaltReason Jit::Step();
std::array<uint32_t,16>& Jit::Regs();   // live guest registers (r0..r15)
std::array<uint32_t,64>& Jit::ExtRegs();// VFP/SIMD state
uint32_t Jit::Cpsr() const; void Jit::SetCpsr(uint32_t);
uint32_t Jit::Fpscr() const; void Jit::SetFpscr(uint32_t);
void Jit::ClearCache(); void Jit::InvalidateCacheRange(u32,size_t);
void Jit::Reset(); void Jit::HaltExecution(HaltReason = UserDefined1);
void Jit::ClearHalt(HaltReason = UserDefined1);
```

`HaltReason`: Step, CacheInvalidation, MemoryAbort, UserDefined1..8
(`dynarmic/interface/halt_reason.h`).

### Cycle counting (budgeted execution)

`UserConfig::enable_cycle_counting` (default true) and
`UserCallbacks::GetTicksRemaining()` / `AddTicks(uint64_t)`: at `Run()`
entry the JIT calls `GetTicksRemaining()` and stores it in
`cycles_remaining`; generated code checks it each block and returns when it
hits 0. On exit `AddTicks(cycles_to_run - cycles_remaining)` is called.
`enable_cycle_counting=false` disables both (never called).

### `Dynarmic::A32::UserCallbacks` (virtual, extern "C++" — normal C++
  virtual interface; there is no extern "C" symbol ABI)

| callback | note |
|---|---|
| `std::optional<u32> MemoryReadCode(u32 vaddr)` | 4-byte aligned fetch reads; nullopt ⇒ `ExceptionRaised(NoExecuteFault)` |
| `bool PreCodeReadHook(bool is_thumb, u32 pc, IREmitter&)` | return true to translate normally; false requires the callee to set an IR terminal |
| `void PreCodeTranslationHook(bool, u32 pc, IREmitter&)` | translate-time hook |
| `u32 MemoryRead8/16/32/64(u32 vaddr)` | unaligned ok, little-endian |
| `void MemoryWrite8/16/32/64(u32 vaddr, T value)` | unaligned ok |
| `void InterpreterFallback(u32 pc, size_t n)` | **the escape hatch**: execute exactly n instructions from pc with the interpreter |
| `void CallSVC(u32 swi)` | |
| `void ExceptionRaised(u32 pc, Exception ex)` | after which `Run()` returns |
| `void AddTicks(u64)` / `u64 GetTicksRemaining()` | cycle budget |

`UserCallbacks` is the config carrier: `UserConfig{callbacks, ...}` passed
to `Jit`'s constructor. `GetTicksForCode` returns 1 by default.

## Plan

1. **Integrate as a fast path in the C++ core** (per constraints: the
   interpreter stays the source of truth).
   - New files (under `cpp/emulator/jit/`):
     - `jit_engine.h` — abstract `JITEngine` (`run_max_units(int)`).
     - `dynarmic_jit_engine.h/.cpp` — `DynarmicJITEngine` implementing both
       `JITEngine` and `Dynarmic::A32::UserCallbacks`.
   - `arm7_cpu.h`: add `JITEngine* jit_engine = nullptr;` public member +
     `runMaxUnits` fast path.
   - `emulation_session.cpp`: construct `DynarmicJITEngine` on x86_64 when
     `PODIUM_HAVE_DYNAVMIC` (or always); `snapshot().jit_available`.
2. `DynarmicJITEngine` behavior (see `dynarmic_jit_engine.cpp` for the code):
   - `UserCallbacks::MemoryRead*/Write*` delegate to `ARMv7CPU::readData/writeData`.
   - `InterpreterFallback(pc, n)` → loop `cpu.step()` n times.
   - `ExceptionRaised(pc, ex)` → set `cpu.lastError` + halt, see mapping below.
   - State sync: `Regs() ↔ cpu.registers.storage()` (r0..r15),
     `ExtRegs() ↔ storage[ExtensionOffset..+64)`, CPSR both ways;
     sync-in before each `Run()`, sync-out after.
   - Budget: per `run_max_units(m)` call, `budget = m`; count units
     (≈ticks) back into `cpu.retiredInstructionCount`.
3. CMake: new static lib `podium_dynarmic` (C++20) from the dynarmic build;
   `podium_core` links it. Project stays C++17.

### Exception mapping (Dynarmic → Podium CPUError)

- `UndefinedInstruction`, `UnpredictableInstruction` →
  `CPUError::Kind::UndefinedInstruction`
- `NoExecuteFault` → `MemoryFault` + faultAddress = pc
- `Breakpoint` (BKPT) → treat as UndefinedInstruction (interpreter has no
  breakpoint)
- other (`SendEvent`, `WaitForInterrupt`, `Yield`, `SendEventLocal`) →
  hint events are compiler hints, emit as no-ops.

## Verification (completed, see shell history)

- `cmake --build /tmp/opencode/dynarmic-build` → `libdynarmic.a` (A32, x86-64).
- Differential test (new, in /tmp/opencode/jit_diff): interp vs JIT parity
  on a synthetic ARMv7 program — r0..r14 and CPSR match at budgets 10–8000
  units (Reg 15 differs only by engine convention; see "State sync").
  The diff harness was updated to compare r0..r14+CPSR, since pc is
  engine-specific (interp reports the next fetch address, dynarmic the
  block descriptor pc).
- Real boot end-to-end (`/tmp/opencode/boot_run_jit` +
  `/home/nestor/iPod4,1_6.1.6_10B500_Restore.ipsw`): guest boots, state
  stays Running, exits 0, `storage_flushed=1`. JIT: ~403M retired in 20 s;
  interpreter (PODIUM_JIT=0): ~7M retired in 20 s (~57x slower).
- Session-level run (`/tmp/opencode/session_runner`): boots a crafted
  32-bit ARM Mach-O (`b .` loop), **~392M instr/s (JIT)** vs
  **~11M instr/s (interpreter, PODIUM_JIT=0)**, state=running,
  storage_flushed=1, exit 0. The older `/tmp/opencode/podium-rel/boot_run`
  needs an IPSW path argument and segfaults when given none.
- `cmake --build /tmp/opencode/podium-build` → all 19 tests pass (ctest).
- New files also compile standalone with `g++ -std=c++17`
  (`jit_engine.h`, `dynarmic_jit_engine.h/.cpp`); `dynarmic_jit_engine.*`
  needs C++20 as dynarmic does (isolated in the `dynarmic` target).

## Risks / notes

- dynarmic requires C++20: isolate in a separate lib; the interpreter core
  stays C++17 (ABI interop fine — plain function/type exports).
- `InterpreterFallback` runs the interpreter *inside* `Run()` — ensure no
  reentrancy into `Jit::Run`.
- JIT-visible memory faults in data accesses: `MemoryRead*/Write*` catch
  `MemoryAccessError`; record `fatal_` and return 0; `run_max_units` stops
  after the run when `fatal_` is set, mirroring the interpreter's behavior
  of ending on data faults (interpreter raises/finishes as well).
