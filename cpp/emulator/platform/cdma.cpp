// was S5L8930XCDMA.swift
#include "cdma.h"

#include <algorithm>
#include <cstdio>

#if PODIUM_HAVE_OPENSSL
#include <openssl/evp.h>
#endif
#include <cstring>

#include "platform/portable_aes.h"

namespace podium {
namespace emulator {

namespace {

template <typename... Args>
std::string format(const char* fmt, Args... args) {
    int size = std::snprintf(nullptr, 0, fmt, args...);
    if (size <= 0) return {};
    std::string result(static_cast<size_t>(size), '\0');
    std::snprintf(&result[0], result.size() + 1, fmt, args...);
    return result;
}

uint8_t read_byte_safe(MemoryBus& bus, uint32_t address) {
    try { return bus.read_byte(address); }
    catch (...) { return 0; }
}

uint32_t read_word32_safe(MemoryBus& bus, uint32_t address) {
    try { return bus.read_word32(address); }
    catch (...) { return 0; }
}

std::vector<uint8_t> read_bytes_safe(MemoryBus& bus, uint32_t address, size_t count) {
    if (count == 0) return {};
    std::vector<uint8_t> bytes(count, 0);
    try { bus.read_bytes(bytes.data(), count, address); }
    catch (...) {}
    return bytes;
}

void write_bytes_safe(MemoryBus& bus, const uint8_t* bytes, size_t count, uint32_t address) {
    try { bus.write_bytes(bytes, count, address); }
    catch (...) {}
}

void append_le_bytes(std::vector<uint8_t>& bytes, uint32_t word) {
    bytes.push_back(static_cast<uint8_t>(word & 0xFF));
    bytes.push_back(static_cast<uint8_t>((word >> 8) & 0xFF));
    bytes.push_back(static_cast<uint8_t>((word >> 16) & 0xFF));
    bytes.push_back(static_cast<uint8_t>((word >> 24) & 0xFF));
}

} // namespace

uint32_t S5L8930XCDMA::AESContexts::read_register(uint32_t offset) {
    return offset / 4 < registers_.size() ? registers_[offset / 4] : 0u;
}

void S5L8930XCDMA::AESContexts::write_register(uint32_t value, uint32_t offset) {
    if (offset / 4 < registers_.size()) registers_[offset / 4] = value;
}

S5L8930XCDMA::S5L8930XCDMA(std::function<MemoryBus&()> memory,
                           std::function<void(int, bool)> set_interrupt_line)
    : memory_(std::move(memory)), set_interrupt_line_(std::move(set_interrupt_line)) {}

void S5L8930XCDMA::attach(DMAEndpoint* endpoint, uint32_t data_register) {
    endpoints_[data_register & 0x7FFFFFFFu] = endpoint;
}

uint32_t S5L8930XCDMA::channel_register(int channel, uint32_t offset) const {
    const uint32_t at = (static_cast<uint32_t>(channel) << 12) | offset;
    return at / 4 < registers_.size() ? registers_[at / 4] : 0u;
}

void S5L8930XCDMA::set_channel_register(int channel, uint32_t offset, uint32_t value) {
    const uint32_t at = (static_cast<uint32_t>(channel) << 12) | offset;
    if (at / 4 < registers_.size()) registers_[at / 4] = value;
}

uint32_t S5L8930XCDMA::read_register(uint32_t offset) {
    uint32_t value;
    if (offset == 0x10) value = enabled_channels_[0];
    else if (offset == 0x14) value = enabled_channels_[1];
    else value = offset / 4 < registers_.size() ? registers_[offset / 4] : 0u;
    if (trace_access) trace_access(format("R %05x = %08x", offset, value));
    return value;
}

void S5L8930XCDMA::write_register(uint32_t value, uint32_t offset) {
    if (trace_access) trace_access(format("W %05x = %08x", offset, value));
    const uint32_t channel = offset >> 12;
    const uint32_t reg = offset & 0xFFF;

    if (channel == 0) {
        switch (offset) {
            case 0x0: enabled_channels_[0] |= value; break;
            case 0x4: enabled_channels_[1] |= value; break;
            case 0x8: enabled_channels_[0] &= ~value; break;
            case 0xC: enabled_channels_[1] &= ~value; break;
            default:
                if (offset / 4 < registers_.size()) registers_[offset / 4] = value;
                break;
        }
        return;
    }
    if (reg != 0) {
        if (offset / 4 < registers_.size()) registers_[offset / 4] = value;
        return;
    }
    if (offset / 4 >= registers_.size()) return;

    const uint32_t old = registers_[offset / 4];
    uint32_t csr = (value & ~(CSR_WRITE_ONE_TO_CLEAR | CSR_STATE_MASK))
                   | (old & (CSR_WRITE_ONE_TO_CLEAR | CSR_STATE_MASK));
    csr &= ~(value & CSR_WRITE_ONE_TO_CLEAR);

    // Pausing halts the channel where it is and says so in bit 21 at once;
    // it stays paused until aborted or started again.
    if ((value & CSR_PAUSE) != 0 || (old & CSR_PAUSED) != 0) csr |= CSR_PAUSED;
    if ((value & CSR_ABORT) != 0) {
        csr &= ~(CSR_STATE_MASK | CSR_START | CSR_ABORT | CSR_PAUSE | CSR_PAUSED);
        peripheral_transfers_.erase(channel);
    }
    if ((value & CSR_START) != 0 && (old & CSR_STATE_MASK) == 0) {
        csr = (csr & ~(CSR_STATE_MASK | CSR_PAUSE | CSR_PAUSED)) | CSR_STATE_RUNNING;
    }
    registers_[offset / 4] = csr;
    if ((csr & (CSR_ERROR | CSR_DONE)) == 0 && set_interrupt_line_) {
        set_interrupt_line_(FIRST_INTERRUPT_LINE + static_cast<int>(channel), false);
    }
    if (value & CSR_START) start_if_ready(static_cast<int>(channel));
}

void S5L8930XCDMA::start_if_ready(int channel) {
    const uint32_t csr = channel_register(channel, 0);
    if ((csr & CSR_MEMORY_TO_MEMORY) == 0) {
        const uint32_t data_register = channel_register(channel, 0x8) & 0x7FFFFFFFu;
        auto it = endpoints_.find(data_register);
        if (it == endpoints_.end()) {
            if (log) log(format("cdma| channel %d: peripheral register %08x not modeled (csr %08x)",
                                channel, data_register, csr));
            return;
        }
        const uint32_t dcr = channel_register(channel, 0x4);
        Chain chain = walk_chain(channel_register(channel, 0x14));
        PeripheralTransfer transfer;
        transfer.to_peripheral = (dcr & 2u) != 0;
        transfer.endpoint = it->second;
        transfer.segments = chain.segments;
        transfer.end = chain.end;
        peripheral_transfers_[channel] = transfer;

        size_t total = 0;
        for (const Segment& segment : chain.segments) total += segment.length;
        if (log) {
            log(format("cdma| channel %d chain at %08x: %s -> %08x",
                       channel, channel_register(channel, 0x14), chain.commands.c_str(), chain.end));
            log(format("cdma| channel %d started: %s %08x, dcr %08x, %zu bytes",
                       channel, transfer.to_peripheral ? "to" : "from", data_register, dcr, total));
        }
        pump_peripherals();
        return;
    }

    // Memory-to-memory channels pair up odd (source) -> even (sink).
    const int source = (channel & 1) != 0 ? channel : channel - 1;
    const int sink = source + 1;
    if (source < 1 || sink >= static_cast<int>(CHANNELS_LENGTH >> 12)) return;
    auto running = [&](int c) { return (channel_register(c, 0) & CSR_STATE_MASK) == CSR_STATE_RUNNING; };
    if (!running(source) || !running(sink)) return;
    transfer(source, sink);
}

void S5L8930XCDMA::pump_peripherals() {
    if (pumping_ || peripheral_transfers_.empty()) return;
    pumping_ = true;
    struct Reset {
        bool& flag;
        ~Reset() { flag = false; }
    } reset{pumping_};

    MemoryBus& bus = memory_();
    bool progress = true;
    while (progress) {
        progress = false;
        std::vector<int> channels;
        channels.reserve(peripheral_transfers_.size());
        for (const auto& entry : peripheral_transfers_) channels.push_back(entry.first);
        for (int channel : channels) {
            if ((channel_register(channel, 0) & CSR_PAUSED) != 0) continue;
            auto it = peripheral_transfers_.find(channel);
            if (it == peripheral_transfers_.end()) continue;
            PeripheralTransfer transfer = it->second;
            while (transfer.segment < transfer.segments.size()) {
                const Segment& segment = transfer.segments[transfer.segment];
                if (transfer.offset >= segment.length) {
                    ++transfer.segment;
                    transfer.offset = 0;
                    continue;
                }
                const uint32_t address = segment.address + static_cast<uint32_t>(transfer.offset);
                if (transfer.to_peripheral) {
                    if (transfer.endpoint->dma_space() <= 0) break;
                    transfer.endpoint->dma_push(read_byte_safe(bus, address));
                } else {
                    if (transfer.endpoint->dma_available() <= 0) break;
                    uint8_t byte = transfer.endpoint->dma_pop();
                    write_bytes_safe(bus, &byte, 1, address);
                }
                ++transfer.offset;
                ++transfer.moved;
                progress = true;
            }
            if (transfer.segment >= transfer.segments.size()) {
                peripheral_transfers_.erase(channel);
                set_channel_register(channel, 0x14, transfer.end);
                finish(channel);
                if (log) log(format("cdma| channel %d: %zu bytes %s peripheral",
                                    channel, transfer.moved, transfer.to_peripheral ? "to" : "from"));
            } else {
                peripheral_transfers_[channel] = transfer;
            }
        }
    }
}

void S5L8930XCDMA::finish(int channel) {
    const uint32_t csr = channel_register(channel, 0);
    set_channel_register(channel, 0, (csr & ~(CSR_STATE_MASK | CSR_START)) | CSR_DONE);
    set_channel_register(channel, 0xC, 0);
    if ((csr & CSR_INTERRUPT_ENABLE) != 0 && set_interrupt_line_) {
        set_interrupt_line_(FIRST_INTERRUPT_LINE + channel, true);
    }
}

S5L8930XCDMA::Chain S5L8930XCDMA::walk_chain(uint32_t start) {
    MemoryBus& bus = memory_();
    Chain chain;
    uint32_t descriptor = start;
    for (int i = 0; i < 4096; ++i) {
        const uint32_t command = read_word32_safe(bus, descriptor + 4);
        if (command == 0) break;
        chain.commands += (i != 0 ? "," : "");
        chain.commands += format("%x", command);
        if ((command & 3u) == 3u) {
            const uint32_t address = read_word32_safe(bus, descriptor + 8);
            const uint32_t length = read_word32_safe(bus, descriptor + 12);
            chain.segments.push_back({address, static_cast<size_t>(length)});
        }
        const uint32_t next = read_word32_safe(bus, descriptor);
        if ((command & 0x100u) != 0) {
            descriptor = next;
            break;
        }
        descriptor = next;
    }
    chain.end = descriptor;
    return chain;
}

std::vector<S5L8930XCDMA::Segment> S5L8930XCDMA::segments_of_chain_at(uint32_t start) {
    return walk_chain(start).segments;
}

void S5L8930XCDMA::transfer(int source, int sink) {
    MemoryBus& bus = memory_();
    std::vector<uint8_t> input;
    for (const Segment& segment : segments_of_chain_at(channel_register(source, 0x14))) {
        std::vector<uint8_t> bytes = read_bytes_safe(bus, segment.address, segment.length);
        input.insert(input.end(), bytes.begin(), bytes.end());
    }
    std::vector<uint8_t> output = input;
    std::string description = "copy";

    auto context_field = [&](int c) { return (channel_register(c, 0) >> 8) & 0xFFu; };
    int context = -1;
    for (int c : {source, sink}) {
        if (context_field(c) != 0 && context_field(c) < 9) { context = c; break; }
    }
    if (context >= 0) {
        const uint32_t control = aes.word(context, 0);
        const bool encrypt = (control & (1u << 16)) != 0;
        const bool cbc = (control & (1u << 17)) != 0;
        const uint32_t key_select = (control >> 21) & 0xFu;
        std::vector<uint8_t> key;
        if ((control & (1u << 20)) != 0 || key_select == 0xFu) {
            static const size_t key_sizes[] = {4, 6, 8};
            size_t words = (control >> 18) & 3u;
            if (words > 2) words = 2;
            words = key_sizes[words];
            for (size_t i = 0; i < words; ++i) {
                append_le_bytes(key, aes.word(context, 0x20 + static_cast<uint32_t>(i * 4)));
            }
            description = format("custom-%d", static_cast<int>(words * 32));
        } else {
            key = STAND_IN_HARDWARE_KEY;
            if (key_select == 1) description = "GID(stand-in)";
            else if (key_select == 0) description = "UID(stand-in)";
            else description = format("key %u(stand-in)", key_select);
        }
        std::vector<uint8_t> iv;
        iv.reserve(16);
        for (uint32_t i = 0; i < 4; ++i) {
            append_le_bytes(iv, aes.word(context, 0x10 + i * 4));
        }
        output = aes_transform(input, key, iv, encrypt, cbc);
        description += format(" %s %s ctx %d (control %08x)",
                              encrypt ? "encrypt" : "decrypt", cbc ? "CBC" : "ECB", context, control);
    }

    size_t cursor = 0;
    for (const Segment& segment : segments_of_chain_at(channel_register(sink, 0x14))) {
        if (cursor >= output.size()) break;
        const size_t count = std::min(segment.length, output.size() - cursor);
        write_bytes_safe(bus, output.data() + cursor, count, segment.address);
        cursor += count;
    }
    if (log) log(format("cdma| channels %d->%d: %zu bytes, %s",
                        source, sink, input.size(), description.c_str()));
    for (int channel : {source, sink}) finish(channel);
}

std::vector<uint8_t> S5L8930XCDMA::aes_transform(const std::vector<uint8_t>& input,
                                                 const std::vector<uint8_t>& key,
                                                 const std::vector<uint8_t>& iv,
                                                 bool encrypt, bool cbc) {
    const size_t length = input.size() & ~static_cast<size_t>(15);
    if (length == 0) return input;
    if (!podium::platform::aes_supported_key_size(key.size())) return input;

#if PODIUM_HAVE_OPENSSL
    const EVP_CIPHER* cipher = nullptr;
    switch (key.size()) {
        case 16: cipher = cbc ? EVP_aes_128_cbc() : EVP_aes_128_ecb(); break;
        case 24: cipher = cbc ? EVP_aes_192_cbc() : EVP_aes_192_ecb(); break;
        case 32: cipher = cbc ? EVP_aes_256_cbc() : EVP_aes_256_ecb(); break;
        default: return input;
    }
    EVP_CIPHER_CTX* ctx = EVP_CIPHER_CTX_new();
    if (ctx == nullptr) return input;
    bool ok = (encrypt ? EVP_EncryptInit_ex(ctx, cipher, nullptr, key.data(), iv.data())
                       : EVP_DecryptInit_ex(ctx, cipher, nullptr, key.data(), iv.data())) == 1;
    EVP_CIPHER_CTX_set_padding(ctx, 0);
    std::vector<uint8_t> output(length + EVP_MAX_BLOCK_LENGTH);
    int total = 0;
    if (ok) {
        int count = 0;
        if (encrypt) {
            ok = EVP_EncryptUpdate(ctx, output.data(), &count, input.data(), static_cast<int>(length)) == 1;
            total = count;
            if (ok) { ok = EVP_EncryptFinal_ex(ctx, output.data() + total, &count) == 1; total += count; }
        } else {
            ok = EVP_DecryptUpdate(ctx, output.data(), &count, input.data(), static_cast<int>(length)) == 1;
            total = count;
            if (ok) { ok = EVP_DecryptFinal_ex(ctx, output.data() + total, &count) == 1; total += count; }
        }
    }
    EVP_CIPHER_CTX_free(ctx);
    if (!ok || total != static_cast<int>(length)) return input;
    output.resize(length);
#else
    std::vector<uint8_t> block(input.begin(), input.begin() + static_cast<ptrdiff_t>(length));
    if (cbc) {
        block = encrypt ? podium::platform::aes_cbc_encrypt(block, key, iv)
                        : podium::platform::aes_cbc_decrypt(block, key, iv);
    } else {
        // ECB: transform each 16-byte block in place.
        std::vector<uint8_t> out(block.size());
        for (size_t off = 0; off < block.size(); off += 16) {
            std::vector<uint8_t> one(block.begin() + off, block.begin() + off + 16);
            if (encrypt) {
                auto encrypted = podium::platform::aes_ecb_encrypt(one, key);
                std::memcpy(out.data() + off, encrypted.data(), 16);
            } else {
                std::memcpy(out.data() + off, one.data(), 16); // ECB decrypt unimplemented in portable path
            }
        }
        block = std::move(out);
    }
    std::vector<uint8_t>& output = block;
#endif
    output.insert(output.end(), input.begin() + static_cast<ptrdiff_t>(length), input.end());
    return output;
}

} // namespace emulator
} // namespace podium
