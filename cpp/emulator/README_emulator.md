# Emulator C++ port — status

Ported from `Podium/Emulator/`:

| Swift area | C++ location | Status |
| --- | --- | --- |
| `Memory/*` | `memory.h/.cpp` | Ported: flat/mmap RAM, MMIO regions, segmented bus, shared-file flush |
| `CPU/ARMv7/*` (decode, CPSR, regs, ALU, MMU, CP15) | `*.h/.cpp` | Ported |
| `CPU/ARMv7/ARMv7CPU*` | `arm7_cpu.cpp` | Interpreter core; VFP/NEON/media completion in progress |
| `Boot/{GuestMemoryLayout,BootArgsBuilder,MachOLoader}` | `guest_memory_layout.*`, `boot_args_builder.*`, `macho_loader.*` | Ported |
| `Boot/KernelBootstrap`, `GuestAccommodations` | `boot/` | Ported |
| `Interrupts/PL192InterruptController` | `interrupts/` | Ported |
| `Timers/*` | `timers/` | Ported |
| `Platform/*` | `platform/` | Ported; top-level wiring in `platform/machine_platform.*` |
| `Display/*` | `display/` | Ported: boot framebuffer + DART-translated scanout |
| `Input/*` | `input/input_event.h` | Ported |
| `Audio/*`, `Network/*` | — | Null implementations; no host audio/network in the guest-facing path |
| `EmulationSession` | `session/emulation_session.*` | Ported: dedicated thread, virtual-time pacing, breakpoints, input queue, storage flush |
| `Acceleration/*` | — | Not ported: requires the AArch64 DBT snippet API |
| `CPU/{JIT,DBT}/*` | — | Not ported: host AArch64 code generation is not cross-platform |

## Virtual time

Time is deterministic: the timebase advances one 24 MHz tick every 16 retired
instructions. Platform events (timer, frames, touch scan) are scheduled against
that clock via `ARMv7CPU::nextDeviceEventAt` and
`MachinePlatform::advance_to()`. The host wall clock is only used to pace how
 quickly chunks are executed; it never changes guest-visible time.

## Breakpoints handled by the session

- `0x80017C10`, `0x80017F28` — panic entries; the format string is read from
  the register carrying it and reported through `EmulationSession::on_finish`.
- `0x801DF6E8` — `boot(paniced, howto, command)`; `RB_HALT` selects shutdown
  versus restart.
- `0x8021DC94` — dyld shared-cache slide, recorded for diagnostics.
