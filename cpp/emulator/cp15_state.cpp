#include "cp15_state.h"

namespace podium { namespace emulator {

CP15State::CP15State() : sctlr(0), ttbr0(0), ttbr1(0), ttbcr(0), dacr(0), context_id(0) {
    thread_ids[0] = thread_ids[1] = thread_ids[2] = 0;
}

CP15State::Key CP15State::key(int cp, int op1, int rn, int rm, int op2) {
    return (static_cast<Key>(cp & 15) << 16) | (static_cast<Key>(op1 & 7) << 13) |
           (static_cast<Key>(rn & 15) << 9) | (static_cast<Key>(rm & 15) << 5) |
           static_cast<Key>(op2 & 7);
}

bool CP15State::is_cache_maintenance(int cp, int op1, int rn, int rm) {
    if (cp != 15 || op1 != 0 || rn != 7) return false;
    return rm == 1 || rm == 5 || rm == 6 || rm == 10 || rm == 11 || rm == 13 || rm == 14;
}

void CP15State::write(int cp, int op1, int rn, int rm, int op2, uint32_t value) {
    if (is_cache_maintenance(cp, op1, rn, rm)) return;
    if (cp == 15 && op1 == 0 && rm == 0) {
        if (rn == 1 && op2 == 0) { sctlr = value; return; }
        if (rn == 2 && op2 == 0) { ttbr0 = value; return; }
        if (rn == 2 && op2 == 1) { ttbr1 = value; return; }
        if (rn == 2 && op2 == 2) { ttbcr = value; return; }
        if (rn == 3 && op2 == 0) { dacr = value; return; }
    }
    if (cp == 15 && op1 == 0 && rn == 13 && rm == 0 && op2 >= 1 && op2 <= 4) {
        if (op2 == 1) context_id = value; else thread_ids[op2 - 2] = value;
        return;
    }
    storage_[key(cp, op1, rn, rm, op2)] = value;
}

uint32_t CP15State::read(int cp, int op1, int rn, int rm, int op2) const {
    if (cp == 15 && op1 == 0 && rm == 0) {
        if (rn == 1 && op2 == 0) return sctlr;
        if (rn == 2 && op2 == 0) return ttbr0;
        if (rn == 2 && op2 == 1) return ttbr1;
        if (rn == 2 && op2 == 2) return ttbcr;
        if (rn == 3 && op2 == 0) return dacr;
    }
    if (cp == 15 && op1 == 0 && rn == 13 && rm == 0 && op2 >= 1 && op2 <= 4)
        return op2 == 1 ? context_id : thread_ids[op2 - 2];
    std::map<Key, uint32_t>::const_iterator it = storage_.find(key(cp, op1, rn, rm, op2));
    return it == storage_.end() ? 0 : it->second;
}

} }
