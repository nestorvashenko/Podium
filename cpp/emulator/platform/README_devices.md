# Ported S5L8930X platform devices

These C++ classes replace the Swift devices in `Podium/Emulator/Platform/`.
They live in `namespace podium::emulator`, derive from `MMIODevice`
(`read_register(offset)` / `write_register(value, offset)`) where the Swift
type did, and take Swift closure parameters as `std::function`. Offsets
passed to `read_register`/`write_register` are **window-relative**; wiring
them to physical addresses (including the `| 0x80000000` alias) is the
platform's job, via `MMIORegion`.

| Device (was) | Files | MMIO base / window | Interrupt line(s) |
|---|---|---|---|
| `S5L8930XGPIO` | `gpio.h/.cpp` | `0x3FA00000` / `0x1000` | `0x74` (`set_interrupt_line`) |
| `S5L8930XI2C` (i2c0) | `i2c.h/.cpp` | `0x03200000` / `0x1000` | `0x13` |
| `S5L8930XI2C` (i2c2) | `i2c.h/.cpp` | `0x03400000` / `0x1000` | `0x15` |
| `D1815PMU` | `i2c.h/.cpp` | I²C device at `0x74` (on i2c0) | — |
| `CS42L59Codec` | `i2c.h/.cpp` | I²C device at `0x4A` (on i2c0) | — |
| `S5L8930XSPI` (spi1) | `spi.h/.cpp` | `0x02100000` / `0x1000` | `0x1E` |
| `S5L8930XI2S` (i2s0) | `i2s.h/.cpp` | `0x04500400` / `0xC00` | — |
| `S5L8930XSWI` | `swi.h/.cpp` | `0x3F600000` / `0x1000` | — |
| `S5L8930XIOP` | `iop.h/.cpp` | `0x06300000` (alias `0x86300000`) / `0x1000` | — (not modeled) |
| `S5L8930XPowerManager` | `power_manager.h/.cpp` | `0x3F100000` / `0x6000` | — |
| `S5L8930XCDMA` channels | `cdma.h/.cpp` | `0x07000000` / `0x26000` | `0x30 + n`, n = channel |
| `S5L8930XCDMA::AESContexts` | `cdma.h/.cpp` | `0x07800000` / `0x9000` | — (via channels) |
| `MultitouchN1` | `multitouch.h/.cpp` | no MMIO — SPI slave device | ATN on GPIO 21 → IRQ `0x74` |

The system timer sits at PMGR `+0x2000` and the watchdog next to it; both
are separate devices/region and are **not** part of this port. The IOP's
registers are at child `0x06300000` (physical `0x86300000`), so both the
plain and aliased mappings need `MMIORegion`s.

## What is modeled

- **GPIO** — 192 configuration registers, per-block enable/disable/status
  (write-one-to-clear), pending-blocks register, level/edge interrupt modes
  (including level reassertion after ACK), five externally driven pins
  (menu/hold/volume up/volume down/touch ATN, all idle high), and
  `on_output_changed` for undriven pins (chip select / reset).
- **I²C** — target/register/count/FIFO/command/status registers, immediate
  transfers, done and NAK status bits, interrupt assert on completion and
  deassert when the handler writes status back. `I2CRegisterFile` provides
  256-byte wraparound storage; `D1815PMU` is a plain register file;
  `CS42L59Codec` strips the auto-increment bit and reports powered-down in
  register `0x38` when register `0x06` has both power-down bits set.
- **SPI** — enable/FIFO clears, config bits (IRQ, DMA, receive, transmit,
  counted), status FIFO levels, transmit/receive FIFOs, immediate full-duplex
  byte exchange through `SPISlave`, counted transfers and IRQ while bytes
  remain. `DMAEndpoint` methods (`dma_space`, `dma_push`, `dma_available`,
  `dma_pop`) let CDMA drive the FIFOs; `dma_request` calls back into CDMA's
  `pump_peripherals()`.
- **I²S** — plain storage with control bit 1 (channel idle) always reading 1.
- **SWI** — plain storage; writing the control register always clears the
  transaction-start/busy bit, so the driver's poll finishes immediately.
- **IOP** — plain storage plus the stop/run handshake: writing bit 4 sets
  "stopped" (bit 1 reads back set), writing bit 0 clears it.
- **Power manager** — plain storage; power-state registers
  `0x1010 + 4*index` (64 devices) mirror requested state bits `[3:0]` into
  actual-state bits `[7:4]` immediately.
- **CDMA** — global channel enable bits, channel CSR/DCR/DAR/DBR/MAR/CAR,
  write-one-to-clear error/done status, pause/abort/start semantics,
  interrupt generation on `0x30 + n`, 32-byte command-chain walking,
  memory-to-memory paired transfers (odd source → even sink), AES-128/192/256
  ECB/CBC using OpenSSL EVP with the same whole-block/no-padding rules and
  trailing bytes copied through, AES context register file with channel
  filter, custom-key/IV selection and UID/GID stand-in key, and byte-wise
  peripheral DMA through `DMAEndpoint` with re-entrant pump protection.
- **MultitouchN1** — full SPI protocol state machine: bootloader (HBPP)
  handshake and register read/write, firmware download acknowledgement,
  execute, Zephyr2 16-byte packet framing and checksums, `E1`–`E7` commands,
  report storage, pipelined `EA`/`EB` frame reads with ATN announce/collect,
  one-finger path frames (24-byte header + 28-byte record, 15x10 sensor,
  5000x7500 surface), and reset-to-bootloader.

## What is *not* ported (deliberate gaps)

- **I²C**: no bus timing, clock stretching, repeated starts, 10-bit
  addressing, or per-device behaviour beyond the two register files above.
  The controller has no real FIFO semantics beyond one `0x20` byte queue and
  a one-byte register address.
- **SPI**: real clock mode/polarity, baud rate, burst/DMA requests other than
  the immediate byte-at-a-time path, and error status are not modeled.
  Chip select is a GPIO output in the platform, not a SPI register.
- **I²S/SWI**: no audio path, clocks or backlight device behind the wire;
  register storage is all there is (that is what the guest driver needs).
- **IOP**: the ARM7 core and its firmware are not emulated — only the
  stop/run handshake is, exactly as in the Swift source.
- **Power manager**: no real power sequencing, clock gating, thermal or
  reset/watchdog behaviour. Timer registers are handled by a different
  device and must be mapped ahead of this window.
- **CDMA**: only the memory-to-memory and peripheral FIFO paths. Real DMA
  chaining/filtering hardware, error injection, scatter/gather corner cases,
  and the fused UID/GID keys are absent — UID/GID (and unknown-key) cases
  use the fixed stand-in key string from the Swift code. Timing is
  instantaneous, and AES is done in software via OpenSSL rather than by a
  hardware accelerator.
- **MultitouchN1**: no real capacitive sensing or firmware payload — only
  the bootloader/firmware protocol and one synthetic finger. Velocity is
  computed from the guest-supplied millisecond timestamp, contact geometry
  is a fixed typical fingertip, and multi-touch beyond a single path ID is
  not generated. Long `E7` replies inherit the Swift truncation to the
  first 14 body bytes.
- General: no host wall-clock time, no threading, no Apple frameworks or
  Foundation. Logging hooks are `std::function<void(const std::string&)>`
  and are optional (no-op when unset). I²C devices are held with
  `std::shared_ptr`; SPI slaves and DMA endpoints are non-owning raw
  pointers, so the owner must keep them alive for the device's lifetime.

`cpp/tests/test_platform_devices.cpp` is a standalone `assert`-based test
covering the Swift test cases (GPIO edge/level interrupts, I²C PMU round trip
and NAK, SPI counted transfers and DMA, I²S/SWI/IOP/PMGR handshakes, CDMA's
NIST AES vector and UID round trip, and the multitouch frame protocol). It
is built and linked separately from CMake by whoever integrates the port;
it needs `cpp/emulator/memory.cpp` and `-lcrypto`.
