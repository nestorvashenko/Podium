// was MultitouchN1.swift
#include "multitouch.h"

#include <algorithm>
#include <cstdio>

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

std::string hex_byte(uint8_t byte) {
    char buffer[8];
    std::snprintf(buffer, sizeof(buffer), "%02x", byte);
    return buffer;
}

template <typename It>
std::string join_hex(It first, It last) {
    std::string result;
    for (It it = first; it != last; ++it) {
        if (it != first) result += ' ';
        result += hex_byte(*it);
    }
    return result;
}

void append(std::vector<uint8_t>& target, const std::vector<uint8_t>& source) {
    target.insert(target.end(), source.begin(), source.end());
}

void replace_range(std::vector<uint8_t>& target, size_t offset, const std::vector<uint8_t>& bytes) {
    for (size_t i = 0; i < bytes.size() && offset + i < target.size(); ++i) {
        target[offset + i] = bytes[i];
    }
}

int byte_sum(const std::vector<uint8_t>& bytes) {
    int sum = 0;
    for (uint8_t byte : bytes) sum += byte;
    return sum;
}

double clamp01(double value) {
    return value < 0.0 ? 0.0 : (value > 1.0 ? 1.0 : value);
}

} // namespace

std::vector<uint8_t> MultitouchN1::packet(const std::vector<uint8_t>& body) {
    // Swift: (body + 14 zero bytes).prefix(14), so bodies longer than 14
    // bytes are truncated here too.
    std::vector<uint8_t> bytes = body;
    bytes.resize(14, 0);
    const int sum = byte_sum(bytes);
    bytes.push_back(static_cast<uint8_t>(sum & 0xFF));
    bytes.push_back(static_cast<uint8_t>((sum >> 8) & 0xFF));
    return bytes;
}

std::vector<uint8_t> MultitouchN1::repeated(const std::vector<uint8_t>& word) {
    std::vector<uint8_t> bytes;
    bytes.reserve(word.size() * 8);
    for (int i = 0; i < 8; ++i) append(bytes, word);
    return bytes;
}

std::vector<uint8_t> MultitouchN1::le16(int value) {
    const uint16_t bits = static_cast<uint16_t>(value);
    return {static_cast<uint8_t>(bits & 0xFF), static_cast<uint8_t>(bits >> 8)};
}

std::vector<uint8_t> MultitouchN1::le32(uint32_t value) {
    return {static_cast<uint8_t>(value & 0xFF), static_cast<uint8_t>((value >> 8) & 0xFF),
            static_cast<uint8_t>((value >> 16) & 0xFF), static_cast<uint8_t>(value >> 24)};
}

uint32_t MultitouchN1::hbpp_address(const std::vector<uint8_t>& bytes, size_t offset) {
    if (offset + 3 >= bytes.size()) return 0;
    return (static_cast<uint32_t>(bytes[offset]) << 8) | bytes[offset + 1]
           | (static_cast<uint32_t>(bytes[offset + 2]) << 24)
           | (static_cast<uint32_t>(bytes[offset + 3]) << 16);
}

const std::vector<uint8_t>& MultitouchN1::status_ok() {
    static const std::vector<uint8_t> value = repeated({0x4B, 0xC1});
    return value;
}

const std::vector<uint8_t>& MultitouchN1::status_register_written() {
    static const std::vector<uint8_t> value = repeated({0x4A, 0xD1});
    return value;
}

const std::vector<uint8_t>& MultitouchN1::idle_reply() {
    static const std::vector<uint8_t> value = packet({0xEA});
    return value;
}

const std::vector<uint8_t>& MultitouchN1::command_status() {
    static const std::vector<uint8_t> value = packet({0xE1});
    return value;
}

std::map<uint8_t, std::vector<uint8_t>> MultitouchN1::initial_reports() {
    std::map<uint8_t, std::vector<uint8_t>> reports;
    reports[0xD0] = {0};
    reports[0xA1] = {0};
    reports[0xD1] = {FAMILY_ID};
    // Endianness, rows, columns, BCD version (big-endian).
    reports[0xD3] = {1, SENSOR_ROWS, SENSOR_COLUMNS, 51, 0};
    reports[0xD7] = {0};
    // Surface size, then the range finger positions cover.
    std::vector<uint8_t> d9 = le32(SURFACE_WIDTH);
    append(d9, le32(SURFACE_HEIGHT));
    append(d9, le16(0));
    append(d9, le16(0));
    append(d9, le16(SURFACE_WIDTH));
    append(d9, le16(SURFACE_HEIGHT));
    reports[0xD9] = d9;
    const std::map<uint8_t, int> settings = {
        {0x40, 1}, {0x41, 1}, {0x47, 1}, {0x4F, 1}, {0x70, 1}, {0x7E, 8}, {0x7F, 4},
        {0xA0, 1}, {0xA3, 1}, {0xA4, 1}, {0xA5, 1}, {0xAF, 1}, {0xB0, 1}, {0xB2, 32},
        {0xB4, 40}, {0xB6, 32}, {0xBF, 4}, {0xCB, 4}, {0xCC, 1},
    };
    for (const auto& entry : settings) {
        reports[entry.first] = std::vector<uint8_t>(static_cast<size_t>(entry.second), 0);
    }
    return reports;
}

MultitouchN1::MultitouchN1()
    : reply_(status_ok()), reports_(initial_reports()) {}

void MultitouchN1::reset() {
    mode_ = Mode::Bootloader;
    reply_ = status_ok();
    finger_.reset();
    frames_.clear();
    announcing_ = false;
    answer_pending_ = false;
    if (set_attention) set_attention(false);
}

void MultitouchN1::chip_select_changed(bool selected) {
    if (selected_ && !selected) {
        if (!command_.empty()) {
            if (trace_transaction) {
                const size_t preview_count = std::min<size_t>(command_.size(), 24);
                std::string preview = join_hex(command_.begin(), command_.begin() + static_cast<ptrdiff_t>(preview_count));
                if (command_.size() > 24) {
                    preview += format(" ... (%zu bytes)", command_.size());
                }
                const size_t rx_count = std::min<size_t>(sent_this_frame_.size(), 16);
                std::string rx = join_hex(sent_this_frame_.begin(), sent_this_frame_.begin() + static_cast<ptrdiff_t>(rx_count));
                trace_transaction("tx " + preview + " | rx " + rx);
            }
            respond(command_);
        }
        command_.clear();
        sent_this_frame_.clear();
        reply_index_ = 0;
    }
    selected_ = selected;
}

uint8_t MultitouchN1::exchange(uint8_t byte) {
    command_.push_back(byte);
    const uint8_t out = reply_index_ < reply_.size() ? reply_[reply_index_] : 0;
    ++reply_index_;
    if (sent_this_frame_.size() < 16) sent_this_frame_.push_back(out);
    return out;
}

void MultitouchN1::touch(Phase phase, double x, double y, uint32_t time) {
    const double sensor_x = clamp01(x) * static_cast<double>(SURFACE_WIDTH);
    const double sensor_y = (1.0 - clamp01(y)) * static_cast<double>(SURFACE_HEIGHT);
    switch (phase) {
        case Phase::Began:
            finger_ = Finger{sensor_x, sensor_y, 0.0, 0.0, 3}; // MakeTouch
            break;
        case Phase::Moved: {
            if (!finger_) return;
            Finger current = *finger_;
            const double elapsed = static_cast<double>(std::max<uint32_t>(1, time - last_frame_time_)) / 1000.0;
            current.velocity_x = (sensor_x - current.x) / elapsed;
            current.velocity_y = (sensor_y - current.y) / elapsed;
            current.x = sensor_x;
            current.y = sensor_y;
            current.state = 4; // Touching
            finger_ = current;
            break;
        }
        case Phase::Ended: {
            if (!finger_) return;
            Finger current = *finger_;
            current.x = sensor_x;
            current.y = sensor_y;
            current.velocity_x = 0;
            current.velocity_y = 0;
            current.state = 5; // BreakTouch: lifted, still in range
            finger_ = current;
            break;
        }
    }
    emit_frame(time);
}

void MultitouchN1::scan(uint32_t time) {
    if (!finger_) return;
    if (!frames_.empty()) return;
    emit_frame(time);
}

void MultitouchN1::emit_frame(uint32_t time) {
    if (mode_ != Mode::Firmware) return;
    std::vector<std::vector<uint8_t>> fingers;
    if (finger_) {
        if (finger_->state != 0) fingers.push_back(finger_record(*finger_));
        switch (finger_->state) {
            case 3: finger_->state = 4; break; // MakeTouch, then Touching
            case 5: finger_->state = 7; break; // BreakTouch, then OutOfRange
            case 7: finger_->state = 0; break; // then an empty frame
            case 0: finger_.reset(); break;
            default: break;
        }
    }
    std::vector<uint8_t> header(24, 0);
    header[0] = 0x44; // path frame
    header[1] = frame_number_;
    header[2] = 24;
    replace_range(header, 4, le32(time));
    header[16] = static_cast<uint8_t>(fingers.size());
    header[17] = 28;
    ++frame_number_;
    last_frame_time_ = time;
    std::vector<uint8_t> frame = header;
    for (const std::vector<uint8_t>& finger : fingers) append(frame, finger);
    frames_.push_back(frame);
    announce_if_idle();
}

std::vector<uint8_t> MultitouchN1::finger_record(const Finger& finger) {
    const bool touching = finger.state == 3 || finger.state == 4;
    std::vector<uint8_t> record(28, 0);
    record[0] = 1; // path ID
    record[1] = finger.state;
    record[2] = 2;
    record[3] = 1;
    std::vector<uint8_t> position = le16(static_cast<int>(finger.x));
    append(position, le16(static_cast<int>(finger.y)));
    replace_range(record, 4, position);
    std::vector<uint8_t> velocity = le16(static_cast<int>(finger.velocity_x));
    append(velocity, le16(static_cast<int>(finger.velocity_y)));
    replace_range(record, 8, velocity);
    // Contact ellipse and density of an ordinary fingertip press.
    std::vector<uint8_t> ellipse = le16(touching ? 660 : 0);
    append(ellipse, le16(touching ? 580 : 0));
    append(ellipse, le16(19317));
    append(ellipse, le16(touching ? 100 : 0));
    append(ellipse, le16(touching ? 150 : 0));
    replace_range(record, 12, ellipse);
    return record;
}

void MultitouchN1::announce_if_idle() {
    if (mode_ != Mode::Firmware || announcing_ || answer_pending_ || frames_.empty()) return;
    const size_t length = frames_.front().size() + 2;
    reply_ = packet({0xEA, static_cast<uint8_t>(length & 0xFF), static_cast<uint8_t>(length >> 8)});
    announcing_ = true;
    if (set_attention) set_attention(true);
}

void MultitouchN1::respond(const std::vector<uint8_t>& bytes) {
    if (mode_ == Mode::Bootloader) respond_in_bootloader(bytes);
    else respond_in_firmware(bytes);
}

void MultitouchN1::respond_in_bootloader(const std::vector<uint8_t>& bytes) {
    const uint16_t opcode = bytes.size() >= 2
        ? static_cast<uint16_t>((static_cast<uint16_t>(bytes[0]) << 8) | bytes[1]) : 0;
    switch (opcode) {
        case 0x1AA1: // ATN acknowledgement: the status went out with it
            if (set_attention) set_attention(false);
            reply_ = status_ok();
            break;
        case 0x1C73: { // register read
            if (bytes.size() < 6) break;
            const uint32_t address = hbpp_address(bytes, 2);
            const uint32_t value = bootloader_registers_.count(address) ? bootloader_registers_[address] : 0;
            std::vector<uint8_t> bytes = status_ok();
            bytes.push_back(static_cast<uint8_t>((value >> 8) & 0xFF));
            bytes.push_back(static_cast<uint8_t>(value & 0xFF));
            bytes.push_back(static_cast<uint8_t>(value >> 24));
            bytes.push_back(static_cast<uint8_t>((value >> 16) & 0xFF));
            append(bytes, status_ok());
            reply_ = bytes;
            if (set_attention) set_attention(true);
            break;
        }
        case 0x1E33: // register write
            if (bytes.size() < 14) break;
            {
                const uint32_t address = hbpp_address(bytes, 2);
                const uint32_t mask = hbpp_address(bytes, 6);
                const uint32_t value = hbpp_address(bytes, 10);
                const uint32_t old = bootloader_registers_.count(address) ? bootloader_registers_[address] : 0;
                bootloader_registers_[address] = (old & ~mask) | (value & mask);
            }
            reply_ = status_register_written();
            if (set_attention) set_attention(true);
            break;
        case 0x1D53: // execute the downloaded firmware
            mode_ = Mode::Firmware;
            reply_ = idle_reply();
            break;
        case 0x19C1: // wake request
            reply_ = status_ok();
            break;
        default: // firmware data packets, calibration, anything else
            reply_ = status_ok();
            if (set_attention) set_attention(true);
            break;
    }
}

void MultitouchN1::respond_in_firmware(const std::vector<uint8_t>& bytes) {
    // Swift defers storing lastPacket until function exit; announce_if_idle
    // does not depend on it, so storing it up front is equivalent.
    const bool repeated = bytes == last_packet_;
    last_packet_ = bytes;
    if (bytes.empty()) return;

    const uint8_t opcode = bytes[0];
    const uint8_t stage = bytes.size() > 2 ? bytes[2] : 0;
    // A query sent the second time round has had its answer collected.
    switch (opcode) {
        case 0xE1: // command status, collected with this very packet
            reply_ = idle_reply();
            answer_pending_ = false;
            break;
        case 0xE2:
            reply_ = packet({0xE2, 0, INTERFACE_VERSION,
                              static_cast<uint8_t>(MAX_PACKET_SIZE & 0xFF),
                              static_cast<uint8_t>(MAX_PACKET_SIZE >> 8)});
            answer_pending_ = !repeated;
            break;
        case 0xE3: { // report error flag and length
            if (bytes.size() <= 1) break;
            const uint8_t id = bytes[1];
            auto it = reports_.find(id);
            const size_t length = it != reports_.end() ? it->second.size() : 0;
            reply_ = packet({0xE3, id, static_cast<uint8_t>(it == reports_.end() ? 1 : 0),
                              static_cast<uint8_t>(length & 0xFF),
                              static_cast<uint8_t>((length >> 8) & 0xFF)});
            answer_pending_ = !repeated;
            break;
        }
        case 0xE6: // read a report (short / long form)
        case 0xE7: {
            if (bytes.size() <= 4) break;
            if (stage != 0) {
                reply_ = idle_reply();
                answer_pending_ = false;
                break;
            }
            const uint8_t id = bytes[1];
            const size_t size = static_cast<size_t>(bytes[3]) | (static_cast<size_t>(bytes[4]) << 8);
            std::vector<uint8_t> data;
            auto it = reports_.find(id);
            if (it != reports_.end()) data = it->second;
            if (data.size() < size) data.resize(size, 0);
            data.resize(size);
            if (opcode == 0xE6) {
                std::vector<uint8_t> body = {0xE6, id, 0};
                append(body, data);
                reply_ = packet(body);
            } else {
                std::vector<uint8_t> body = {0xE7, id, 0};
                append(body, data);
                const int sum = byte_sum(body);
                body.push_back(static_cast<uint8_t>(sum & 0xFF));
                body.push_back(static_cast<uint8_t>((sum >> 8) & 0xFF));
                reply_ = body;
            }
            answer_pending_ = true;
            break;
        }
        case 0xE4: // write a short report in one packet
            if (bytes.size() <= 2) break;
            store_report(bytes[1], bytes, bytes[2]);
            reply_ = command_status();
            answer_pending_ = true;
            break;
        case 0xE5: // write a report in two stages
            if (bytes.size() <= 4) break;
            if (stage == 1) {
                store_report(bytes[1], bytes, static_cast<int>(bytes.size()) - 5);
                reply_ = command_status();
                answer_pending_ = true;
            } else {
                reply_ = idle_reply();
                answer_pending_ = false;
            }
            break;
        case 0xEA: // read a frame
        case 0xEB:
            if (stage == 0 && announcing_ && !frames_.empty()) {
                const size_t length = frames_.front().size() + 2;
                std::vector<uint8_t> header = {0xEA, 0,
                    static_cast<uint8_t>(length & 0xFF), static_cast<uint8_t>(length >> 8)};
                const int sum = byte_sum(header);
                header.push_back(static_cast<uint8_t>((256 - (sum % 256)) % 256));
                const int frame_sum = byte_sum(frames_.front());
                reply_ = header;
                append(reply_, frames_.front());
                reply_.push_back(static_cast<uint8_t>(frame_sum & 0xFF));
                reply_.push_back(static_cast<uint8_t>((frame_sum >> 8) & 0xFF));
                answer_pending_ = true;
            } else {
                if (stage == 1 && announcing_) {
                    frames_.erase(frames_.begin());
                    announcing_ = false;
                    if (set_attention) set_attention(false);
                }
                reply_ = idle_reply();
                answer_pending_ = false;
            }
            break;
        default:
            reply_ = idle_reply();
            answer_pending_ = false;
            break;
    }
    announce_if_idle();
}

void MultitouchN1::store_report(uint8_t id, const std::vector<uint8_t>& bytes, int length) {
    if (length <= 0 || bytes.size() < static_cast<size_t>(3 + length)) return;
    reports_[id] = std::vector<uint8_t>(bytes.begin() + 3, bytes.begin() + 3 + length);
}

} // namespace emulator
} // namespace podium
