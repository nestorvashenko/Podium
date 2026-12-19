# Display / interrupt / timer C++ port notes

This directory contains portable C++17 ports of the A4 display stack and the
supporting interrupt/timer devices from `Podium/Emulator/`. No Apple frameworks
or Foundation are used; Swift closures became `std::function`, optionals became
`std::optional`, and public Swift constants are available both as snake_case
`static constexpr` methods (e.g. `window_length()`) and as Swift-spelled
aliases (e.g. `windowLength`) for callers ported mechanically.

## Files ported

| C++ file | Swift source |
| --- | --- |
| `interrupts/pl192.{h,cpp}` | `Interrupts/PL192InterruptController.swift` |
| `timers/timer.{h,cpp}` | `Timers/S5L8930XTimer.swift` |
| `timers/watchdog.{h,cpp}` | `Timers/S5L8930XWatchdog.swift` |
| `platform/dart.{h,cpp}` | `Platform/S5L8930XDART.swift` |
| `platform/display.{h,cpp}` | `Platform/S5L8930XDisplay.swift` (display pipe + CLCD) and `Platform/S5L8930XDSIM.swift` |
| `display/guest_framebuffer.{h,cpp}` | `Display/GuestFramebuffer.swift` |
| `display/display_scanout.{h,cpp}` | `Display/DisplayScanout.swift` |
| `display/framebuffer_source.h` | `Display/FramebufferSource.swift` (pre-existing interface) |

`cpp/tests/test_interrupt_display.cpp` is a standalone, assert-based test
covering all of the above (no test framework). Example build:

```
g++ -std=c++17 -Icpp/shared -Icpp/emulator -Icpp/emulator/display \
    -Icpp/emulator/platform -Icpp/emulator/interrupts -Icpp/emulator/timers \
    cpp/tests/test_interrupt_display.cpp cpp/emulator/memory.cpp \
    cpp/emulator/interrupts/pl192.cpp cpp/emulator/timers/timer.cpp \
    cpp/emulator/timers/watchdog.cpp cpp/emulator/platform/dart.cpp \
    cpp/emulator/platform/display.cpp cpp/emulator/display/guest_framebuffer.cpp \
    cpp/emulator/display/display_scanout.cpp -lpthread -o test_interrupt_display
```

## What is modeled

- **PL192**: four 32-line VICs at 64 KB strides; raw/IRQ/FIQ status, enable,
  select, software interrupts, software priority mask, protection bit,
  vector address/priority tables, priority-stack hand-out on `VICADDRESS`
  reads (including daisy chaining through VIC0 → VIC3), end-of-interrupt
  writes, W1C-style clears, and hardcoded PL192 ID registers. Outputs are
  reported through the `outputs_changed(irq, fiq)` callback.
- **System timer**: 64-bit tick counter read from a host callback, one-shot
  countdown with saturating remaining-ticks reads, control enable/expiry
  bits, deadline-change callback for platform event scheduling, and the
  interrupt-line callback.
- **Watchdog**: register storage, control-bit semantics and the immediate
  reset path (`counter >= reset count` with reset enabled) via `on_reset`.
- **DART**: 4 streams × 64 STEs, TLB op register writes at `+0x00` using the
  `+0x08` data register, `has_segments()`, and physical translation of device
  addresses through a page-table read from `MemoryBus`.
- **Display pipe**: register storage, swap counting on layer-address writes,
  `+0x103C` command FIFO framing/group application at frame end, completed
  command ID, vblank/command-done status bits (W1C), and interrupt callback.
- **CLCD**: vsync at frame end, W1C status, `ENVID` control bit, reported
  `stopped` bit while disabled, and immediate soft-reset completion.
- **DSIM**: computed PLL/reset/HS-clock/ULPS/stop lane status, W1C `INTSRC`,
  immediate DSI read replies via a configurable `panel` callback (default
  `silent_panel`), read FIFO/FIFO-control empty flag, and packet tracing.
- **GuestFramebuffer**: raw byte copy of the boot framebuffer from guest
  physical memory; a fault leaves the destination untouched.
- **DisplayScanout**: reads layer registers through the memory bus, uses DART
  stream 0 translation once set up, draws 32-bit BGRA and 16-bit RGB565
  layers row by row across 4 KB device pages, composites later layers with
  premultiplied source-over, shows black while the CLCD is disabled, and
  falls back to the boot framebuffer when no layer is enabled.

## Simplifications / differences from Swift

- **Time and pacing are host-driven.** There is no guest clock model: the
  timer's tick source, `frame_ended()` calls for pipe/CLCD, and scanout
  refresh are all driven by the integrating platform. No real vsync timing,
  scanline progression, or panel refresh is emulated.
- **Only the register bits the drivers actually poll are modeled.** All other
  registers in each MMIO window are plain read/write storage. Notably: the
  system timer's unmodeled words are stored but never act; the watchdog
  counter never increments on its own; DART TLB ops complete instantly
  (no busy bit, no real invalidation); CLCD soft reset clears at once; DSIM
  PLL/lane transitions are instantaneous.
- **Out-of-range MMIO accesses are ignored** (return 0 / no side effect)
  instead of trapping as Swift would on an out-of-bounds array index.
- **DART translation failures return `std::nullopt`**; `display_scanout`
  leaves those pixel runs black (or transparent for blended layers) rather
  than faulting.
- **No real DART/TLB caching or stream IDs beyond 0–3**, no FLUSHTE page
  granularity, and no guest-visible TLB busy state.
- **DisplayPipe command parsing assumes well-formed firmware.** Malformed
  headers are parsed with the same simple loop as Swift; there is no FIFO
  overflow modelling or command validation. Trace callbacks format the same
  strings as Swift using `snprintf`.
- **Scanout supports only BGRA8 and RGB565 layers** at the boot framebuffer's
  dimensions; there is no scaling, rotation, YUV, palettized formats,
  planes/gamma/cursor, or panel-size clamping beyond the boot framebuffer.
  Source-over uses the same integer approximation as Swift. It assumes a
  little-endian host for direct 16/32-bit host-memory reads.
- **Fast-path pointer semantics differ from Swift.** Swift's
  `fastPathRegion(for:)` returns a pointer to the region base, so its scanout
  adds `(physical - regionBaseAddress)`. The C++ `MemoryBus::FastPathRegion`
  in `memory.h` already returns a pointer offset to the requested address,
  so `host_address()` returns `region.pointer` directly. Do not re-add the
  offset when integrating.
- **GuestFramebuffer always copies `width * height * 4` bytes** and does no
  format conversion, matching Swift's "stay honest about guest pixels"
  stance. `FramebufferSource::current_frame()` is the convenient owner of the
  destination buffer.
- Callbacks are optional: empty `std::function` values are simply not called
  (Swift's closures were required), which keeps standalone tests simple.
