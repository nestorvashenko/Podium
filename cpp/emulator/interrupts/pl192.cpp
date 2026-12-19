// was PL192InterruptController.swift

#include "pl192.h"

#include <cstddef>

namespace podium::emulator {

void PL192InterruptController::set_line(int line, bool asserted) {
    if (line < 0 || static_cast<size_t>(line) >= vics_.size() * 32) return;
    VIC& vic = vics_[static_cast<size_t>(line) / 32];
    uint32_t bit = 1u << static_cast<unsigned>(line % 32);
    uint32_t updated = asserted ? (vic.hardware_lines | bit)
                                : (vic.hardware_lines & ~bit);
    if (updated == vic.hardware_lines) return;
    vic.hardware_lines = updated;
    update_outputs();
}

uint32_t PL192InterruptController::read_register(uint32_t offset) {
    if (offset >= window_length()) return 0;
    VIC& vic = vics_[offset / vic_stride()];
    uint32_t reg = offset % vic_stride();
    switch (reg) {
        case 0x000: return vic.irq_status();
        case 0x004: return vic.fiq_status();
        case 0x008: return vic.raw();
        case 0x00C: return vic.int_select;
        case 0x010: return vic.int_enable;
        case 0x018: return vic.soft_interrupts;
        case 0x020: return vic.protection;
        case 0x024: return vic.software_priority_mask;
        case 0x028: return vic.priority_daisy;
        default: break;
    }
    if (reg >= 0x100 && reg < 0x180) return vic.vector_address[(reg - 0x100) / 4];
    if (reg >= 0x200 && reg < 0x280) return vic.vector_priority[(reg - 0x200) / 4];
    switch (reg) {
        case 0xF00: return hand_out_highest_priority_irq(offset / vic_stride());
        case 0xFE0: return 0x92;
        case 0xFE4: return 0x11;
        case 0xFE8: return 0x04;
        case 0xFEC: return 0x00;
        case 0xFF0: return 0x0D;
        case 0xFF4: return 0xF0;
        case 0xFF8: return 0x05;
        case 0xFFC: return 0xB1;
        default: return 0;
    }
}

void PL192InterruptController::write_register(uint32_t value, uint32_t offset) {
    if (offset >= window_length()) return;
    VIC& vic = vics_[offset / vic_stride()];
    uint32_t reg = offset % vic_stride();
    switch (reg) {
        case 0x00C: vic.int_select = value; break;
        case 0x010: vic.int_enable |= value; break;
        case 0x014: vic.int_enable &= ~value; break;
        case 0x018: vic.soft_interrupts |= value; break;
        case 0x01C: vic.soft_interrupts &= ~value; break;
        case 0x020: vic.protection = value & 1u; break;
        case 0x024: vic.software_priority_mask = value & 0xFFFFu; break;
        case 0x028: vic.priority_daisy = value & 0xFu; break;
        case 0xF00:
            if (!vic.in_service.empty()) vic.in_service.pop_back();
            break;
        default:
            if (reg >= 0x100 && reg < 0x180) {
                vic.vector_address[(reg - 0x100) / 4] = value;
            } else if (reg >= 0x200 && reg < 0x280) {
                vic.vector_priority[(reg - 0x200) / 4] = value & 0xFu;
            } else {
                return; // unrecognized writes have no side effects
            }
            break;
    }
    update_outputs();
}

uint32_t PL192InterruptController::hand_out_highest_priority_irq(size_t index) {
    VIC& vic = vics_[index];
    std::optional<Best> own = best_deliverable(vic);
    uint32_t daisy_priority = vic.priority_daisy & 0xFu;
    uint32_t ceiling = vic.in_service.empty() ? 16u : vic.in_service.back();
    bool chain_offers = index + 1 < vics_.size() && chain_has_deliverable(index + 1)
        && daisy_priority < ceiling
        && (vic.software_priority_mask & (1u << daisy_priority)) != 0;

    if (own && (!chain_offers || own->priority <= daisy_priority)) {
        vic.in_service.push_back(own->priority);
        vic.last_handed_out_address = vic.vector_address[static_cast<size_t>(own->line)];
    } else if (chain_offers) {
        vic.in_service.push_back(daisy_priority);
        vic.last_handed_out_address = hand_out_highest_priority_irq(index + 1);
    } else {
        return vic.last_handed_out_address;
    }
    update_outputs();
    return vic.last_handed_out_address;
}

std::optional<PL192InterruptController::Best>
PL192InterruptController::best_deliverable(const VIC& vic) const {
    std::optional<Best> best;
    uint32_t pending = vic.deliverable_irqs();
    while (pending != 0) {
        unsigned line = VIC::first_set(pending);
        pending &= pending - 1;
        uint32_t priority = vic.vector_priority[line] & 0xFu;
        if (!best || priority < best->priority) best = Best{static_cast<int>(line), priority};
    }
    return best;
}

bool PL192InterruptController::chain_has_deliverable(size_t index) const {
    for (size_t i = index; i < vics_.size(); ++i) {
        if (vics_[i].deliverable_irqs() != 0) return true;
    }
    return false;
}

void PL192InterruptController::update_outputs() {
    bool irq = false;
    bool fiq = false;
    for (const VIC& vic : vics_) {
        if (vic.deliverable_irqs() != 0) irq = true;
        if (vic.fiq_status() != 0) fiq = true;
    }
    if (outputs_changed_) outputs_changed_(irq, fiq);
}

} // namespace podium::emulator
