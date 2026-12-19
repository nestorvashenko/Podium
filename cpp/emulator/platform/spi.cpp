// was S5L8930XSPI.swift
#include "spi.h"

#include <algorithm>
#include <cstdio>

namespace podium {
namespace emulator {

S5L8930XSPI::S5L8930XSPI(std::function<void(bool)> set_interrupt_line)
    : set_interrupt_line_(std::move(set_interrupt_line)) {}

void S5L8930XSPI::dma_push(uint8_t byte) {
    transmit_fifo_.push_back(byte);
    run();
}

uint8_t S5L8930XSPI::dma_pop() {
    uint8_t byte = receive_fifo_.front();
    receive_fifo_.erase(receive_fifo_.begin());
    run();
    return byte;
}

uint32_t S5L8930XSPI::read_register(uint32_t offset) {
    if (offset == STATUS) {
        return (registers_[offset / 4] & ~0xFFCu)
               | (static_cast<uint32_t>(transmit_fifo_.size()) << 6)
               | (static_cast<uint32_t>(receive_fifo_.size()) << 11);
    }
    if (offset == RECEIVE_DATA) {
        uint8_t byte = 0;
        if (!receive_fifo_.empty()) {
            byte = receive_fifo_.front();
            receive_fifo_.erase(receive_fifo_.begin());
        }
        run();
        return byte;
    }
    return offset / 4 < registers_.size() ? registers_[offset / 4] : 0u;
}

void S5L8930XSPI::write_register(uint32_t value, uint32_t offset) {
    if (offset != TRANSMIT_DATA && trace_write) {
        char line[96];
        std::snprintf(line, sizeof(line), "W %02x = %08x (tx %zu rx %zu remaining %d)",
                      offset, value, transmit_fifo_.size(), receive_fifo_.size(), remaining_);
        trace_write(line);
    }
    if (offset == CONTROL) {
        if (value & (1u << 2)) transmit_fifo_.clear();
        if (value & (1u << 3)) receive_fifo_.clear();
        registers_[offset / 4] = value & ~0xCu;
    } else if (offset == TRANSMIT_DATA) {
        if (transmit_fifo_.size() < static_cast<size_t>(FIFO_DEPTH)) {
            transmit_fifo_.push_back(static_cast<uint8_t>(value));
        }
    } else if (offset == TRANSMIT_COUNT) {
        registers_[offset / 4] = value;
        remaining_ = static_cast<int>(value);
    } else if (offset == STATUS) {
        // Read-only levels; the driver writes back what it read.
    } else if (offset / 4 < registers_.size()) {
        registers_[offset / 4] = value;
    }
    run();
}

void S5L8930XSPI::run() {
    while (transferring() && (!counted() || remaining_ > 0)
           && !transmit_fifo_.empty() && receive_fifo_.size() < static_cast<size_t>(FIFO_DEPTH)) {
        uint8_t sent = transmit_fifo_.front();
        transmit_fifo_.erase(transmit_fifo_.begin());
        uint8_t received = slave != nullptr ? slave->exchange(sent) : 0xFFu;
        if (trace_exchange) trace_exchange(sent, received);
        if ((config_value() & CONFIG_RECEIVE) != 0) receive_fifo_.push_back(received);
        if (counted()) --remaining_;
    }
    update_interrupt_line();
    if (dma_request) dma_request();
}

void S5L8930XSPI::update_interrupt_line() {
    const bool wants_service = !receive_fifo_.empty()
        || (transferring() && counted() && remaining_ > 0
            && transmit_fifo_.size() < static_cast<size_t>(FIFO_DEPTH));
    if (set_interrupt_line_) {
        set_interrupt_line_((config_value() & CONFIG_INTERRUPT) != 0 && enabled() && wants_service);
    }
}

} // namespace emulator
} // namespace podium
