// was S5L8930XDisplay.swift, S5L8930XDSIM.swift

#include "display.h"

#include <algorithm>
#include <cstdio>
#include <utility>

namespace podium::emulator {

//=============================================================================
// S5L8930XDisplayPipe
//=============================================================================

void S5L8930XDisplayPipe::store(uint32_t value, uint32_t offset) {
    if (offset == 0x4044 || offset == 0x5044) {
        size_t index = offset / 4;
        if (index < registers_.size() && registers_[index] != value) ++swap_count_;
    }
    size_t index = offset / 4;
    if (index < registers_.size()) registers_[index] = value;
}

uint32_t S5L8930XDisplayPipe::read_register(uint32_t offset) {
    size_t index = offset / 4;
    return index < registers_.size() ? registers_[index] : 0;
}

void S5L8930XDisplayPipe::write_register(uint32_t value, uint32_t offset) {
    if (trace_write) {
        char line[64];
        std::snprintf(line, sizeof(line), "W %04x = %08x",
                      static_cast<unsigned>(offset), static_cast<unsigned>(value));
        trace_write(line);
    }
    if (offset == interrupt_status()) {
        size_t index = offset / 4;
        if (index < registers_.size()) registers_[index] &= ~value;
    } else if (offset == command_fifo()) {
        receive_command_word(value);
    } else {
        store(value, offset);
    }
    update_interrupt_line();
}

void S5L8930XDisplayPipe::frame_ended() {
    uint32_t status = vblank();
    for (const PendingCommand& pending : pending_commands_) {
        apply(pending.words);
        size_t id_index = completed_command_id() / 4;
        if (id_index < registers_.size()) registers_[id_index] = pending.id;
        status |= command_done();
    }
    pending_commands_.clear();
    size_t status_index = interrupt_status() / 4;
    registers_[status_index] |= status;
    update_interrupt_line();
}

void S5L8930XDisplayPipe::receive_command_word(uint32_t word) {
    if (command_) {
        Command& current = *command_;
        current.words.push_back(word);
        --current.remaining;
        if (current.remaining > 0) return;
        pending_commands_.push_back(PendingCommand{current.id, std::move(current.words)});
        command_.reset();
        return;
    }
    if ((word & 0x80000000u) == 0) return;
    int count = static_cast<int>((word >> 16) & 0x3FFu);
    uint32_t id = word & 0xFFFFu;
    if (count == 0) {
        pending_commands_.push_back(PendingCommand{id, {}});
    } else {
        command_ = Command{id, count, {}};
    }
}

void S5L8930XDisplayPipe::apply(const std::vector<uint32_t>& words) {
    size_t index = 0;
    while (index < words.size()) {
        int count = static_cast<int>((words[index] >> 16) & 0xFFu);
        uint32_t start = words[index] & 0xFFFFu;
        ++index;
        for (int n = 0; n < count && index + static_cast<size_t>(n) < words.size(); ++n) {
            // Swift's `&+`: wrapping 32-bit offset arithmetic.
            uint32_t offset = start + static_cast<uint32_t>(n) * 4u;
            if (offset < window_length()) store(words[index + static_cast<size_t>(n)], offset);
        }
        index += static_cast<size_t>(count);
    }
}

void S5L8930XDisplayPipe::update_interrupt_line() {
    size_t status_index = interrupt_status() / 4;
    size_t enable_index = interrupt_enable() / 4;
    if (set_interrupt_line_) {
        set_interrupt_line_((registers_[status_index] & registers_[enable_index]) != 0);
    }
}

//=============================================================================
// S5L8930XCLCD
//=============================================================================

uint32_t S5L8930XCLCD::read_register(uint32_t offset) {
    size_t index = offset / 4;
    if (index >= registers_.size()) return 0;
    uint32_t value = registers_[index];
    if (offset != control()) return value;
    if ((value & enabled()) != 0) return value & ~stopped();
    return value | stopped();
}

void S5L8930XCLCD::write_register(uint32_t value, uint32_t offset) {
    size_t index = offset / 4;
    if (index >= registers_.size()) return;
    if (offset == interrupt_status()) {
        registers_[index] &= ~value;
        update_interrupt_line();
    } else if (offset == reset()) {
        registers_[index] = value & ~soft_reset();
    } else {
        registers_[index] = value;
    }
}

void S5L8930XCLCD::frame_ended() {
    registers_[interrupt_status() / 4] |= vsync();
    update_interrupt_line();
}

void S5L8930XCLCD::update_interrupt_line() {
    if (set_interrupt_line_) {
        set_interrupt_line_((registers_[interrupt_status() / 4] & 0xFu) != 0);
    }
}

//=============================================================================
// S5L8930XDSIM
//=============================================================================

S5L8930XDSIM::S5L8930XDSIM() {
    panel = silent_panel;
}

uint32_t S5L8930XDSIM::read_register(uint32_t offset) {
    size_t index = offset / 4;
    switch (offset) {
        case status(): return computed_status();
        case read_fifo():
            if (read_response_.empty()) return 0;
            {
                uint32_t word = read_response_.front();
                read_response_.erase(read_response_.begin());
                return word;
            }
        case fifo_control():
            return registers_[index]
                | (read_response_.empty() ? read_fifo_empty() : 0u);
        default:
            return index < registers_.size() ? registers_[index] : 0;
    }
}

void S5L8930XDSIM::write_register(uint32_t value, uint32_t offset) {
    size_t index = offset / 4;
    if (index >= registers_.size()) return;
    if (offset == interrupt_source()) {
        registers_[index] &= ~value;
    } else if (offset == packet_header()) {
        registers_[index] = value;
        send(value);
    } else {
        registers_[index] = value;
    }
}

uint32_t S5L8930XDSIM::computed_status() const {
    uint32_t escape = registers_[escape_mode() / 4];
    bool clock_ulps = (escape & 0b0011u) == 0b0010u;
    bool data_ulps = (escape & 0b1100u) == 0b1000u;
    uint32_t result = pll_stable() | reset_done();
    if ((registers_[clock_control() / 4] & 0x80000000u) != 0) {
        result |= high_speed_clock_ready();
    }
    result |= clock_ulps ? clock_lane_ulps() : clock_lane_stop();
    result |= data_ulps ? data_lanes_ulps() : data_lanes_stop();
    return result;
}

void S5L8930XDSIM::send(uint32_t header) {
    uint8_t data_type = static_cast<uint8_t>(header & 0x3Fu);
    uint8_t data0 = static_cast<uint8_t>((header >> 8) & 0xFFu);
    uint8_t data1 = static_cast<uint8_t>((header >> 16) & 0xFFu);
    if (trace_packet) {
        char line[96];
        std::snprintf(line, sizeof(line), "DSI packet type %02x data %02x %02x",
                      static_cast<unsigned>(data_type), static_cast<unsigned>(data0),
                      static_cast<unsigned>(data1));
        trace_packet(line);
    }
    if (!is_read_request(data_type)) return;
    read_response_ = panel ? panel(data_type, data0, data1) : std::vector<uint32_t>{};
    registers_[interrupt_source() / 4] |= read_data_done();
}

std::vector<uint32_t> S5L8930XDSIM::silent_panel(uint8_t data_type,
                                                 uint8_t data0, uint8_t data1) {
    (void)data0;
    (void)data1;
    return { data_type == 0x06 ? 0x21u : 0x11u };
}

} // namespace podium::emulator
