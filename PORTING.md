# Podium: Swift → C++ port

This document tracks the portable C++ rewrite of the iOS-only Swift app.
The C++ tree lives in `cpp/` and is built with CMake. The original Swift/Xcode
project is kept **as a reference** until the C++ port reaches parity; it is not
used by the CMake build.

## Goal

- No Swift, no Foundation/UIKit/SwiftUI/Metal/Compression/CommonCrypto.
- One codebase for Linux, macOS and Windows (SDL2 + SDL2_ttf frontend).
- Interpreter-first: the Swift JIT/DBT backends emit AArch64 host code and depend
  on iOS/macOS-specific JIT entitlements, so they cannot run on x86 PCs. The C++
  port deliberately boots through the interpreter. See "Known gaps".

## Build

Dependencies: a C++17 compiler, CMake ≥ 3.16, OpenSSL, zlib, libcurl (network
features degrade gracefully without it), SDL2 and SDL2_ttf (frontend only).

```sh
cmake -S . -B build -DBUILD_TESTS=ON -DBUILD_FRONTEND=ON
cmake --build build -j
ctest --test-dir build --output-on-failure
./build/podium --ipsw /path/to/iPod4,1_6.1.6_10B500_Restore.ipsw
```

Drag-and-drop an IPSW onto the window also works. The frontend controls:
mouse clicks/touch in the guest display, `Home`/`F1`/`PageUp`/`PageDown`
for the hardware buttons.

## Architecture

```
cpp/shared/       value types, byte helpers, logging, errors (was Podium/Shared)
cpp/platform/     cross-platform paths, file IO, HTTP (curl), JSON, plist
                  (XML + binary), streaming ZIP reader (was Foundation APIs)
cpp/emulator/     memory bus, ARMv7 CPU core, decoders, MMU, boot helpers,
                  platform devices, interrupts, timers, display, session
cpp/firmware/     firmware containers, crypto, device tree, parsers, download,
                  models, storage and root-filesystem tooling
cpp/app/          UI-independent EmulatorCore replacement
cpp/ui/           SDL2 frontend (replaces SwiftUI/UIKit/Metal)
cpp/tests/        standalone assert-based tests (no framework)
```

## Port status

Ported at the start of the rewrite (existing `cpp/` tree):

- Shared helpers: hex encoding, `Data` byte reading, bit helpers, logging,
  appearance/device catalogs, `FriendlyError`, byte-count formatting.
- Memory: `MemoryBus`, `FlatPhysicalMemory` (mmap + shared file mappings),
  `MMIORegion`, `SegmentedMemoryBus`, `MemoryAccessError`.
- CPU: CPSR, registers, ALU, conditions, ARM/Thumb instruction types and
  decoders, CP15, ARMv7 MMU, interpreter core, boot args, guest memory layout,
  Mach-O loader.
- Firmware: Apple LZSS, IMG3 container, AES-256-CBC, device-tree memory map
  and patcher.

Added during this rewrite:

- Platform foundation: paths/IO, libcurl HTTP client, JSON and XML/binary
  plist readers, streaming ZIP/IPSW reader using zlib.
- Common contracts: input events/controllers, framebuffer source,
  emulator status types.
- CPU completion: VFP data processing and register transfers, NEON
  data-processing/structure loads/stores, ARM media/DSP instructions, SVC
  accommodation sentinel, and the extended decoder for the previously
  unsupported opcode spaces.
- Emulator: all S5L8930X platform devices, PL192 interrupt controller,
  timers/watchdog, display pipe/CLCD/DSIM/DART, DART-translated scanout,
  boot orchestration, session on its own thread, app core.
- Firmware: models, IPSW parsing, download pipeline and firmware library;
  HFS+ volume reader/writer, UDIF/encrcdsa images, decmpfs, code-signature
  page hashes, the root-filesystem recipe and preparer, artwork tiling.
- Frontend: SDL2 window, framebuffer texture, touch/mouse/keyboard input,
  status, boot progress and log panels.

See the README files inside each `cpp/` subtree for per-module notes.

## Known gaps

These are not accidental omissions; each needs a separate design decision:

1. **JIT/DBT (`Podium/Emulator/CPU/{JIT,DBT}`)** — AArch64-only host code
   generation. A cross-platform port needs either a new x86-64 backend or an
   interpreter-only build (current choice). The C native bridge
   (`PodiumJIT.c`, StikDebug/`vm_remap`/`MAP_JIT`) has no non-Apple equivalent.
2. **Accelerations (`KernelAcceleration`, `QuartzCoreAcceleration`)** —
   depend on registering native snippets into the DBT engine. With no DBT,
   these stay interpreter paths.
3. **Metal rendering** — replaced by an SDL2 texture; there is no pixel-identical
   shader parity.
7. **Host AArch64** — the Swift DBT emits AArch64 (`A64Assembler`, `BlockEmitter`).
   Here we use the cross-platform **dynarmic A32 JIT** (`cpp/emulator/jit/`),
   which on this host gives ~20–35x interpreter speed (~16M guest
   instructions/s, measured with a 13M IPSW).
4. **Remaining interpreter gaps** — VFPv4 fused multiply-add, half-precision
   and fixed-point conversions, generic coprocessor space and some Thumb-2
   instructions still terminate as `UnsupportedInstruction` rather than being
   executed. See `cpp/emulator/README_emulator.md`.
5. **Root filesystem extras** — guest-file staging, `.deb`/IPA installers,
   user-image migration, hardlink/symlink resolution and some HFS+ B-tree
   node types are not ported. See `cpp/firmware/rootfs/README_*`.
6. **Boot is not complete** — with a real IPSW the machine now executes
   millions of guest instructions instead of halting on the first page fault,
   but it has not been run all the way to the lock screen. The boot is slow
   (interpreted, ~450k guest instructions/s on this host versus the Swift
   JIT/DBT path) and JIT-specific guest accelerations are absent.

The Swift/Xcode sources are still present for reference; the CMake build never
compiles them.

## Windows (D3D / Vulkan / OpenGL)

Готовый билд уже лежит: `C:\Users\nestor\Downloads\podium.exe` (и `podium-win/` с остальными целями).

- **Запуск приложения** (из `C:\Users\nestor\Downloads`):
  `podium.exe --ipsw C:\Users\nestor\Downloads\iPod4,1_6.1.6_10B500_Restore.ipsw`
  (или `--tui` без окна, `--renderer d3d11`; `--help` — справка).
- **Тесты** (19 штук):
  `cd C:\Users\nestor\Downloads\podium-win && for %f in (test_*.exe) do %f`
  Или каждый .exe запускается отдельно из cmd/PowerShell; PE-бинарники не запускаются из WSL-bash.
- MinGW кладёт `libgcc_s_dw2-1.dll`, `libstdc++-6.dll`, `libwinpthread-1.dll` рядом
  с бинарниками — они уже в `C:\Users\nestor\Downloads\`.
- **SDL2 для Windows** собран из исходников в `/tmp/opencode/sdl-win-prefix`; SDL2_ttf
  для MinGW нет в системе — шрифты в фронтенде работают с ним необязательно (код есть,
  `cpp/ui/README_ui.md`).

The core (`podium_core`) is platform-portable: `cpp/platform/portable_os.h`
shims the POSIX APIs the memory mapper uses (`mmap` → `VirtualAlloc`,
`msync` → `FlushViewOfFile`, `pthread_mutex_t` → `SRWLOCK`) when
`_WIN32`/`PODIUM_WIN32` is defined.

- **Build with MinGW** (or MSVC): `cmake -G "MinGW Makefiles" -DCMAKE_PREFIX_PATH=...`
  — the core + tests build as-is. See `Win32` notes in `cpp/emulator/memory.h`.
- **Graphics**: the SDL2 frontend picks the driver through
  `Sdl2Frontend::Options.renderer` or `--renderer`.
  - `--renderer d3d11` → `SDL_HINT_RENDER_DRIVER=direct3d11` (Windows'
    native default and usually the fastest on WSL→Windows).
  - `--renderer opengles2` → needs ANGLE installed and its EGL library
    visible to SDL; `SDL_VIDEO_EGL_LIBRARY` can point to it.
  - `--renderer vulkan` is accepted as a name for a future SDL2/Vulkan
    driver. A dedicated native Vulkan backend would be new code (SDL2
    currently has a "vulkan" video driver but no window/CPU integration);
    Out of scope for a first pass, flagged in `cpp/ui/README_ui.md`.
- On WSL2: prefer the Windows GPU — set `DISPLAY` via a native X server or
  use the built-in WSLg desktop; our measured fastest guest speed is the
  dynarmic JIT path (on the spot of ~16M instr/s).

## Validation against a real IPSW

Checked with `iPod4,1_6.1.6_10B500_Restore.ipsw` (848 MB):

- IPSW parsing: manifest read correctly (iOS 6.1.6 / 10B500, `iPod4,1`,
  compatible), 28 ZIP entries enumerated.
- Boot pipeline: root filesystem built and staged under
  `~/.local/share/podium/VirtualDevices/iPod4,1/10B500/user.hfs`, kernel
  (13,053,952 bytes) and device tree (62,556 bytes) extracted and decrypted.
- Emulation: after fixing HFS+ decmpfs attribute sizes (big-endian, as in
  TN1150) and implementing real Data/Prefetch Abort entry in the interpreter,
  the guest runs continuously (~9M retired instructions in 20 s) instead of
  halting at 83k instructions.

Two bugs found and fixed during this validation:

- `HFSPlusAttributeRecord::inline_data()` read `attrSize` little-endian;
  the C++ test fixture was corrected to big-endian as well.
- `KernelcacheExtractor` / `DeviceTreeExtractor` constructed a placeholder
  `IMG3Container` from an empty buffer *before* the `try`, so every extract
  reported "shorter than a valid IMG3 header". Both now construct it from
  the actual ZIP entry inside the `try`.

## Testing

Every module ships standalone `assert`-based tests under `cpp/tests/` (19
targets), so `ctest` works on headless Linux CI without XCTest or an iOS
simulator. A clean build of the core and all tests currently passes 19/19.
