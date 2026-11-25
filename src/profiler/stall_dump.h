// The stall dump (testing, RAC2_STALL_DUMP=<seconds>; Linux): when the game's vsync count stays the same that long, every
// thread's stack, what each one waits on (the marks below: a stage's queue, a Vulkan fence and whether it has signalled,
// the queue's lock), the last Vulkan submits, then the process ends (_exit 86) -- a stalled game is never left running.
// No ptrace: the stacks come from a signal each thread takes (backtrace(3)), the addresses printed against the executable's
// load address for addr2line. Off (no RAC2_STALL_DUMP): a mark is one relaxed load of a static flag.
// Host code: no game decision here.
#pragma once

#include <cstdint>

namespace rac2::stall {

// (the switch) RAC2_STALL_DUMP set to a number of seconds > 0
bool on();
// the watcher started (once; nothing if off): `vsyncs` read every second
void start(std::uint64_t (*vsyncs)());

// a fence's state for the dump: 1 signalled, 0 not, < 0 unknown (queried from the watcher's thread)
using FenceQuery = int (*)(const void* ctx, std::uint64_t fence);

// (the calling thread) what it waits on, for the scope's life: `what` a static string, `obj` the object (a fence's handle,
// a queue's address), `arg` a number for the dump (a queue's depth, a slot)
class Wait {
public:
    Wait(const char* what, std::uint64_t obj = 0, std::uint64_t arg = 0, FenceQuery q = nullptr, const void* ctx = nullptr);
    ~Wait();
    Wait(const Wait&) = delete;
    Wait& operator=(const Wait&) = delete;

private:
    bool armed_;
};

// (the game's thread, at each vsync; testing the dump, RAC2_STALL_TEST=<vsync>) that vsync's thread stopped there for good
void test_point(std::uint64_t vsync);

// (any thread) a submit to a Vulkan queue: who, the queue, the fence it signals, a number (the slot)
void submit(const char* who, std::uint64_t queue, std::uint64_t fence, std::uint64_t arg = 0);

}  // namespace rac2::stall
