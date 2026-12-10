// The EE kernel at a high level: see rc_kernel.h. Structures and numbers: the PS2 kernel's public interface
// (ps2sdk's kernel.h: ee_thread_t, ee_sema_t, the syscall numbers).
#include <runtime/recomp/rc_kernel.h>
#include <runtime/recomp/rc_hw.h>

#include <platform/platform.h>
#include <rac/profiler/stall_dump.h>
#include <runtime/sif/sif_rpc.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <map>
#include <memory>
#include <vector>

namespace rac2::rc {

namespace {

// --- EE memory --------------------------------------------------------------------------------------------------
uint32_t r32(uint32_t a) { return rd<uint32_t>(a); }
void w32(uint32_t a, uint32_t v) { wr<uint32_t>(a, v); }
void w64(uint32_t a, uint64_t v) { wr<uint64_t>(a, v); }

constexpr int THS_RUN = 0x01, THS_READY = 0x02, THS_WAIT = 0x04, THS_SUSPEND = 0x08, THS_DORMANT = 0x10;
constexpr int WAIT_NONE = 0, WAIT_SLEEP = 1, WAIT_SEMA = 2;
constexpr int kMaxThreads = 256;
constexpr std::size_t kFiberStack = 8u << 20;  // (the host frames of the EE calls: a deep call chain fits)
constexpr uint32_t kThreadReserve = 0x2a0;     // the kernel's reserve at a thread stack's top
constexpr uint32_t kHandlerStackTop = 0x00080000u;  // the interrupt handlers' stack: kernel memory, below the game's

struct Thread {
    int id = 0;
    int status = THS_DORMANT;
    uint32_t param = 0, func = 0, stack = 0, stack_size = 0, gp = 0, attr = 0, option = 0;
    int init_prio = 0, prio = 0;
    int wait = WAIT_NONE, wait_id = 0, wakeups = 0;
    bool suspended = false;
    uint32_t start_arg = 0;
    Ctx ctx{};
    platform::Fiber* fiber = nullptr;
    int32_t wait_result = 0;
};

struct Sema {
    int count = 0, max = 0, init = 0;
    uint32_t attr = 0, option = 0;
    std::deque<int> waiters;
};

struct Handler {
    int id;
    uint32_t fn, arg, gp;
};

struct Alarm {
    int id;
    uint64_t at;  // in half hsyncs
    uint32_t fn, arg, gp;
};

struct Kernel {
    std::vector<std::unique_ptr<Thread>> threads = std::vector<std::unique_ptr<Thread>>(kMaxThreads);
    std::map<int, Sema> semas;
    int next_sema = 1;
    std::deque<int> ready;  // ids, in order
    Thread* cur = nullptr;
    std::map<int, std::vector<Handler>> intc, dmac;
    uint32_t intc_mask = 0, dmac_mask = 0;
    int next_handler = 1;
    std::vector<Alarm> alarms;
    int next_alarm = 1;
    uint64_t time = 0;  // half hsyncs (NTSC: 525 per vsync)
    uint64_t vsyncs = 0;
    int handler_depth = 0;
    std::deque<std::pair<bool, int>> pending;  // interrupts raised in a handler: (DMAC?, cause), after it
    Ctx handler_ctx[4]{};
    uint32_t vsync_flag = 0, vsync_csr = 0;
    uint32_t gs_imr = 0x7f00;
    uint32_t heap_end = 0;
    std::map<uint32_t, uint32_t> sif_regs;
    std::map<int, uint32_t> user_syscalls;  // SetSyscall: a handler in the game's code
    bool main_exited = false;
    bool trace = std::getenv("RAC2_TRACE_SYSCALLS") != nullptr;
    std::string boot_path;
};
Kernel& K() {
    static Kernel k;
    return k;
}

Thread* thread(int id) { return id > 0 && id < kMaxThreads ? K().threads[static_cast<size_t>(id)].get() : nullptr; }

// --- scheduling -------------------------------------------------------------------------------------------------
void ready_remove(int id) {
    auto& q = K().ready;
    q.erase(std::remove(q.begin(), q.end(), id), q.end());
}
void make_ready(Thread* t, bool front = false) {
    t->status = THS_READY;
    t->wait = WAIT_NONE;
    ready_remove(t->id);
    if (front) K().ready.push_front(t->id);
    else K().ready.push_back(t->id);
}
Thread* best() {
    Thread* b = nullptr;
    for (int id : K().ready) {
        Thread* t = thread(id);
        if (t != nullptr && !t->suspended && (b == nullptr || t->prio < b->prio)) b = t;
    }
    return b;
}
// Runs `to` (nullptr: the host) in place of the running fiber.
uint64_t g_switches = 0;
void switch_to(Thread* to) {
    Kernel& k = K();
    Thread* from = k.cur;
    if (to != nullptr) {
        ready_remove(to->id);
        to->status = THS_RUN;
    }
    k.cur = to;
    if (from == to) return;
    ++g_switches;
    platform::fiber_switch(from ? from->fiber : platform::fiber_host(), to ? to->fiber : platform::fiber_host());
}
// The running thread stops (it waits, or exited): the best ready one runs, or the host.
void block_current() { switch_to(best()); }
// The running thread goes on unless a better one is ready (it is then first of its priority again).
void preempt_check() {
    Kernel& k = K();
    if (k.cur == nullptr || k.handler_depth > 0) return;
    Thread* b = best();
    if (b == nullptr || b->prio >= k.cur->prio) return;
    make_ready(k.cur, true);
    switch_to(b);
}

void thread_entry(void* p) {
    Thread* t = static_cast<Thread*>(p);
    rc::call(t->ctx, t->func);
    // (the function returned: ExitThread)
    if (t->id == 1) K().main_exited = true;
    t->status = THS_DORMANT;
    block_current();
    std::abort();  // (a dormant thread's fiber is never resumed)
}

void start_thread(Thread* t, uint32_t arg) {
    if (t->fiber != nullptr) platform::fiber_destroy(t->fiber);
    t->fiber = platform::fiber_create(kFiberStack, thread_entry, t);
    if (t->fiber == nullptr) {
        std::fprintf(stderr, "[kernel] no host stack for thread %d\n", t->id);
        std::abort();
    }
    t->ctx = Ctx{};
    t->ctx.set32(4, static_cast<int32_t>(arg));
    t->ctx.set32(28, static_cast<int32_t>(t->gp));
    t->ctx.set32(29, static_cast<int32_t>(t->stack + t->stack_size - kThreadReserve));
    t->ctx.set32(31, 0);
    t->prio = t->init_prio;
    t->wakeups = 0;
    t->suspended = false;
    make_ready(t);
}

// --- handlers ---------------------------------------------------------------------------------------------------
void run_handler(uint32_t fn, uint32_t gp, uint32_t a0, uint32_t a1, uint32_t a2) {
    Kernel& k = K();
    if (k.handler_depth >= 4) {
        std::fprintf(stderr, "[kernel] interrupt handlers nested too deep\n");
        return;
    }
    Ctx& c = k.handler_ctx[k.handler_depth];
    c = Ctx{};
    c.set32(4, static_cast<int32_t>(a0));
    c.set32(5, static_cast<int32_t>(a1));
    c.set32(6, static_cast<int32_t>(a2));
    c.set32(28, static_cast<int32_t>(gp));
    c.set32(29, static_cast<int32_t>(kHandlerStackTop - 0x10 - 0x4000u * static_cast<uint32_t>(k.handler_depth)));
    c.set32(31, 0);
    ++k.handler_depth;
    rc::call(c, fn);
    --k.handler_depth;
}

void run_handlers(std::map<int, std::vector<Handler>>& m, uint32_t mask, int cause) {
    if ((mask & (1u << cause)) == 0) return;
    auto it = m.find(cause);
    if (it == m.end()) return;
    const std::vector<Handler> hs = it->second;  // (a handler may remove itself)
    for (const Handler& h : hs) {
        if (K().handler_depth >= 4) {  // (run_handler refuses: no context of it to read)
            run_handler(h.fn, h.gp, static_cast<uint32_t>(cause), h.arg, 0);
            break;
        }
        run_handler(h.fn, h.gp, static_cast<uint32_t>(cause), h.arg, 0);
        // (a negative return stops the chain)
        if (static_cast<int32_t>(K().handler_ctx[K().handler_depth].gpr[2].lo) < 0) break;
    }
}

void fire_alarms(uint64_t until) {
    Kernel& k = K();
    for (;;) {
        auto it = std::min_element(k.alarms.begin(), k.alarms.end(), [](const Alarm& a, const Alarm& b) { return a.at < b.at; });
        if (it == k.alarms.end() || it->at > until) return;
        const Alarm a = *it;
        k.alarms.erase(it);
        if (k.time < a.at) k.time = a.at;
        run_handler(a.fn, a.gp, static_cast<uint32_t>(a.id), static_cast<uint32_t>((a.at / 2) & 0xffff), a.arg);
        // the threads it woke run before the next alarm
        if (Thread* t = best()) switch_to(t);
    }
}

// --- syscalls ---------------------------------------------------------------------------------------------------
uint32_t A(const Ctx& c, int i) { return static_cast<uint32_t>(c.gpr[4 + i].lo); }
void ret(Ctx& c, int32_t v) { c.set32(2, v); }

const char* syscall_name(int n) {
    switch (n) {
    case 0x02: return "SetGsCrt";
    case 0x04: return "Exit";
    case 0x10: return "AddIntcHandler";
    case 0x11: return "RemoveIntcHandler";
    case 0x12: return "AddDmacHandler";
    case 0x13: return "RemoveDmacHandler";
    case 0x14: return "EnableIntc";
    case 0x15: return "DisableIntc";
    case 0x16: return "EnableDmac";
    case 0x17: return "DisableDmac";
    case 0x20: return "CreateThread";
    case 0x21: return "DeleteThread";
    case 0x22: return "StartThread";
    case 0x23: return "ExitThread";
    case 0x25: return "TerminateThread";
    case 0x29: return "ChangeThreadPriority";
    case 0x2b: return "RotateThreadReadyQueue";
    case 0x2f: return "GetThreadId";
    case 0x30: return "ReferThreadStatus";
    case 0x32: return "SleepThread";
    case 0x33: return "WakeupThread";
    case 0x34: return "iWakeupThread";
    case 0x37: return "SuspendThread";
    case 0x39: return "ResumeThread";
    case 0x3c: return "SetupThread";
    case 0x3d: return "SetupHeap";
    case 0x3e: return "EndOfHeap";
    case 0x40: return "CreateSema";
    case 0x41: return "DeleteSema";
    case 0x42: return "SignalSema";
    case 0x43: return "iSignalSema";
    case 0x44: return "WaitSema";
    case 0x45: return "PollSema";
    case 0x64: return "FlushCache";
    case 0x68: return "iFlushCache";
    case 0x4a: return "SetOsdConfigParam";
    case 0x4b: return "GetOsdConfigParam";
    case 0x73: return "SetVSyncFlag";
    case 0x74: return "SetSyscall";
    case 0x76: return "sceSifDmaStat";
    case 0x77: return "sceSifSetDma";
    case 0x79: return "sceSifSetReg";
    case 0x7a: return "sceSifGetReg";
    case 0xfc: return "SetAlarm";
    default: return "?";
    }
}

bool sema_signal_id(int id) {
    Kernel& k = K();
    auto it = k.semas.find(id);
    if (it == k.semas.end()) return false;
    Sema& s = it->second;
    if (!s.waiters.empty()) {
        Thread* t = thread(s.waiters.front());
        s.waiters.pop_front();
        if (t != nullptr) {
            t->wait_result = id;
            make_ready(t);
        }
    } else {
        ++s.count;
    }
    return true;
}

void sema_signal(int id, Ctx& c) { ret(c, sema_signal_id(id) ? id : -1); }

void do_syscall(Ctx& c, int n, bool from_handler) {
    Kernel& k = K();
    switch (n) {
    case 0x02: ret(c, 0); return;  // SetGsCrt(interlace, mode, field): the GS layer reads the registers it sets
    case 0x04:                     // Exit
        std::fprintf(stderr, "[kernel] Exit(%d)\n", static_cast<int32_t>(A(c, 0)));
        k.main_exited = true;
        if (k.cur) { k.cur->status = THS_DORMANT; block_current(); }
        return;
    case 0x10: case 0x12: {  // AddIntcHandler / AddDmacHandler(cause, handler, next, arg)
        auto& m = n == 0x10 ? k.intc : k.dmac;
        const Handler h{k.next_handler++, A(c, 1), A(c, 3), static_cast<uint32_t>(c.gpr[28].lo)};
        auto& v = m[static_cast<int>(A(c, 0))];
        if (static_cast<int32_t>(A(c, 2)) < 0) v.insert(v.begin(), h);
        else v.push_back(h);
        ret(c, h.id);
        return;
    }
    case 0x11: case 0x13: {  // RemoveIntcHandler / RemoveDmacHandler(cause, id)
        auto& v = (n == 0x11 ? k.intc : k.dmac)[static_cast<int>(A(c, 0))];
        const int id = static_cast<int>(A(c, 1));
        v.erase(std::remove_if(v.begin(), v.end(), [id](const Handler& h) { return h.id == id; }), v.end());
        ret(c, 0);
        return;
    }
    case 0x14: case 0x15: case 0x16: case 0x17: {  // _Enable/_DisableIntc / Dmac(cause)
        uint32_t& m = n < 0x16 ? k.intc_mask : k.dmac_mask;
        const uint32_t bit = 1u << (A(c, 0) & 31);
        const bool was = (m & bit) != 0;
        if (n == 0x14 || n == 0x16) m |= bit;
        else m &= ~bit;
        ret(c, was ? 1 : 0);
        return;
    }
    case 0xfc: {  // SetAlarm(time in hsyncs, handler, arg)
        const Alarm a{k.next_alarm++, k.time + 2ull * (A(c, 0) & 0xffff), A(c, 1), A(c, 2), static_cast<uint32_t>(c.gpr[28].lo)};
        k.alarms.push_back(a);
        ret(c, a.id);
        return;
    }
    case 0xfd: case 0xfe: {  // ReleaseAlarm(id)
        const int id = static_cast<int>(A(c, 0));
        k.alarms.erase(std::remove_if(k.alarms.begin(), k.alarms.end(), [id](const Alarm& a) { return a.id == id; }), k.alarms.end());
        ret(c, 0);
        return;
    }
    case 0x20: {  // CreateThread(ee_thread_t*)
        const uint32_t p = A(c, 0);
        int id = 2;
        while (id < kMaxThreads && k.threads[static_cast<size_t>(id)] != nullptr) ++id;
        if (id == kMaxThreads) { ret(c, -1); return; }
        auto t = std::make_unique<Thread>();
        t->id = id;
        t->param = p;
        t->func = r32(p + 0x04);
        t->stack = r32(p + 0x08);
        t->stack_size = r32(p + 0x0c);
        t->gp = r32(p + 0x10);
        t->init_prio = t->prio = static_cast<int>(r32(p + 0x14));
        t->attr = r32(p + 0x1c);
        t->option = r32(p + 0x20);
        k.threads[static_cast<size_t>(id)] = std::move(t);
        ret(c, id);
        return;
    }
    case 0x21: {  // DeleteThread(id)
        Thread* t = thread(static_cast<int>(A(c, 0)));
        if (t == nullptr || t->status != THS_DORMANT || t == k.cur) { ret(c, -1); return; }
        ready_remove(t->id);
        platform::fiber_destroy(t->fiber);
        k.threads[static_cast<size_t>(t->id)].reset();
        ret(c, 0);
        return;
    }
    case 0x22: {  // StartThread(id, arg)
        Thread* t = thread(static_cast<int>(A(c, 0)));
        if (t == nullptr || t->status != THS_DORMANT) { ret(c, -1); return; }
        start_thread(t, A(c, 1));
        ret(c, t->id);
        if (!from_handler) preempt_check();
        return;
    }
    case 0x23: case 0x24:  // ExitThread / ExitDeleteThread
        if (k.cur == nullptr) return;
        if (k.cur->id == 1) k.main_exited = true;
        k.cur->status = THS_DORMANT;
        block_current();
        std::abort();
    case 0x25: case 0x26: {  // TerminateThread(id)
        Thread* t = thread(static_cast<int>(A(c, 0)));
        if (t == nullptr || t == k.cur) { ret(c, -1); return; }
        ready_remove(t->id);
        for (auto& [sid, s] : k.semas) s.waiters.erase(std::remove(s.waiters.begin(), s.waiters.end(), t->id), s.waiters.end());
        t->status = THS_DORMANT;
        t->wait = WAIT_NONE;
        ret(c, 0);
        return;
    }
    case 0x29: case 0x2a: {  // ChangeThreadPriority(id, prio)
        Thread* t = static_cast<int>(A(c, 0)) == 0 ? k.cur : thread(static_cast<int>(A(c, 0)));
        if (t == nullptr) { ret(c, -1); return; }
        const int old = t->prio;
        t->prio = static_cast<int>(A(c, 1));
        ret(c, old);
        if (!from_handler) preempt_check();
        return;
    }
    case 0x2b: case 0x2c: {  // RotateThreadReadyQueue(prio)
        const int prio = static_cast<int>(A(c, 0));
        ret(c, prio);
        if (from_handler || k.cur == nullptr) {
            for (auto it = k.ready.begin(); it != k.ready.end(); ++it) {
                if (thread(*it) && thread(*it)->prio == prio) {
                    const int id = *it;
                    k.ready.erase(it);
                    k.ready.push_back(id);
                    break;
                }
            }
            return;
        }
        if (k.cur->prio == prio) {  // the running thread goes behind the others of its priority
            Thread* b = best();
            if (b != nullptr && b->prio <= prio) {
                make_ready(k.cur);
                switch_to(best());
            }
        }
        return;
    }
    case 0x2f: ret(c, k.cur ? k.cur->id : 0); return;  // GetThreadId
    case 0x30: case 0x31: {                               // ReferThreadStatus(id, info)
        Thread* t = static_cast<int>(A(c, 0)) == 0 ? k.cur : thread(static_cast<int>(A(c, 0)));
        if (t == nullptr) { ret(c, -1); return; }
        const uint32_t p = A(c, 1);
        if (p != 0) {
            w32(p + 0x00, static_cast<uint32_t>(t->status == THS_WAIT && t->suspended ? (THS_WAIT | THS_SUSPEND) : t->status));
            w32(p + 0x04, t->func);
            w32(p + 0x08, t->stack);
            w32(p + 0x0c, t->stack_size);
            w32(p + 0x10, t->gp);
            w32(p + 0x14, static_cast<uint32_t>(t->init_prio));
            w32(p + 0x18, static_cast<uint32_t>(t->prio));
            w32(p + 0x1c, t->attr);
            w32(p + 0x20, t->option);
            w32(p + 0x24, static_cast<uint32_t>(t->wait));
            w32(p + 0x28, static_cast<uint32_t>(t->wait_id));
            w32(p + 0x2c, static_cast<uint32_t>(t->wakeups));
        }
        ret(c, t->status);
        return;
    }
    case 0x32:  // SleepThread
        if (k.cur == nullptr) { ret(c, 0); return; }
        if (k.cur->wakeups > 0) {
            --k.cur->wakeups;
            ret(c, k.cur->id);
            return;
        }
        k.cur->status = THS_WAIT;
        k.cur->wait = WAIT_SLEEP;
        block_current();
        ret(c, k.cur ? k.cur->id : 0);
        return;
    case 0x33: case 0x34: {  // WakeupThread(id)
        Thread* t = thread(static_cast<int>(A(c, 0)));
        if (t == nullptr || t == k.cur) { ret(c, -1); return; }
        if (t->status == THS_WAIT && t->wait == WAIT_SLEEP) make_ready(t);
        else ++t->wakeups;
        ret(c, t->id);
        if (!from_handler) preempt_check();
        return;
    }
    case 0x37: case 0x38: {  // SuspendThread(id)
        Thread* t = thread(static_cast<int>(A(c, 0)));
        if (t == nullptr || t == k.cur) { ret(c, -1); return; }
        t->suspended = true;
        ret(c, t->id);
        return;
    }
    case 0x39: case 0x3a: {  // ResumeThread(id)
        Thread* t = thread(static_cast<int>(A(c, 0)));
        if (t == nullptr) { ret(c, -1); return; }
        t->suspended = false;
        ret(c, t->id);
        if (!from_handler) preempt_check();
        return;
    }
    case 0x3c: {  // SetupThread(gp, stack, stack_size, args, root): the main thread's stack; the arguments
        const uint32_t gp = A(c, 0), size = A(c, 2), args = A(c, 3);
        uint32_t stack = A(c, 1);
        if (stack == 0xffffffffu) stack = 0x02000000u - size;
        if (k.cur != nullptr) {
            k.cur->gp = gp;
            k.cur->stack = stack;
            k.cur->stack_size = size;
        }
        if (args != 0) {  // {argc, argv[16], the strings}
            const uint32_t str = args + 4 + 16 * 4;
            w32(args, 1);
            w32(args + 4, str);
            for (size_t i = 0; i <= k.boot_path.size(); ++i) wr<uint8_t>(str + static_cast<uint32_t>(i), i < k.boot_path.size() ? static_cast<uint8_t>(k.boot_path[i]) : 0);
        }
        ret(c, static_cast<int32_t>(stack + size - kThreadReserve));
        return;
    }
    case 0x3d:  // SetupHeap(start, size)
        k.heap_end = A(c, 1) == 0xffffffffu ? (k.cur ? k.cur->stack : 0x02000000u) : A(c, 0) + A(c, 1);
        ret(c, static_cast<int32_t>(k.heap_end));
        return;
    case 0x3e: ret(c, static_cast<int32_t>(k.heap_end)); return;  // EndOfHeap
    case 0x40: {                                                     // CreateSema(ee_sema_t*)
        const uint32_t p = A(c, 0);
        Sema s;
        s.max = static_cast<int>(r32(p + 0x04));
        s.init = static_cast<int>(r32(p + 0x08));
        s.count = s.init;
        s.attr = r32(p + 0x10);
        s.option = r32(p + 0x14);
        const int id = k.next_sema++;
        k.semas[id] = s;
        ret(c, id);
        return;
    }
    case 0x41: {  // DeleteSema(id): its waiters go on (with an error)
        auto it = k.semas.find(static_cast<int>(A(c, 0)));
        if (it == k.semas.end()) { ret(c, -1); return; }
        for (int id : it->second.waiters)
            if (Thread* t = thread(id)) { t->wait_result = -1; make_ready(t); }
        k.semas.erase(it);
        ret(c, static_cast<int32_t>(A(c, 0)));
        if (!from_handler) preempt_check();
        return;
    }
    case 0x42: case 0x43:  // SignalSema / iSignalSema(id)
        sema_signal(static_cast<int>(A(c, 0)), c);
        if (!from_handler) preempt_check();
        return;
    case 0x44: {  // WaitSema(id)
        const int id = static_cast<int>(A(c, 0));
        auto it = k.semas.find(id);
        if (it == k.semas.end()) { ret(c, -1); return; }
        if (it->second.count > 0) {
            --it->second.count;
            ret(c, id);
            return;
        }
        if (k.cur == nullptr) {
            std::fprintf(stderr, "[kernel] WaitSema(%d) outside a thread\n", id);
            ret(c, -1);
            return;
        }
        Thread* self = k.cur;
        it->second.waiters.push_back(self->id);
        self->status = THS_WAIT;
        self->wait = WAIT_SEMA;
        self->wait_id = id;
        block_current();
        ret(c, self->wait_result);
        return;
    }
    case 0x45: case 0x46: {  // PollSema / iPollSema(id)
        auto it = k.semas.find(static_cast<int>(A(c, 0)));
        if (it == k.semas.end() || it->second.count <= 0) { ret(c, -1); return; }
        --it->second.count;
        ret(c, static_cast<int32_t>(A(c, 0)));
        return;
    }
    case 0x47: case 0x48: {  // ReferSemaStatus(id, info)
        auto it = k.semas.find(static_cast<int>(A(c, 0)));
        if (it == k.semas.end()) { ret(c, -1); return; }
        const uint32_t p = A(c, 1);
        w32(p + 0x00, static_cast<uint32_t>(it->second.count));
        w32(p + 0x04, static_cast<uint32_t>(it->second.max));
        w32(p + 0x08, static_cast<uint32_t>(it->second.init));
        w32(p + 0x0c, static_cast<uint32_t>(it->second.waiters.size()));
        w32(p + 0x10, it->second.attr);
        w32(p + 0x14, it->second.option);
        ret(c, static_cast<int32_t>(A(c, 0)));
        return;
    }
    case 0x4a: ret(c, 0); return;  // SetOsdConfigParam
    case 0x4b:                      // GetOsdConfigParam(p): English, 4:3, RGB
        w32(A(c, 0), 1u << 16);
        ret(c, 0);
        return;
    case 0x6f: w32(A(c, 0), 0); ret(c, 0); return;  // GetOsdConfigParam2
    case 0x5a: case 0x5b: case 0x83: ret(c, 0); return;  // kernel memory copies / searches (the libkernel's patches)
    case 0x61: case 0x62: ret(c, 0); return;              // EnableCache / DisableCache
    case 0x64: case 0x68:                                 // FlushCache: the code may have changed (an overlay)
        overlay_changed();
        ret(c, 0);
        return;
    case 0x6b: ret(c, 0); return;  // sceSifStopDma
    case 0x70: ret(c, static_cast<int32_t>(k.gs_imr)); return;  // GsGetIMR
    case 0x71: {                                                 // GsPutIMR
        const uint32_t old = k.gs_imr;
        k.gs_imr = A(c, 0);
        ret(c, static_cast<int32_t>(old));
        return;
    }
    case 0x73:  // SetVSyncFlag(flag, csr)
        k.vsync_flag = A(c, 0);
        k.vsync_csr = A(c, 1);
        ret(c, 0);
        return;
    case 0x74:  // SetSyscall(n, handler)
        k.user_syscalls[static_cast<int>(A(c, 0))] = A(c, 1);
        ret(c, 0);
        return;
    case 0x76: ret(c, -1); return;  // sceSifDmaStat: done (the transfers complete at once)
    case 0x77: case 0x78: {         // sceSifSetDma / sceSifSetDChain
        if (n == 0x77) ret(c, static_cast<int32_t>(sif_set_dma(A(c, 0), static_cast<int32_t>(A(c, 1)))));
        else ret(c, 0);
        return;
    }
    case 0x79: {  // sceSifSetReg(reg, value)
        const uint32_t old = k.sif_regs[A(c, 0)];
        k.sif_regs[A(c, 0)] = A(c, 1);
        ret(c, static_cast<int32_t>(old));
        return;
    }
    case 0x7a: {  // sceSifGetReg(reg): the IOP is up (SMFLG: SIF, CMD initialised, boot ended)
        const uint32_t r = A(c, 0);
        uint32_t v = k.sif_regs[r];
        if (r == 4) v |= 0x70000u;
        ret(c, static_cast<int32_t>(v));
        return;
    }
    case 0x7c: ret(c, 0); return;  // Deci2Call: no debugger
    case 0x7f: ret(c, 0x02000000); return;  // GetMemorySize
    case 0x82: ret(c, 0); return;           // _InitTLB
    default:
        std::fprintf(stderr, "[kernel] syscall %#x (%s) not handled, returns 0\n", n, syscall_name(n));
        ret(c, 0);
        return;
    }
}

}  // namespace

void kernel_syscall(Ctx& c, uint32_t pc) {
    Kernel& k = K();
    int n = static_cast<int32_t>(c.gpr[3].lo);
    const bool i_form = n < 0;
    if (i_form) n = -n;
    if (k.trace)
        std::fprintf(stderr, "[kernel] %08x thread %d: %s%s(%#x) a0 %08x a1 %08x a2 %08x a3 %08x\n", pc, k.cur ? k.cur->id : 0, i_form ? "i" : "",
                     syscall_name(n), n, A(c, 0), A(c, 1), A(c, 2), A(c, 3));
    // a syscall the game installed (SetSyscall) with a handler in its own code: that handler, as the kernel's table
    // would call it (the libkernel's kernel patches: FindAddress 0x83, kCopy 0x5a)
    const auto u = k.user_syscalls.find(n);
    if (u != k.user_syscalls.end() && u->second >= 0x00100000u && u->second < 0x02000000u) {
        rc::call(c, u->second);
        return;
    }
    do_syscall(c, n, i_form || k.handler_depth > 0);
}

void kernel_trace(bool on) { K().trace = on; }

void kernel_boot(uint32_t entry, const std::string& boot_path) {
    Kernel& k = K();
    k.boot_path = boot_path;
    auto t = std::make_unique<Thread>();
    t->id = 1;
    t->func = entry;
    t->stack = 0x01ffc000u;
    t->stack_size = 0x4000u;
    t->init_prio = 0;
    k.threads[1] = std::move(t);
    start_thread(k.threads[1].get(), 0);
    rac::stall::start(kernel_vsyncs);  // (testing, RAC2_STALL_DUMP)
}

void interrupt(bool dmac, int cause);

bool kernel_frame() {
    Kernel& k = K();
    const uint64_t t0 = k.vsyncs * 525;
    k.time = std::max(k.time, t0);
    ++k.vsyncs;
    rac::stall::test_point(k.vsyncs);  // (testing the dump, RAC2_STALL_TEST)
    if (k.vsync_flag != 0) {
        w32(k.vsync_flag, 1);
        if (k.vsync_csr != 0) w64(k.vsync_csr, 0x1000);  // GS CSR: the field
    }
    hw_intc_raise(kIntcVblankStart);
    interrupt(false, kIntcVblankStart);
    if (Thread* t = best()) switch_to(t);
    fire_alarms(t0 + 44);  // VBLANK end: 22 lines after the start
    k.time = std::max(k.time, t0 + 44);
    hw_intc_raise(kIntcVblankEnd);
    interrupt(false, kIntcVblankEnd);
    if (Thread* t = best()) switch_to(t);
    fire_alarms(t0 + 524);
    k.time = t0 + 525;
    return !k.main_exited;
}

uint64_t kernel_vsyncs() { return K().vsyncs; }
uint64_t kernel_time() { return K().time; }

// An interrupt: its handlers now, unless a handler runs (the EE masks interrupts in one): then after it.
void interrupt(bool dmac, int cause) {
    Kernel& k = K();
    if (k.handler_depth > 0) {
        k.pending.emplace_back(dmac, cause);
        return;
    }
    run_handlers(dmac ? k.dmac : k.intc, dmac ? k.dmac_mask : k.intc_mask, cause);
    while (!k.pending.empty()) {
        const auto [d, c] = k.pending.front();
        k.pending.pop_front();
        run_handlers(d ? k.dmac : k.intc, d ? k.dmac_mask : k.intc_mask, c);
    }
    preempt_check();
}

void kernel_intc(int cause) { interrupt(false, cause); }
void kernel_dmac(int channel) { interrupt(true, channel); }

int kernel_current_thread() { return K().cur ? K().cur->id : 0; }

uint64_t kernel_switches() { return g_switches; }

bool kernel_signal_sema(int id) { return sema_signal_id(id); }

void kernel_spin_wait() {
    Kernel& k = K();
    if (k.cur == nullptr || k.handler_depth > 0) return;
    make_ready(k.cur, true);  // (first of its priority: it goes on at the next event, before any lower thread)
    switch_to(nullptr);
}

}  // namespace rac2::rc
