// was S5L8930XI2C.swift
#include "i2c.h"

#include <algorithm>
#include <cstdio>

namespace podium {
namespace emulator {

namespace {

std::string hex_byte(uint8_t byte) {
    char buffer[8];
    std::snprintf(buffer, sizeof(buffer), "%02x", byte);
    return buffer;
}

std::string join_bytes(const std::vector<uint8_t>& bytes) {
    std::string result;
    for (size_t i = 0; i < bytes.size(); ++i) {
        if (i != 0) result += ' ';
        result += hex_byte(bytes[i]);
    }
    return result;
}

} // namespace

S5L8930XI2C::S5L8930XI2C(std::function<void(bool)> set_interrupt_line)
    : set_interrupt_line_(std::move(set_interrupt_line)) {}

void S5L8930XI2C::attach(const std::shared_ptr<I2CDevice>& device, uint8_t address) {
    devices_[address] = device;
}

void S5L8930XI2C::attach(I2CDevice* device, uint8_t address) {
    devices_[address] = std::shared_ptr<I2CDevice>(device, [](I2CDevice*) {});
}

void S5L8930XI2C::detach(uint8_t address) {
    devices_.erase(address);
}

uint32_t S5L8930XI2C::read_register(uint32_t offset) {
    if (offset == 0x0C) return status_;
    if (offset == 0x20) {
        if (receive_index_ >= receive_.size()) return 0;
        return receive_[receive_index_++];
    }
    return offset / 4 < registers_.size() ? registers_[offset / 4] : 0u;
}

void S5L8930XI2C::write_register(uint32_t value, uint32_t offset) {
    if (offset == 0x0C) {
        status_ &= ~value;
        if (status_ == 0 && set_interrupt_line_) set_interrupt_line_(false);
    } else if (offset == 0x20) {
        transmit_.push_back(static_cast<uint8_t>(value));
    } else if (offset == 0x24) {
        registers_[offset / 4] = value;
        if (value & 4u) run_transfer((value & 1u) != 0);
    } else if (offset / 4 < registers_.size()) {
        registers_[offset / 4] = value;
    }
}

void S5L8930XI2C::run_transfer(bool is_write) {
    const uint8_t address = static_cast<uint8_t>(registers_[0]);
    const uint8_t reg = static_cast<uint8_t>(registers_[0x10 / 4]);
    const int count = static_cast<int>(registers_[0x18 / 4] & 0xFF);
    auto it = devices_.find(address);
    I2CDevice* device = it != devices_.end() ? it->second.get() : nullptr;
    bool acknowledged = false;

    if (is_write) {
        std::vector<uint8_t> bytes(transmit_.begin(), transmit_.begin() + std::min<size_t>(count, transmit_.size()));
        acknowledged = device != nullptr && device->write(reg, bytes);
        if (log) {
            char line[128];
            std::snprintf(line, sizeof(line), "i2c| %02x write reg %02x %s%s",
                          address, reg, join_bytes(bytes).c_str(), acknowledged ? "" : " NAK");
            log(line);
        }
    } else {
        std::optional<std::vector<uint8_t>> bytes;
        if (device != nullptr) bytes = device->read(reg, count);
        receive_ = bytes ? *bytes : std::vector<uint8_t>{};
        receive_index_ = 0;
        acknowledged = bytes.has_value();
        if (log) {
            char line[128];
            std::snprintf(line, sizeof(line), "i2c| %02x read reg %02x x%d -> %s",
                          address, reg, count, bytes ? join_bytes(*bytes).c_str() : "NAK");
            log(line);
        }
    }

    transmit_.clear();
    status_ |= acknowledged ? STATUS_DONE : STATUS_NOT_ACKNOWLEDGED;
    if (set_interrupt_line_) set_interrupt_line_(true);
}

I2CRegisterFile::I2CRegisterFile(const std::vector<uint8_t>& initial_contents) {
    for (size_t i = 0; i < initial_contents.size() && i < registers.size(); ++i) {
        registers[i] = initial_contents[i];
    }
}

std::optional<std::vector<uint8_t>> I2CRegisterFile::read(uint8_t reg, int count) {
    std::vector<uint8_t> bytes;
    bytes.reserve(static_cast<size_t>(count > 0 ? count : 0));
    for (int i = 0; i < count; ++i) {
        bytes.push_back(registers[(static_cast<size_t>(reg) + static_cast<size_t>(i)) & 0xFF]);
    }
    return bytes;
}

bool I2CRegisterFile::write(uint8_t reg, const std::vector<uint8_t>& bytes) {
    for (size_t i = 0; i < bytes.size(); ++i) {
        registers[(static_cast<size_t>(reg) + i) & 0xFF] = bytes[i];
    }
    return true;
}

std::optional<std::vector<uint8_t>> CS42L59Codec::read(uint8_t reg, int count) {
    const uint8_t first = reg & 0x7F;
    std::vector<uint8_t> bytes;
    bytes.reserve(static_cast<size_t>(count > 0 ? count : 0));
    for (int i = 0; i < count; ++i) {
        const uint8_t address = static_cast<uint8_t>((first + static_cast<uint8_t>(i)) & 0x7F);
        uint8_t value = registers[address];
        if (address == STATUS && (registers[POWER_CONTROL] & POWER_DOWN) == POWER_DOWN) {
            value |= POWERED_DOWN;
        }
        bytes.push_back(value);
    }
    return bytes;
}

bool CS42L59Codec::write(uint8_t reg, const std::vector<uint8_t>& bytes) {
    return I2CRegisterFile::write(reg & 0x7F, bytes);
}

} // namespace emulator
} // namespace podium
