// Standalone assert-based tests for the interrupt/display/timer/DART port.
// Build with g++ -std=c++17 -Icpp/... and link the corresponding .cpp files.
#include "interrupts/pl192.h"
#include "timers/timer.h"
#include "timers/watchdog.h"
#include "platform/dart.h"
#include "platform/display.h"
#include "display/guest_framebuffer.h"
#include "display/display_scanout.h"

#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <vector>

using namespace podium::emulator;

static void test_pl192() {
    bool irq = false;
    bool fiq = false;
    PL192InterruptController vic([&](bool i, bool f) { irq = i; fiq = f; });

    assert(PL192InterruptController::vic_count() == 4);
    assert(PL192InterruptController::vic_stride() == 0x10000u);
    assert(PL192InterruptController::window_length() == 0x40000u);

    // A line is invisible until enabled; interrupt-enable is write-1-to-set.
    vic.set_line(5, true);
    assert(vic.read_register(0x000) == 0);
    assert(!irq);
    vic.write_register(1u << 5, 0x010);
    assert(vic.read_register(0x000) == (1u << 5));
    assert(vic.read_register(0x004) == 0);
    assert(irq && !fiq);

    // VICADDRESS hands out the highest-priority pending line and masks
    // equal-or-lower priorities until the end-of-interrupt write.
    vic.write_register(0x1234u, 0x100 + 5 * 4);
    vic.write_register(3u, 0x200 + 5 * 4);
    assert(vic.read_register(0x100 + 5 * 4) == 0x1234u);
    assert(vic.read_register(0x200 + 5 * 4) == 3u);
    assert(vic.read_register(0xF00) == 0x1234u);
    assert(vic.read_register(0xF00) == 0x1234u); // still in service
    vic.write_register(0, 0xF00);
    assert(vic.read_register(0xF00) == 0x1234u); // last address retained

    // Software interrupts and the interrupt-enable clear register.
    vic.write_register(1u << 9, 0x018);
    vic.write_register(1u << 9, 0x010);
    assert(vic.read_register(0x008) == ((1u << 5) | (1u << 9)));
    vic.write_register(1u << 5, 0x014);
    assert(vic.read_register(0x010) == (1u << 9));
    vic.write_register(1u << 9, 0x01C);
    assert(vic.read_register(0x000) == 0);
    assert(!irq);

    // FIQ selection on VIC2 (line 70 = VIC2 bit 6).
    const uint32_t vic2 = 2 * PL192InterruptController::vic_stride();
    vic.set_line(70, true);
    vic.write_register(1u << 6, vic2 + 0x00C); // select FIQ
    vic.write_register(1u << 6, vic2 + 0x010); // enable
    assert(vic.read_register(vic2 + 0x004) == (1u << 6));
    assert(vic.read_register(vic2 + 0x000) == 0);
    assert(fiq);
    vic.write_register(0, vic2 + 0x00C);
    assert(!fiq);

    // Daisy chain: VIC0's priority-daisy slot lets VIC1's line win.
    irq = false;
    PL192InterruptController chain([&](bool i, bool) { irq = i; });
    const uint32_t vic1 = PL192InterruptController::vic_stride();
    chain.set_line(0, true);
    chain.write_register(1u << 0, 0x010);
    chain.write_register(15u, 0x200); // VIC0 line 0: lowest priority
    chain.write_register(0xAAAAu, 0x100);
    chain.set_line(32, true);
    chain.write_register(1u, vic1 + 0x010);
    chain.write_register(1u, vic1 + 0x200); // VIC1 line 0: high priority
    chain.write_register(0xBBBBu, vic1 + 0x100);
    chain.write_register(1u, 0x028); // VIC0 daisy priority 1
    assert(irq);
    assert(chain.read_register(0xF00) == 0xBBBBu);
    // Both VICs now have the daisy priority in service, so nothing is
    // deliverable until their VICADDRESS writes pop the stack.
    assert(!irq);
    chain.write_register(0, vic1 + 0xF00);
    chain.write_register(0, 0xF00);
    assert(irq);

    // Software priority mask and protection are 16-bit / 1-bit fields.
    PL192InterruptController masked([](bool, bool) {});
    masked.write_register(0xFFFFFFFFu, 0x024);
    assert(masked.read_register(0x024) == 0xFFFFu);
    masked.write_register(0xFFFFFFFFu, 0x020);
    assert(masked.read_register(0x020) == 1u);

    // PL192 identification registers.
    assert(vic.read_register(0xFE0) == 0x92u);
    assert(vic.read_register(0xFE4) == 0x11u);
    assert(vic.read_register(0xFE8) == 0x04u);
    assert(vic.read_register(0xFEC) == 0x00u);
    assert(vic.read_register(0xFF0) == 0x0Du);
    assert(vic.read_register(0xFF4) == 0xF0u);
    assert(vic.read_register(0xFF8) == 0x05u);
    assert(vic.read_register(0xFFC) == 0xB1u);
}

static void test_timer() {
    uint64_t tick = 0x00000001'12345678ull;
    int deadline_changes = 0;
    bool line = false;
    S5L8930XTimer timer([&] { return tick; },
                        [&] { ++deadline_changes; },
                        [&](bool value) { line = value; });

    assert(S5L8930XTimer::window_offset_in_pmgr() == 0x2000u);
    assert(S5L8930XTimer::window_length() == 0x20u);
    assert(S5L8930XTimer::interrupt_line() == 6);
    assert(timer.read_register(0x00) == 0x12345678u);
    assert(timer.read_register(0x04) == 1u);

    // One-shot countdown saturates at UInt32.max and counts down in ticks.
    timer.write_register(100, 0x08);
    assert(timer.event_deadline_tick().value() == tick + 100);
    assert(deadline_changes == 1);
    assert(timer.read_register(0x08) == 100);
    tick += 40;
    assert(timer.read_register(0x08) == 60);
    timer.write_register(0xFFFFFFFFu, 0x08);
    assert(timer.read_register(0x08) == 0xFFFFFFFFu);

    // Arm a real expiry.
    timer.write_register(100, 0x08);
    tick += 40;
    tick += 59;
    timer.advance_to_tick(tick);
    assert(timer.event_deadline_tick().has_value());
    assert(timer.read_register(0x08) == 1);
    ++tick;
    timer.advance_to_tick(tick);
    assert(!timer.event_deadline_tick().has_value());
    assert(timer.read_register(0x08) == 0);
    assert(timer.read_register(0x10) == 2); // expired, interrupt disabled
    assert(!line);

    // Enabling with a stale expiry asserts the line; bit 1 clears it.
    timer.write_register(1, 0x10);
    assert(line);
    assert(timer.read_register(0x10) == 3);
    timer.write_register(3, 0x10);
    assert(!line);
    assert(timer.read_register(0x10) == 1);

    // Registers outside the modeled set keep plain storage.
    timer.write_register(0xDEADBEEFu, 0x14);
    assert(timer.read_register(0x14) == 0xDEADBEEFu);
    timer.write_register(0, 0x00); // writes to the counter are ignored
    assert(timer.read_register(0x00) == static_cast<uint32_t>(tick));
}

static void test_watchdog() {
    int resets = 0;
    S5L8930XWatchdog watchdog;
    watchdog.on_reset = [&] { ++resets; };

    assert(S5L8930XWatchdog::window_offset_in_pmgr() == 0x2020u);
    assert(S5L8930XWatchdog::window_length() == 0x10u);

    watchdog.write_register(5, 0x04); // reset count
    watchdog.write_register(8, 0x0C); // interrupt enable only
    assert(resets == 0);
    assert(watchdog.read_register(0x0C) == 8);

    // Acknowledge bit is write-one-to-clear and always reads as zero.
    watchdog.write_register(2, 0x0C);
    assert(watchdog.read_register(0x0C) == 0);

    // With reset enabled, only counter >= reset count triggers a reset.
    watchdog.write_register(4, 0x0C);
    assert(resets == 0);
    watchdog.write_register(5, 0x00);
    assert(resets == 1);
    watchdog.write_register(5, 0x00);
    assert(resets == 2);
}

static void test_dart() {
    FlatPhysicalMemory memory(0x200000, 0x40000000);
    S5L8930XDART dart;

    assert(S5L8930XDART::window_length() == 0x2000u);
    assert(S5L8930XDART::stream_count() == 4);
    assert(S5L8930XDART::segment_count() == 64);

    // STEs are written through +0x08 and the TLB op register +0x00.
    dart.write_register(0x40001001u, 0x08);
    assert(dart.read_register(0x08) == 0x40001001u);
    dart.write_register((3u << 22) | 5u, 0x00); // stream 0, segment 3, write STE
    assert(dart.segment_table()[3] == 0x40001001u);
    assert(dart.has_segments(0));
    assert(!dart.has_segments(1));
    dart.write_register((3u << 22) | 4u, 0x00); // read STE back into +0x08
    assert(dart.read_register(0x08) == 0x40001001u);

    // Device 0x00C0.1234 -> STE 3 -> PTE 1 -> physical page 0x50000000.
    memory.write_word32(0x50000001u, 0x40001004);
    auto translated = dart.translate(0x00C01234u, 0, memory);
    assert(translated.has_value() && *translated == 0x50000234u);
    assert(!dart.translate(0x00401234u, 0, memory)); // segment 1 invalid
    assert(!dart.translate(0x00C01234u, 1, memory)); // other stream

    // A valid STE with an invalid PTE is not a translation either.
    memory.write_word32(0x50000000u, 0x40001004);
    assert(!dart.translate(0x00C01234u, 0, memory));

    // A full TLB flush is a no-op for the segment table here.
    dart.write_register(0x0FFFFF02u, 0x00);
    assert(dart.segment_table()[3] == 0x40001001u);
}

static void test_display_pipe() {
    bool irq = false;
    int traces = 0;
    S5L8930XDisplayPipe pipe([&](bool value) { irq = value; });
    pipe.trace_write = [&](const std::string&) { ++traces; };

    assert(S5L8930XDisplayPipe::window_length() == 0x7000u);
    assert(S5L8930XDisplayPipe::interrupt_enable() == 0x1028u);
    assert(S5L8930XDisplayPipe::interrupt_status() == 0x102Cu);
    assert(S5L8930XDisplayPipe::command_fifo() == 0x103Cu);
    assert(S5L8930XDisplayPipe::completed_command_id() == 0x1048u);

    // Swaps are counted only when a layer's buffer address changes.
    pipe.write_register(0x1111u, 0x4044);
    pipe.write_register(0x1111u, 0x4044);
    pipe.write_register(0x2222u, 0x5044);
    assert(pipe.swap_count() == 2);
    assert(pipe.read_register(0x4044) == 0x1111u);

    // A command is a header, then groups of (count << 16 | register) words.
    pipe.write_register(0x80000000u | (3u << 16) | 0x55u, 0x103C);
    assert(pipe.read_register(0x1048) == 0); // not applied until vblank
    pipe.write_register((2u << 16) | 0x4040u, 0x103C);
    pipe.write_register(1u, 0x103C);
    pipe.write_register(0x3333u, 0x103C); // writes layer-0 address +0x4044
    assert(pipe.read_register(0x4040) == 0);
    pipe.frame_ended();
    assert(pipe.read_register(0x4040) == 1u);
    assert(pipe.read_register(0x4044) == 0x3333u);
    assert(pipe.read_register(0x1048) == 0x55u);
    assert(pipe.swap_count() == 3);
    assert((pipe.read_register(0x102C) & (S5L8930XDisplayPipe::vblank()
                                        | S5L8930XDisplayPipe::command_done())) != 0);
    assert(traces >= 7);

    // Interrupt status is write-one-to-clear and gated by the enable mask.
    pipe.write_register(S5L8930XDisplayPipe::vblank(), 0x1028);
    pipe.frame_ended();
    assert(irq);
    pipe.write_register(S5L8930XDisplayPipe::vblank()
                        | S5L8930XDisplayPipe::command_done(), 0x102C);
    assert(pipe.read_register(0x102C) == 0);
    assert(!irq);

    // A zero-length command completes at the next frame without words.
    pipe.write_register(0x80000000u | 0x77u, 0x103C);
    pipe.frame_ended();
    assert(pipe.read_register(0x1048) == 0x77u);
}

static void test_clcd() {
    bool irq = false;
    S5L8930XCLCD clcd([&](bool value) { irq = value; });

    assert(S5L8930XCLCD::window_length() == 0x1000u);
    assert(S5L8930XCLCD::interrupt_status() == 0x68u);
    assert(S5L8930XCLCD::vsync() == 4u);
    assert(S5L8930XCLCD::control() == 0x50u);

    // Disabled CLCD reports "stopped"; enabling clears that bit.
    assert(clcd.read_register(0x50) == 2u);
    clcd.write_register(1u, 0x50);
    assert(clcd.read_register(0x50) == 1u);
    clcd.write_register(0, 0x50);
    assert(clcd.read_register(0x50) == 2u);

    // Soft reset bit is accepted but never reads back as set.
    clcd.write_register(1u << 8, 0x00);
    assert(clcd.read_register(0x00) == 0);

    clcd.frame_ended();
    assert((clcd.read_register(0x68) & 4u) != 0);
    assert(irq);
    clcd.write_register(4u, 0x68);
    assert(clcd.read_register(0x68) == 0);
    assert(!irq);
}

static void test_dsim() {
    S5L8930XDSIM dsim;
    assert(S5L8930XDSIM::window_length() == 0x1000u);
    assert(S5L8930XDSIM::is_read_request(0x04));
    assert(S5L8930XDSIM::is_read_request(0x14));
    assert(S5L8930XDSIM::is_read_request(0x24));
    assert(S5L8930XDSIM::is_read_request(0x06));
    assert(!S5L8930XDSIM::is_read_request(0x39));

    uint32_t status = dsim.read_register(0x00);
    assert((status & S5L8930XDSIM::pll_stable()) != 0);
    assert((status & S5L8930XDSIM::reset_done()) != 0);
    assert((status & S5L8930XDSIM::clock_lane_stop()) != 0);
    assert((status & S5L8930XDSIM::data_lanes_stop()) != 0);

    dsim.write_register(0x80000000u, 0x08);
    assert((dsim.read_register(0x00) & S5L8930XDSIM::high_speed_clock_ready()) != 0);
    dsim.write_register(0b0010u, 0x14); // clock lane ULPS
    status = dsim.read_register(0x00);
    assert((status & S5L8930XDSIM::clock_lane_ulps()) != 0);
    assert((status & S5L8930XDSIM::clock_lane_stop()) == 0);
    dsim.write_register(0b1000u, 0x14); // data lanes ULPS
    status = dsim.read_register(0x00);
    assert((status & S5L8930XDSIM::data_lanes_ulps()) != 0);
    assert((status & S5L8930XDSIM::data_lanes_stop()) == 0);

    // A DCS read is answered immediately by the silent panel.
    dsim.write_register(0x06u | (0x12u << 8) | (0x34u << 16), 0x34);
    assert((dsim.read_register(0x2C) & S5L8930XDSIM::read_data_done()) != 0);
    assert((dsim.read_register(0x44) & S5L8930XDSIM::read_fifo_empty()) == 0);
    assert(dsim.read_register(0x3C) == 0x21u);
    assert((dsim.read_register(0x44) & S5L8930XDSIM::read_fifo_empty()) != 0);
    assert(dsim.read_register(0x3C) == 0);

    // A custom panel and the trace hook see the packet parameters.
    std::string last_packet;
    dsim.trace_packet = [&](const std::string& line) { last_packet = line; };
    dsim.panel = [](uint8_t type, uint8_t data0, uint8_t data1) {
        return std::vector<uint32_t>{ type, data0, data1 };
    };
    dsim.write_register(0x04u | (0x11u << 8) | (0x22u << 16), 0x34);
    assert(last_packet.find("DSI packet type 04 data 11 22") != std::string::npos);
    assert(dsim.read_register(0x3C) == 4u);
    assert(dsim.read_register(0x3C) == 0x11u);
    assert(dsim.read_register(0x3C) == 0x22u);

    dsim.write_register(S5L8930XDSIM::read_data_done(), 0x2C); // W1C
    assert((dsim.read_register(0x2C) & S5L8930XDSIM::read_data_done()) == 0);
}

static void test_guest_framebuffer() {
    FlatPhysicalMemory memory(0x1000, 0x40000000);
    uint8_t pattern[16];
    for (size_t i = 0; i < sizeof(pattern); ++i) pattern[i] = static_cast<uint8_t>(i + 1);
    memory.write_bytes(pattern, sizeof(pattern), 0x40000000);

    GuestFramebuffer source(memory, 0x40000000, 2, 2);
    assert(source.pixel_width() == 2 && source.pixel_height() == 2);
    std::vector<uint8_t> frame = source.current_frame();
    assert(frame.size() == 16);
    assert(std::memcmp(frame.data(), pattern, 16) == 0);

    // An unbacked range leaves the destination untouched.
    GuestFramebuffer broken(memory, 0x50000000, 2, 2);
    std::vector<uint8_t> unchanged(16, 0xAA);
    broken.copy_current_frame(unchanged.data(), unchanged.size());
    for (uint8_t value : unchanged) assert(value == 0xAA);
    std::vector<uint8_t> short_buffer(8, 0xBB);
    source.copy_current_frame(short_buffer.data(), short_buffer.size());
    for (uint8_t value : short_buffer) assert(value == 0xBB);
}

static void test_display_scanout() {
    auto ram = std::make_shared<FlatPhysicalMemory>(0x200000, 0x40000000);
    auto pipe = std::make_shared<FlatPhysicalMemory>(0x7000, 0x89000000);
    auto clcd = std::make_shared<FlatPhysicalMemory>(0x1000, 0x89200000);
    std::vector<std::shared_ptr<MemoryBus>> regions = { ram, pipe, clcd };
    SegmentedMemoryBus bus(regions);

    const uint32_t kBoot = 0x40000000u;
    const uint32_t kLayer0 = 0x40000100u;
    const uint32_t kLayer1 = 0x40000200u;
    const uint32_t kPipe0 = 0x89004040u;
    const uint32_t kPipe1 = 0x89005040u;
    const uint32_t kClcdControl = 0x89200050u;

    uint32_t boot_pixels[4] = { 0x11223344u, 0x55667788u, 0x99AABBCCu, 0xDDEEFF00u };
    bus.write_bytes(reinterpret_cast<const uint8_t*>(boot_pixels), 16, kBoot);

    GuestFramebuffer boot(bus, kBoot, 2, 2);
    S5L8930XDART dart;
    DisplayScanout scanout(bus, dart, boot);
    assert(scanout.pixel_width() == 2 && scanout.pixel_height() == 2);
    assert(!scanout.is_lit()); // CLCD control is initially zero

    // The CLCD control word lives in the mapped CLCD region.
    bus.write_word32(1, kClcdControl);
    assert(scanout.is_lit());

    // No enabled layers: the boot framebuffer is passed through verbatim.
    std::vector<uint8_t> frame = scanout.current_frame();
    assert(std::memcmp(frame.data(), boot_pixels, 16) == 0);

    // Powered down: solid opaque black.
    bus.write_word32(0, kClcdControl);
    frame = scanout.current_frame();
    for (size_t i = 0; i < 4; ++i) {
        uint32_t pixel;
        std::memcpy(&pixel, frame.data() + i * 4, 4);
        assert(pixel == 0xFF000000u);
    }
    bus.write_word32(1, kClcdControl);

    // Layer 0: 32-bit BGRA, packed two pixels per row.
    bus.write_word32(1, kPipe0 + 0);
    bus.write_word32(kLayer0, kPipe0 + 4);
    bus.write_word32(8, kPipe0 + 8);
    bus.write_word32((2u << 16) | 2u, kPipe0 + 0x20);
    uint32_t layer0[4] = { 0x11223344u, 0x55667788u, 0x99AABBCCu, 0xDDEEFF00u };
    bus.write_bytes(reinterpret_cast<const uint8_t*>(layer0), 16, kLayer0);

    DisplayScanout::Layer l0 = scanout.layer(0);
    assert(l0.enabled() && l0.width == 2 && l0.height == 2);
    // The low six bits of the stride word are flags; 8 masks down to zero
    // and scanout falls back to width * bytes-per-pixel when stride is 0.
    assert(l0.stride == 0 && l0.bytes_per_pixel() == 4);
    assert(!scanout.layer(1).enabled());
    assert(scanout.active_layers().size() == 1);

    frame = scanout.current_frame();
    for (size_t i = 0; i < 4; ++i) {
        uint32_t pixel;
        std::memcpy(&pixel, frame.data() + i * 4, 4);
        assert(pixel == (layer0[i] | 0xFF000000u));
    }

    // Layer 1: RGB565, converted to BGRA8 and composited over layer 0.
    bus.write_word32(1u | (4u << 8), kPipe1 + 0);
    bus.write_word32(kLayer1, kPipe1 + 4);
    bus.write_word32(4, kPipe1 + 8);
    bus.write_word32((2u << 16) | 2u, kPipe1 + 0x20);
    uint16_t rgb565[4] = { 0xF800u, 0x07E0u, 0x001Fu, 0xFFFFu };
    bus.write_bytes(reinterpret_cast<const uint8_t*>(rgb565), 8, kLayer1);
    assert(scanout.layer(1).bytes_per_pixel() == 2);
    assert(scanout.active_layers().size() == 2);

    frame = scanout.current_frame();
    uint32_t expected565[4] = { 0xFFFF0000u, 0xFF00FF00u, 0xFF0000FFu, 0xFFFFFFFFu };
    for (size_t i = 0; i < 4; ++i) {
        uint32_t pixel;
        std::memcpy(&pixel, frame.data() + i * 4, 4);
        assert(pixel == expected565[i]);
    }

    // Semi-transparent layer 1 is composited with premultiplied source-over.
    uint32_t blend[4] = { 0x80FF0000u, 0x80FF0000u, 0x80FF0000u, 0x80FF0000u };
    bus.write_bytes(reinterpret_cast<const uint8_t*>(blend), 16, kLayer1);
    bus.write_word32(1, kPipe1 + 0); // back to 32-bit BGRA
    frame = scanout.current_frame();
    const uint32_t expected_blend[4] = {
        0xFFFF1921u, 0xFFFF3B43u, 0xFFFF5D65u, 0xFFFF7F00u
    };
    for (size_t i = 0; i < 4; ++i) {
        uint32_t pixel;
        std::memcpy(&pixel, frame.data() + i * 4, 4);
        assert(pixel == expected_blend[i]);
    }

    // With a DART set up, layer addresses go through stream 0 translation.
    bus.write_word32(0, kPipe1 + 0); // disable layer 1
    dart.write_register(0x40001001u, 0x08);
    dart.write_register((3u << 22) | 5u, 0x00); // STE 3 -> page table 0x40001000
    ram->write_word32(0x40000001u, 0x40001000); // PTE 0 -> physical 0x40000000
    bus.write_word32(0x00C00000u, kPipe0 + 4); // device address for segment 3
    frame = scanout.current_frame();
    for (size_t i = 0; i < 4; ++i) {
        uint32_t pixel;
        std::memcpy(&pixel, frame.data() + i * 4, 4);
        assert(pixel == (boot_pixels[i] | 0xFF000000u));
    }

    // An untranslatable device range leaves those pixels black.
    bus.write_word32(0x00400000u, kPipe0 + 4);
    frame = scanout.current_frame();
    for (size_t i = 0; i < 4; ++i) {
        uint32_t pixel;
        std::memcpy(&pixel, frame.data() + i * 4, 4);
        assert(pixel == 0xFF000000u);
    }
}

int main() {
    test_pl192();
    test_timer();
    test_watchdog();
    test_dart();
    test_display_pipe();
    test_clcd();
    test_dsim();
    test_guest_framebuffer();
    test_display_scanout();
    std::puts("test_interrupt_display: all tests passed");
    return 0;
}
