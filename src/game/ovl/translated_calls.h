#pragma once
#include <runtime/recomp/rc_runtime.h>
#include <rac/ps2/ee_memory.h>
#include <initializer_list>

namespace rac2::game {

// Temporary EE calling convention for an update with translated children.
// The caller supplies its relocated code base and the return offsets of its calls.
struct TranslatedCalls {
    rc::Ctx& cpu;
    uint32_t sp;
    uint32_t base;
    explicit TranslatedCalls(rc::Ctx& c, uint32_t base) : cpu(c), sp(c.r32(29)), base(base) {}

    struct Frame {
        TranslatedCalls& calls;
        uint64_t ra;
        uint32_t parent;
        Frame(TranslatedCalls& c, int size, int offset, int saved) : calls(c), ra(c.cpu.gpr[31].lo), parent(c.sp) {
            c.sp -= size;
            c.cpu.set32(29, c.sp);
            for (int i = 0; i < saved; ++i)
                ee_write(c.sp + offset + 8 * i, c.cpu.gpr[16 + i].lo);
            ee_write(c.sp + offset + 8 * saved, ra);
        }
        Frame(const Frame&) = delete;
        Frame& operator=(const Frame&) = delete;
        ~Frame() {
            calls.sp = parent;
            calls.cpu.set32(29, parent);
            calls.cpu.gpr[31].lo = ra;
        }
    };
    void link(uint32_t next) { cpu.set32(31, base + next); }
    uint32_t call(uint32_t target, uint32_t next, std::initializer_list<uint32_t> args = {}) {
        int i = 4;
        for (auto arg : args)
            cpu.set32(i++, arg);
        link(next);
        rc::call(cpu, target);
        return cpu.r32(2);
    }
};

} // namespace rac2::game
