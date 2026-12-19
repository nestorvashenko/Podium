#ifndef PODIUM_EMULATOR_CP15_STATE_H
#define PODIUM_EMULATOR_CP15_STATE_H

#include <cstdint>
#include <map>

namespace podium { namespace emulator {

// CP15 registers used by the ARMv7 short-descriptor MMU. Other registers
// are retained as read/write storage, matching the current Swift core.
class CP15State {
public:
    CP15State();
    uint32_t sctlr, ttbr0, ttbr1, ttbcr, dacr, context_id;
    uint32_t thread_ids[3];

    static bool is_cache_maintenance(int coprocessor, int opc1, int crn, int crm);
    void write(int coprocessor, int opc1, int crn, int crm, int opc2, uint32_t value);
    uint32_t read(int coprocessor, int opc1, int crn, int crm, int opc2) const;

private:
    typedef uint64_t Key;
    std::map<Key, uint32_t> storage_;
    static Key key(int coprocessor, int opc1, int crn, int crm, int opc2);
};

} }
#endif
