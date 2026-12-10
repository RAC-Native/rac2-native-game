// The VU1 side of the VIF1 path (hardware layer): the VIF1 registers (cycle, mode / mask,
// row / column, BASE / OFFSET / TOPS double buffering, ITOP), its commands that feed VU1 (UNPACK
// into the 16 KB data memory, MPG into the 16 KB micro memory) and the microprogram starts
// (MSCAL / MSCALF / MSCNT). A started program runs as the ported C++ program registered for the
// code then in micro memory (src/game ports, proved against the VU interpreter running the
// original); with RAC2_VU1_INTERP set, or for code with no port, the VU interpreter runs the
// uploaded code itself (ADR 0005: the coprocessor backend, a debug / reference path) -- by
// default an unported program is skipped and logged once. XGKICK hands the GIF packet at a
// data memory address to a sink (the GS, path 1).
#ifndef RAC2_RUNTIME_VU_VU1_H
#define RAC2_RUNTIME_VU_VU1_H

#include <runtime/vu/vu_interpreter.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <functional>

namespace rac2::vu1 {

// A GIF packet out of VU1 memory: `qwc` quadwords (wrapped out of the 16 KB memory, contiguous).
using KickSink = std::function<void(const uint8_t* data, uint32_t qwc)>;
// A ported microprogram: runs from instruction `start` on the VU1 registers / memory of `vu`
// until its end (E bit), calling `kick(qword address)` for each XGKICK.
using ProgramFn = void (*)(VUState& vu, uint32_t start, const std::function<void(uint32_t)>& kick);

struct Vu1 {
    VUState st{};                                  // registers and the 16 KB data memory
    std::array<uint64_t, 2048> micro{};            // the 16 KB micro memory
    uint32_t cl = 1, wl = 1, mode = 0, mask = 0;   // STCYCL, STMOD, STMASK
    uint32_t row[4] = {}, col[4] = {};             // STROW, STCOL
    uint32_t base = 0, ofst = 0, tops = 0, top = 0, itops = 0, itop = 0;
    bool dbf = false;
    uint32_t next_pc = 0;                          // where MSCNT resumes
};

Vu1& vu1_global();
// Testing: run every program on the interpreter; see every kicked packet.
extern bool g_force_interpreter;
// A start on code with no port runs on the interpreter (instead of being skipped).
extern bool g_interpreter_fallback;
extern thread_local uint32_t g_last_start;  // the micro address of the program started last on this thread (testing)
// (testing, RAC2_PASS_STATS) the program started last on this thread: its port's index + 1 (program_name), 0 for none
extern thread_local uint32_t g_last_prog;
const char* program_name(uint32_t prog);
// its code's hash (as tools/codegen/vu registers it; 0 for none)
uint64_t program_hash(uint32_t prog);
// (testing, RAC2_PASS_STATS) the VU1 time per program (ns), indexed as g_last_prog; at most kStatProgs
constexpr uint32_t kStatProgs = 512;
extern uint64_t g_prog_ns[kStatProgs], g_prog_runs[kStatProgs];
// (the debug tools, src/_devtools: the Rendering tab's layers) the registered programs (program_name / program_hash take
// 1 .. program_count); bit n of g_layers_hidden: program n's starts are not run (what it draws is not drawn), n < 64;
// g_layer_starts[n]: its starts so far
constexpr uint32_t kLayerProgs = 64;
uint32_t program_count();
extern std::atomic<uint64_t> g_layers_hidden;
extern std::atomic<uint64_t> g_layer_starts[kLayerProgs];
extern KickSink g_kick_tap;
using StartHook = std::function<bool(Vu1& vu, uint32_t start, uint64_t hash, ProgramFn fn, const std::function<void(uint32_t)>& kick)>;
extern StartHook g_start_hook;
// (the MRP, mrp::moby_job_record) called after each UNPACK with its code and the data memory address it started at (TOPS added)
using UnpackHook = void (*)(VUState& st, uint32_t code, uint32_t addr);
extern UnpackHook g_unpack_hook;

// Registers the port of the microprogram whose `n` instructions, loaded at micro address `addr`,
// hash (fnv1a64 of their little-endian 64-bit words) to `hash`.
void register_program(uint32_t addr, uint32_t n, uint64_t hash, ProgramFn fn, const char* name);
uint64_t code_hash(const uint64_t* words, uint32_t n);
// A hand port (src/game, rule 2) in place of a registered port's run from one start: `hash` the registered program's, `start`
// its start, (`addr2`, `n2`, `hash2`) a second code range it needs (0 words: none), `vi_scratch` the integer registers
// (bit n: vi n) it may leave otherwise than the program (scratch ones no start reads first). The function returns false to leave
// that start to the generated port (it must not have changed the state then). RAC2_VU1_HAND=0: none run;
// RAC2_VU1_HAND_VERIFY=1: both run on copies of the state, the kicks, the data memory and the registers compared (the vi not in
// `vi_scratch`, the vf in `vf_keep`: bit n, vf n).
using HandFn = bool (*)(VUState& st, const std::function<void(uint32_t)>& kick);
void register_hand_port(uint64_t hash, uint32_t start, uint32_t addr2, uint32_t n2, uint64_t hash2, uint16_t vi_scratch, HandFn fn, const char* name,
                        uint32_t vf_keep = 7u << 21);
// (testing) the hand ports' verify counts (stderr), at exit
void hand_verify_report();
// (for a hand port, while it runs) the generated port it stands in for, run on `st` from the same start: how a hand port that
// learns from the original (src/game/render/vu1_moby.cpp) runs it on states of its own
void run_original(VUState& st, const std::function<void(uint32_t)>& kick);
// (the same) the generated port run on `st` from another of its starts
void run_original_at(VUState& st, uint32_t start, const std::function<void(uint32_t)>& kick);
// (testing, RAC2_VU1_VERIFY) a port's step functions: the fast form and the exact one, compared step by step with the interpreter
void register_program_steps(uint64_t hash, VuNativeStep fast, VuNativeStep exact);
// The fast step of the port for the code at `pc` of VU1's micro memory (null: none): a ported run's resolver (VuMicroRun::set_resolver).
VuNativeStep port_step_at(uint32_t pc);
// Testing (RAC2_VU_FALLBACK=1): the program starts no port ran (skipped, or on the interpreter with RAC2_VU1_INTERP), per start and micro image (stderr).
void fallback_report();

// The VIF1 commands that concern VU1. `code` is the VIF code, `data` its data (size known to the
// caller: vif_data_bytes). Returns false for commands that are not VU1's (DIRECT, ...).
bool vif1_command(Vu1& vu, uint32_t code, const uint8_t* data, const KickSink& kick);
// The bytes of data that follow VIF code `code` with the current cycle setting (0: none).
uint32_t vif_data_bytes(const Vu1& vu, uint32_t code);

// Starts the program at instruction `start` (MSCAL's address / 8) with the double buffer swap.
void start_program(Vu1& vu, uint32_t start, const KickSink& kick);
// Runs the program at `start` with the VU interpreter on the uploaded micro memory (the
// reference the ports are proved against).
void run_interpreter(Vu1& vu, uint32_t start, const std::function<void(uint32_t)>& kick);
// The length in quadwords of the GIF packet (up to its EOP) at quadword `addr` of VU memory.
uint32_t gif_packet_qwc(const VUState& st, uint32_t addr);
// Testing: RAC2_VU1_BADCAP=<start, hex> keeps the state each start of that program begins on; badcap_save writes the last one kept (false:
// none). replay runs a state so written on the interpreter and prints its kicked vertices (RAC2_VU1_REPLAY=<file>, rac2-boot).
bool badcap_save(const char* path);
int replay(const char* path);

}  // namespace rac2::vu1

#endif
