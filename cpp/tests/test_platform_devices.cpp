// Standalone tests for the ported S5L8930X platform devices.
// Mirrors PodiumTests/Platform/S5L8930X{GPIO,I2C,IOP,SWI,PowerManager,CDMA}Tests.swift
// and the MultitouchN1SPI protocol traces. No test framework required.
//
// Build example:
//   g++ -std=c++17 -Icpp/shared -Icpp/emulator -Icpp/emulator/platform -Icpp/platform
//       cpp/tests/test_platform_devices.cpp cpp/emulator/memory.cpp
//       cpp/emulator/platform/gpio.cpp cpp/emulator/platform/i2c.cpp
//       cpp/emulator/platform/spi.cpp cpp/emulator/platform/i2s.cpp
//       cpp/emulator/platform/swi.cpp cpp/emulator/platform/iop.cpp
//       cpp/emulator/platform/power_manager.cpp cpp/emulator/platform/cdma.cpp
//       cpp/emulator/platform/multitouch.cpp -lcrypto -o /tmp/test_platform_devices

#include "cdma.h"
#include "gpio.h"
#include "i2c.h"
#include "iop.h"
#include "i2s.h"
#include "memory.h"
#include "multitouch.h"
#include "power_manager.h"
#include "spi.h"
#include "swi.h"

#include <algorithm>
#include <cassert>
#include <cstdint>
#include <iostream>
#include <map>
#include <memory>
#include <vector>

using namespace podium::emulator;

namespace {

std::vector<uint32_t> words(const std::vector<uint8_t>& bytes) {
    std::vector<uint32_t> result;
    for (size_t i = 0; i + 3 < bytes.size(); i += 4) {
        result.push_back(static_cast<uint32_t>(bytes[i])
                         | (static_cast<uint32_t>(bytes[i + 1]) << 8)
                         | (static_cast<uint32_t>(bytes[i + 2]) << 16)
                         | (static_cast<uint32_t>(bytes[i + 3]) << 24));
    }
    return result;
}

void test_gpio() {
    // AppleM68Buttons' either-edge setup: press and release both interrupt.
    bool line = false;
    S5L8930XGPIO gpio([&](bool asserted) { line = asserted; });
    const uint32_t hold = S5L8930XGPIO::Pin::HOLD;
    gpio.write_register(0xFFFFFFFFu, S5L8930XGPIO::STATUS_BASE);
    gpio.write_register(0x20Cu, hold * 4);
    gpio.write_register(1u << hold, S5L8930XGPIO::ENABLE_BASE);
    assert((gpio.read_register(hold * 4) & 1u) == 1u);
    assert(!line);
    gpio.set_input_level(false, static_cast<int>(hold));
    assert(line);
    assert(gpio.read_register(S5L8930XGPIO::PENDING) == 1u);
    assert(gpio.read_register(S5L8930XGPIO::STATUS_BASE) == (1u << hold));
    gpio.write_register(1u << hold, S5L8930XGPIO::STATUS_BASE);
    assert(!line);
    assert((gpio.read_register(hold * 4) & 1u) == 0u);
    gpio.set_input_level(true, static_cast<int>(hold));
    assert(line);

    // A disabled pin latches status but does not assert the line.
    bool line2 = false;
    S5L8930XGPIO gpio2([&](bool asserted) { line2 = asserted; });
    gpio2.write_register(0x20Cu, 0);
    gpio2.set_input_level(false, S5L8930XGPIO::Pin::MENU);
    assert(!line2);
    assert(gpio2.read_register(S5L8930XGPIO::STATUS_BASE) == 1u);
    gpio2.write_register(1u, S5L8930XGPIO::ENABLE_BASE);
    assert(line2);
    gpio2.write_register(1u, S5L8930XGPIO::DISABLE_BASE);
    assert(!line2);

    // Touch controller: falling edge only.
    bool line3 = false;
    S5L8930XGPIO gpio3([&](bool asserted) { line3 = asserted; });
    const uint32_t pin = S5L8930XGPIO::Pin::TOUCH_INTERRUPT;
    gpio3.write_register(0x20Au, pin * 4);
    gpio3.write_register(1u << pin, S5L8930XGPIO::ENABLE_BASE);
    gpio3.set_input_level(false, static_cast<int>(pin));
    assert(line3);
    gpio3.write_register(1u << pin, S5L8930XGPIO::STATUS_BASE);
    gpio3.set_input_level(true, static_cast<int>(pin));
    assert(!line3);

    // Level-low interrupt reasserts until the level changes.
    bool line4 = false;
    S5L8930XGPIO gpio4([&](bool asserted) { line4 = asserted; });
    const uint32_t volume_up = S5L8930XGPIO::Pin::VOLUME_UP;
    gpio4.write_register(0x206u, volume_up * 4);
    gpio4.write_register(1u << volume_up, S5L8930XGPIO::ENABLE_BASE);
    gpio4.set_input_level(false, static_cast<int>(volume_up));
    gpio4.write_register(1u << volume_up, S5L8930XGPIO::STATUS_BASE);
    assert(line4);
    gpio4.set_input_level(true, static_cast<int>(volume_up));
    gpio4.write_register(1u << volume_up, S5L8930XGPIO::STATUS_BASE);
    assert(!line4);

    // Undriven pins are storage; output level changes are reported.
    bool line5 = false;
    int output_pin = -1;
    bool output_level = false;
    S5L8930XGPIO gpio5([&](bool asserted) { line5 = asserted; });
    gpio5.on_output_changed = [&](int p, bool level) { output_pin = p; output_level = level; };
    gpio5.write_register(0x206u, 11 * 4);
    gpio5.write_register(1u << 11, S5L8930XGPIO::ENABLE_BASE);
    assert(!line5);
    gpio5.write_register(0x3u, 140 * 4);
    assert(gpio5.read_register(140 * 4) == 0x3u);
    assert(output_pin == 140 && output_level);
    assert(!line5);
}

void test_i2c() {
    bool line = false;
    S5L8930XI2C i2c([&](bool asserted) { line = asserted; });
    D1815PMU pmu;
    i2c.attach(&pmu, D1815PMU::ADDRESS);

    auto start = [&](uint8_t address, uint8_t reg, int count,
                     const std::vector<uint8_t>& data = {}) {
        i2c.write_register(address, 0x00);
        i2c.write_register(reg, 0x10);
        i2c.write_register(static_cast<uint32_t>(count), 0x18);
        for (uint8_t byte : data) i2c.write_register(byte, 0x20);
        i2c.write_register(data.empty() ? 4u : 5u, 0x24);
    };
    auto acknowledge = [&]() {
        uint32_t status = i2c.read_register(0x0C);
        i2c.write_register(status, 0x0C);
        return status;
    };

    start(D1815PMU::ADDRESS, 0x50, 3, {0x11, 0x22, 0x33});
    assert(line);
    assert(acknowledge() == S5L8930XI2C::STATUS_DONE);
    assert(!line);
    assert(pmu.registers[0x50] == 0x11 && pmu.registers[0x51] == 0x22 && pmu.registers[0x52] == 0x33);

    start(D1815PMU::ADDRESS, 0x51, 2);
    assert(acknowledge() == S5L8930XI2C::STATUS_DONE);
    assert(i2c.read_register(0x20) == 0x22);
    assert(i2c.read_register(0x20) == 0x33);

    // No device at 0x4A here: NAK, and the interrupt clears on write-back.
    start(0x4A, 0, 1);
    assert(line);
    assert(acknowledge() == S5L8930XI2C::STATUS_NOT_ACKNOWLEDGED);
    assert(!line);

    // CS42L59: bit 7 of the register address is auto-increment, and status
    // reports powered-down once both power-down bits of register 6 are set.
    CS42L59Codec codec;
    i2c.attach(&codec, CS42L59Codec::ADDRESS);
    start(CS42L59Codec::ADDRESS, 0x86, 1, {0x03});
    assert(acknowledge() == S5L8930XI2C::STATUS_DONE);
    assert(codec.registers[0x06] == 0x03);
    start(CS42L59Codec::ADDRESS, 0xB8, 1);
    assert(acknowledge() == S5L8930XI2C::STATUS_DONE);
    assert((i2c.read_register(0x20) & 0x08u) != 0);
    i2c.detach(CS42L59Codec::ADDRESS);
}

struct LoopbackSlave : SPISlave {
    bool selected = false;
    void chip_select_changed(bool value) override { selected = value; }
    uint8_t exchange(uint8_t byte) override { return static_cast<uint8_t>(~byte); }
};

void test_spi() {
    bool line = false;
    S5L8930XSPI spi([&](bool asserted) { line = asserted; });
    LoopbackSlave slave;
    spi.slave = &slave;
    std::vector<std::pair<uint8_t, uint8_t>> trace;
    spi.trace_exchange = [&](uint8_t sent, uint8_t received) { trace.emplace_back(sent, received); };

    spi.write_register(1u, S5L8930XSPI::CONTROL); // enable
    const uint32_t config = S5L8930XSPI::CONFIG_INTERRUPT | S5L8930XSPI::CONFIG_RECEIVE
                          | S5L8930XSPI::CONFIG_TRANSMIT | S5L8930XSPI::CONFIG_COUNTED;
    spi.write_register(3u, S5L8930XSPI::TRANSMIT_COUNT);
    spi.write_register(0x12u, S5L8930XSPI::TRANSMIT_DATA);
    spi.write_register(0x34u, S5L8930XSPI::TRANSMIT_DATA);
    spi.write_register(0x56u, S5L8930XSPI::TRANSMIT_DATA);
    spi.write_register(config, S5L8930XSPI::CONFIG); // starts the counted transfer
    assert(trace.size() == 3);
    assert(trace[0].first == 0x12 && trace[0].second == 0xED);
    assert(line);
    assert(((spi.read_register(S5L8930XSPI::STATUS) >> 11) & 0x1Fu) == 3u);
    for (uint8_t expected : {uint8_t(0xED), uint8_t(0xCB), uint8_t(0xA9)}) {
        assert(spi.read_register(S5L8930XSPI::RECEIVE_DATA) == expected);
    }
    assert(!line);

    // DMA path through the same flow control.
    trace.clear();
    spi.write_register(S5L8930XSPI::CONFIG_INTERRUPT | S5L8930XSPI::CONFIG_TRANSMIT
                       | S5L8930XSPI::CONFIG_RECEIVE, S5L8930XSPI::CONFIG);
    assert(spi.dma_space() == S5L8930XSPI::FIFO_DEPTH);
    spi.dma_push(0x34);
    assert(spi.dma_available() == 1);
    assert(spi.dma_pop() == 0xCB);
    assert(spi.dma_available() == 0);
    slave.chip_select_changed(true);
    assert(slave.selected);
    slave.chip_select_changed(false);
    assert(!slave.selected);
}

void test_simple_devices() {
    S5L8930XI2S i2s;
    i2s.write_register(0, 0);
    assert(i2s.read_register(0) == S5L8930XI2S::CONTROL_CHANNEL_IDLE);
    i2s.write_register(0x1234u, 0x10);
    assert(i2s.read_register(0x10) == 0x1234u);

    S5L8930XSWI swi;
    swi.write_register(0xA5u, 0x18);
    swi.write_register(1u, S5L8930XSWI::CONTROL_REGISTER);
    assert((swi.read_register(S5L8930XSWI::CONTROL_REGISTER) & 1u) == 0);
    assert(swi.read_register(0x18) == 0xA5u);
    swi.write_register(0x301u, S5L8930XSWI::CONTROL_REGISTER);
    assert(swi.read_register(S5L8930XSWI::CONTROL_REGISTER) == 0x300u);

    S5L8930XIOP iop;
    iop.write_register(1u << 4, S5L8930XIOP::CONTROL_REGISTER);
    assert((iop.read_register(S5L8930XIOP::CONTROL_REGISTER) & (1u << 1)) != 0);
    iop.write_register(1u, S5L8930XIOP::CONTROL_REGISTER);
    assert((iop.read_register(S5L8930XIOP::CONTROL_REGISTER) & (1u << 1)) == 0);
    assert((iop.read_register(S5L8930XIOP::CONTROL_REGISTER) & 1u) == 1u);
    iop.write_register(0x40123000u, 0x110);
    assert(iop.read_register(0x110) == 0x40123000u);

    S5L8930XPowerManager pmgr;
    const uint32_t offset = 0x1010 + 5 * 4;
    pmgr.write_register(0x010Fu, offset);
    const uint32_t value = pmgr.read_register(offset);
    assert((value & 0xFu) == 0xFu);
    assert(((value >> 4) & 0xFu) == 0xFu);
    assert(((value ^ (value >> 4)) & 0xFu) == 0);
    pmgr.write_register(0x4u, offset);
    assert((pmgr.read_register(offset) & 0xFFu) == 0x44u);
    pmgr.write_register(0xDEADBEEFu, 0x40);
    assert(pmgr.read_register(0x40) == 0xDEADBEEFu);
}

void test_cdma() {
    FlatPhysicalMemory memory(0x1000);
    std::map<int, bool> lines;
    S5L8930XCDMA cdma([&]() -> MemoryBus& { return memory; },
                      [&](int line, bool asserted) { lines[line] = asserted; });

    auto write_chain = [&](uint32_t at, uint32_t command, uint32_t buffer, uint32_t length) {
        memory.write_word32(at + 0x20, at);
        memory.write_word32(command, at + 4);
        memory.write_word32(buffer, at + 8);
        memory.write_word32(length, at + 12);
        memory.write_word32(0, at + 0x24);
    };

    auto run_pair = [&](uint32_t aes_control, const std::vector<uint8_t>& key,
                        const std::vector<uint8_t>& iv) {
        cdma.aes.write_register(aes_control, 0x1000); // context 1
        std::vector<uint32_t> iv_words = words(iv);
        for (size_t i = 0; i < iv_words.size(); ++i) {
            cdma.aes.write_register(iv_words[i], 0x1010 + static_cast<uint32_t>(i * 4));
        }
        std::vector<uint32_t> key_words = words(key);
        for (size_t i = 0; i < key_words.size(); ++i) {
            cdma.aes.write_register(key_words[i], 0x1020 + static_cast<uint32_t>(i * 4));
        }
        cdma.write_register(0x6u, 0); // enable channels 1 and 2
        for (uint32_t channel : {uint32_t(1), uint32_t(2)}) {
            const uint32_t base = channel << 12;
            cdma.write_register(2u, base);
            cdma.write_register(channel == 1 ? 0x100u : 0x200u, base | 0x14);
            cdma.write_register(channel == 1 ? 0x188u : 0x88u, base);
            cdma.write_register(16u, base | 0xC);
        }
        for (uint32_t channel : {uint32_t(1), uint32_t(2)}) {
            const uint32_t base = channel << 12;
            cdma.write_register(cdma.read_register(base) | 1u, base);
        }
    };

    // NIST SP 800-38A F.2.1, first block, AES-128-CBC with a custom key.
    const std::vector<uint8_t> key = {
        0x2b, 0x7e, 0x15, 0x16, 0x28, 0xae, 0xd2, 0xa6,
        0xab, 0xf7, 0x15, 0x88, 0x09, 0xcf, 0x4f, 0x3c,
    };
    std::vector<uint8_t> iv(16);
    for (int i = 0; i < 16; ++i) iv[static_cast<size_t>(i)] = static_cast<uint8_t>(i);
    const std::vector<uint8_t> plaintext = {
        0x6b, 0xc1, 0xbe, 0xe2, 0x2e, 0x40, 0x9f, 0x96,
        0xe9, 0x3d, 0x7e, 0x11, 0x73, 0x93, 0x17, 0x2a,
    };
    const std::vector<uint8_t> expected = {
        0x76, 0x49, 0xab, 0xac, 0x81, 0x19, 0xb2, 0x46,
        0xce, 0xe9, 0x8e, 0x9b, 0x12, 0xe9, 0x19, 0x7d,
    };
    memory.write_bytes(plaintext.data(), plaintext.size(), 0x400);
    write_chain(0x100, 0x30103, 0x400, 16);
    write_chain(0x200, 0x103, 0x500, 16);
    run_pair((1u << 8) | (1u << 16) | (1u << 17) | (1u << 20), key, iv);
    std::vector<uint8_t> ciphertext(16);
    memory.read_bytes(ciphertext.data(), ciphertext.size(), 0x500);
    assert(ciphertext == expected);

    // The completion write-back clears done and the line without restarting.
    for (uint32_t channel : {uint32_t(1), uint32_t(2)}) {
        const uint32_t base = channel << 12;
        const uint32_t csr = cdma.read_register(base);
        assert((csr & (1u << 19)) != 0);
        assert((csr & (3u << 16)) == 0);
        assert((csr & 1u) == 0);
        assert(cdma.read_register(base | 0xC) == 0);
        assert(lines[0x30 + static_cast<int>(channel)]);
        cdma.write_register(csr, base);
        assert((cdma.read_register(base) & (1u << 19)) == 0);
        assert(!lines[0x30 + static_cast<int>(channel)]);
    }

    // UID operations use the fixed stand-in key and round-trip.
    lines.clear();
    FlatPhysicalMemory memory2(0x1000);
    S5L8930XCDMA cdma2([&]() -> MemoryBus& { return memory2; },
                       [&](int line, bool asserted) { lines[line] = asserted; });
    auto pair2 = [&](uint32_t aes_control) {
        cdma2.aes.write_register(aes_control, 0x1000);
        for (size_t i = 0; i < 4; ++i) cdma2.aes.write_register(0u, 0x1010 + static_cast<uint32_t>(i * 4));
        cdma2.write_register(0x6u, 0);
        for (uint32_t channel : {uint32_t(1), uint32_t(2)}) {
            const uint32_t base = channel << 12;
            cdma2.write_register(2u, base);
            cdma2.write_register(channel == 1 ? 0x100u : 0x200u, base | 0x14);
            cdma2.write_register(channel == 1 ? 0x188u : 0x88u, base);
            cdma2.write_register(16u, base | 0xC);
        }
        for (uint32_t channel : {uint32_t(1), uint32_t(2)}) {
            const uint32_t base = channel << 12;
            cdma2.write_register(cdma2.read_register(base) | 1u, base);
        }
    };
    auto chain2 = [&](uint32_t at, uint32_t command, uint32_t buffer) {
        memory2.write_word32(at + 0x20, at);
        memory2.write_word32(command, at + 4);
        memory2.write_word32(buffer, at + 8);
        memory2.write_word32(16, at + 12);
        memory2.write_word32(0, at + 0x24);
    };
    memory2.write_bytes(plaintext.data(), plaintext.size(), 0x400);
    chain2(0x100, 0x30103, 0x400);
    chain2(0x200, 0x103, 0x500);
    pair2((1u << 8) | (1u << 16) | (1u << 17)); // encrypt with UID stand-in
    std::vector<uint8_t> wrapped(16);
    memory2.read_bytes(wrapped.data(), wrapped.size(), 0x500);
    assert(wrapped != plaintext);

    memory2.write_bytes(wrapped.data(), wrapped.size(), 0x400);
    chain2(0x100, 0x30103, 0x400);
    chain2(0x200, 0x103, 0x500);
    pair2((1u << 8) | (1u << 17)); // decrypt with UID stand-in
    std::vector<uint8_t> unwrapped(16);
    memory2.read_bytes(unwrapped.data(), unwrapped.size(), 0x500);
    assert(unwrapped == plaintext);

    // Global enable bits read back.
    S5L8930XCDMA cdma3([&]() -> MemoryBus& { return memory; },
                       [](int, bool) {});
    cdma3.write_register(0b110, 0x0);
    cdma3.write_register(0b010, 0x8);
    assert(cdma3.read_register(0x10) == 0b100);
}

struct FakeTouchSlave {
    MultitouchN1 touch;
    bool attention = false;
    FakeTouchSlave() { touch.set_attention = [&](bool asserted) { attention = asserted; }; }

    std::vector<uint8_t> frame(const std::vector<uint8_t>& bytes) {
        std::vector<uint8_t> received;
        std::vector<uint8_t> padded = bytes;
        padded.resize(16, 0); // Zephyr2 packets are always 16 bytes
        touch.chip_select_changed(true);
        for (uint8_t byte : padded) received.push_back(touch.exchange(byte));
        touch.chip_select_changed(false);
        touch.chip_select_changed(true);
        return received;
    }
};

void test_multitouch() {
    const std::vector<uint8_t> idle = MultitouchN1::packet({0xEA});
    assert(idle.size() == 16);
    int sum = 0;
    for (size_t i = 0; i < 14; ++i) sum += idle[i];
    assert(idle[14] == static_cast<uint8_t>(sum & 0xFF));
    assert(idle[15] == static_cast<uint8_t>((sum >> 8) & 0xFF));

    FakeTouchSlave host;
    // Power-up bootloader announces status with ATN; data packets keep it
    // asserted until the host acknowledges.
    std::vector<uint8_t> rx = host.frame({0x30, 0x01, 0, 0});
    assert(rx[0] == 0x4B && rx[1] == 0xC1);
    assert(host.attention);
    rx = host.frame({0x1A, 0xA1});
    assert(!host.attention);
    assert(rx[0] == 0x4B && rx[1] == 0xC1);

    // Execute the firmware; thereafter the idle reply is an empty frame.
    host.frame({0x1D, 0x53});
    rx = host.frame({0xE2, 0, 0, 0});
    assert(rx[0] == 0xEA && rx[14] == 0xEA);
    // Queries are sent twice; the second reply is the answer.
    rx = host.frame({0xE2, 0, 0, 0});
    assert(rx[0] == 0xE2 && rx[2] == MultitouchN1::INTERFACE_VERSION);
    assert(rx[3] == (MultitouchN1::MAX_PACKET_SIZE & 0xFF));
    assert(rx[4] == (MultitouchN1::MAX_PACKET_SIZE >> 8));

    host.frame({0xE3, 0xD9, 0, 0});
    rx = host.frame({0xE3, 0xD9, 0, 0});
    assert(rx[0] == 0xE3 && rx[1] == 0xD9 && rx[2] == 0);
    assert(rx[3] == 16 && rx[4] == 0);
    const auto& d9 = host.touch.reports().at(0xD9);
    assert(d9.size() == 16);
    assert(d9[0] == 0x88 && d9[1] == 0x13); // 5000 little-endian

    // A touch announces a 24-byte path header + one 28-byte finger record,
    // with a two-byte length prefix: 54 bytes.
    host.touch.touch(MultitouchN1::Phase::Began, 0.5, 0.5, 1000);
    assert(host.attention);
    rx = host.frame({0xEA, 0, 0, 0});
    assert(rx[0] == 0xEA && rx[1] == 54 && rx[2] == 0);

    host.frame({0xEA, 0, 0, 0});
    assert(host.attention);
    rx = host.frame({0xEA, 0, 1, 0});
    assert(!host.attention);
    assert(rx[0] == 0xEA && rx[1] == 0);

    host.touch.reset();
    assert(!host.attention);
    rx = host.frame({0xE2, 0, 0, 0});
    assert(rx[0] == 0x4B && rx[1] == 0xC1); // back in the bootloader
}

} // namespace

int main() {
    test_gpio();
    test_i2c();
    test_spi();
    test_simple_devices();
    test_cdma();
    test_multitouch();
    std::cout << "all platform device tests passed\n";
    return 0;
}
