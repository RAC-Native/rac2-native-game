#ifndef RAC2_RUNTIME_VU_INTERPRETER_H
#define RAC2_RUNTIME_VU_INTERPRETER_H

#include <cstdint>
#include <array>
#include <cstddef>

#include <functional>
#include <vector>

namespace rac2 {

struct GsPrimitive {
    float x, y, z;
    uint8_t r, g, b, a;
    float u, v;
    uint64_t prim;
    bool adc;
};

struct alignas(16) VUVector {
    union {
        float f[4];
        uint32_t u[4];
        int32_t s[4];
        float v[4];  // (the ported macro-mode code's name for the lanes)
    };
};

struct VUState {
    std::array<VUVector, 32> vf;      // vf00 to vf31
    std::array<int16_t, 16> vi;        // vi00 to vi15
    VUVector acc;                      // Accumulator
    float q;                           // Q register
    float i;                           // I register
    float r;                           // R register
    float p;                           // P register
    uint32_t macflag;                  // MAC status flags (16-bit)
    uint32_t statusflag;               // Status flags (12-bit)
    uint32_t clipflag;                 // Clip flags (24-bit)
    uint32_t mac_visible;              // MAC flags as seen by FMxxx (4-instruction latency), set by execute_microprogram
    uint32_t status_visible = 0;       // the status flag as FSxxx see it (the same latency)
    uint32_t clip_visible = 0;         // the clip flag as FCxxx see it (the same latency)
    alignas(16) std::array<uint8_t, 16384> mem; // VU data memory (16KB; covers VU0 4KB + VU1 16KB)
    std::vector<GsPrimitive> xgkick_primitives; // Extracted primitives from XGKICK
    std::function<void(uint32_t)> xgkick_hook;    // when set, XGKICK hands it the packet's quadword address instead
    uint32_t xtop = 0;                            // VIF1's TOP as XTOP reads it (set at the program's start)
    uint32_t data_gen = 0;  // (host, the MRP) bumped by each program start and each UNPACK outside the double buffer
};

// Represents a 128-bit general purpose Emotion Engine CPU register
struct u128 {
    uint64_t lo;
    uint64_t hi;
};

/**
 * execute_cop2_instruction
 * Decodes and executes a single 32-bit COP2 MIPS instruction.
 * Moves data between registers and modifies VUState accordingly.
 */
void execute_cop2_instruction(VUState& state, uint32_t opcode, u128* ee_gprs, bool is_macro_mode = false);

// The pipeline state of a running micro program: its pc, the branch in its delay slot, the E bit's
// countdown, the MAC / status / clip flags' 4-instruction delay, the EFU's Q in flight, the pending XGKICK.
struct VuPipe {
    uint32_t pc = 0;
    size_t size = 0;
    bool branch_pending = false;
    uint32_t branch_target = 0;
    bool halt_pending = false;
    int halt_delay = 0;
    bool halted = true;
    uint32_t mac_ring[4] = {};
    uint32_t status_ring[4] = {};
    uint32_t clip_ring[4] = {};
    uint64_t issued = 0;
    bool q_pending = false;
    float q_next = 0.0f;
    uint64_t q_ready = 0;
    int kick_delay = 0;
    uint32_t kick_addr = 0;
    // (fast ports, the fast form: one call runs many instructions) set when the call ended on
    // a taken backward jump, the step the caller's spin detection looks at (pc after < pc before)
    bool back_jump = false;
    // (fast ports) the instruction count a caller will not run past: a call stops before a block that would
    // pass it (the exact step function then runs the last instructions one by one)
    uint64_t issue_limit = ~0ull;
    // (RAC2_VU_HZ, the interpreter's integer branch hazard) the integer register the previous instruction wrote and its value before
    int vi_hz_reg = -1;
    int16_t vi_hz_old = 0;
    uint32_t pc_mask = 0xffffffffu;  // (VuMicroRun::set_pc_mask: the interpreter's wrap of branch targets)
    // (the FMAC stalls, vu_stall.h) the cycle count (an instruction: 1 + its stall), the cycle each of the last four instructions issued
    // at (the flags' ring), the cycle each VF lane's pending write lands at
    uint64_t cycle = 0;
    uint64_t ring_cycle[4] = {};
    uint64_t vf_ready[32][4] = {};
};
// A ported micro program: runs the instruction at pipe.pc as the interpreter
// would; false once halted or past the memory.
using VuNativeStep = bool (*)(VUState& state, VuPipe& pipe);
// The port for the code at a pc (null: none): where a running port goes when the program leaves its code.
using VuResolve = VuNativeStep (*)(uint32_t pc);

// A micro program run one instruction at a time (the VU0 beside the EE: the EE interpreter
// steps it as it goes); execute_microprogram runs one to its end. With a native step set, the
// ported program runs instead of the interpreter.
class VuMicroRun {
public:
    void start(VUState& state, const uint64_t* micromem, size_t micromem_size, uint32_t start_pc, VuNativeStep native = nullptr);
    bool step();    // one instruction; false once halted (E bit) or past the memory
    void finish();  // the pending XGKICK / Q landed
    bool running() const { return st_ != nullptr && !p_.halted; }
    uint32_t pc() const { return p_.pc; }
    const VuPipe& pipe() const { return p_; }
    void limit_issue(uint64_t n) { p_.issue_limit = n; }  // (a fast port does not run past n instructions in all)
    // branch / jump targets wrap with this mask (VU1's 2048-instruction micro memory: 0x7ff; default none: a target past the program stops it)
    void set_pc_mask(uint32_t m) { p_.pc_mask = m; }
    // (testing) the same run, at the same point, on the interpreter over the registers `s`: a port checked step by step
    VuMicroRun shadow(VUState& s) const {
        VuMicroRun r = *this;
        r.st_ = &s;
        r.native_ = nullptr;
        return r;
    }
    bool ported() const { return native_ != nullptr; }
    // a port that leaves its code goes on as the port `r` finds for the pc there, else on the interpreter
    void set_resolver(VuResolve r) { resolve_ = r; }
    void set_pipe(const VuPipe& p) { p_ = p; }  // (testing: a recorded run resumed, vu0::replay_releases)
    VuPipe& pipe_mut() { return p_; }           // (vu0: the turns of a spin loop counted without running them)

private:
    VUState* st_ = nullptr;
    const uint64_t* mem_ = nullptr;
    VuNativeStep native_ = nullptr;
    VuResolve resolve_ = nullptr;
    VuPipe p_;
};

/**
 * execute_microprogram
 * Executes a VU microprogram from the given micromemory buffer starting at start_pc.
 * Halts execution when the E-bit is encountered and its delay slot is executed.
 */
void execute_microprogram(VUState& state, const uint64_t* micromem, size_t micromem_size, uint32_t start_pc,
                          uint64_t max_instructions = 2000000, VuNativeStep native = nullptr);

} // namespace rac2

#endif // RAC2_RUNTIME_VU_INTERPRETER_H
