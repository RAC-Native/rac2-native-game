// The host's profiler (openly invented tooling, not a port; after rac1-native's src/profiler): where the time goes,
// stage by stage, on each of the host's threads (the window's, the game's, the VU1 stage's, the GS replica's, the
// drawing's, the sound's), on the GPU (timestamps around each command buffer, read back once its fence has signalled:
// never a stall), the threads' CPU time, the process's memory and the GPU's memory. Its view is the debug tools'
// Profiler tab (src/_devtools/dev_profiler.cpp); RAC2_PROFILER_DUMP, RAC2_PROFILER_CSV and RAC2_PROFILER_TRACE
// (docs/profiler.md) use it without the menu, also in rac2-boot.
//
// A host frame is the window thread's loop, from one frame_mark to the next: every stage's time in it, on any thread,
// is that frame's. The game's own frame is the vsync (59.94 a second); `vsyncs` is how many the game ran in it.
//
// Off (the tab closed, no overlay, no RAC2_PROFILER_*): every zone is one relaxed atomic load, nothing is queried.
// Host code: no game decision here.
#pragma once

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace rac2::prof {

// The host's threads (a stage runs on one of them).
enum Lane : int { kLaneMain, kLaneGame, kLaneVu, kLaneGs, kLaneDraw, kLaneAudio, kLaneCount };
const char* lane_name(int l);

// The stages, by thread. A zone inside another counts in its own stage only (the stages' "self" time): a thread's
// stages add up to its busy time and its waits.
enum Stage : int {
    // the window's thread (src/host/main.cpp)
    kEvents,          // the window's events and the input
    kUi,              // the overlay, the debug tools and the game's graphics menu built (ImGui)
    kFrameWait,       // waiting for the frame's slot and the swapchain's image (the GPU two frames back, the display)
    kPicture,         // the game's picture put on the window (the GS's target, or the software GS's upload)
    kPresent,         // the frame's commands ended, submitted and presented
    kFrameCap,        // waiting for the game's next picture (V-Sync off) or the frame-rate cap (Options > Graphics)
    // the game's thread (src/host/game.cpp)
    kGameCode,        // the game's own code: the EE's vsync (the recompiled code, the kernel, the IOP's replies)
    kGameSound,       // the IOP's sound for the vsync (989snd) and its mirror's commands
    kGameGsWait,      // waiting for the GS threads to finish the vsync before (at most one in flight)
    kGameDrain,       // waiting for the GS threads to finish all handed on (a read of the GS / VIF1 from the game)
    kGamePacing,      // the vsync's pacing: waiting for the next 1/59.94 s
    // the VU1 stage's thread (runtime/recomp/rc_gpu.cpp)
    kVuStage,         // the VIF1 and VU1: the micro programs (the generated ports, the hand ports, the MRP's records)
    // the GS replica's thread
    kGsReplica,       // the GS replica: GIF data into primitives, their textures decoded
    kGsXferWait,      // an image transfer waiting for the drawing (it may touch what the drawing reads)
    // the drawing's thread (src/render/gs/gs_core.cpp)
    kDrawPrims,       // the primitives drawn (GsCore::draw: batches, targets, textures)
    kDrawXfers,       // image transfers: uploads into the targets, stores back into the GS's memory
    kDrawVsync,       // the vsync: the picture presented to the window, the command buffer submitted
    kDrawFenceWait,   // waiting for the GPU to finish a command buffer slot (the GPU behind)
    kDrawQueueWait,   // waiting for the queue, shared with the window (its submit and present: a present can wait for the display)
    // the sound's thread
    kAudioMix,        // the vsync's sound mixed and queued on the device (the mirror, a movie's sound)
    kStageCount
};

struct StageInfo {
    const char* name;
    int lane;
    bool wait;       // the thread waits there (for another thread, the GPU, the display or the clock): not its own work
    uint32_t color;  // ImGui's ABGR
};
const StageInfo& stage_info(int s);

// What the GPU runs, timed per command buffer.
enum GpuLane : int { kGpuGs, kGpuWindow, kGpuLaneCount };
const char* gpu_lane_name(int g);

namespace detail {
extern std::atomic<bool> g_on;
void zone_begin(Stage s);
void zone_end();
}  // namespace detail

// Whether the profiler records now.
inline bool on() { return detail::g_on.load(std::memory_order_relaxed); }

// A stage's zone on the calling thread (RAII): its wall time, its children's left out.
struct Zone {
    bool open;
    explicit Zone(Stage s) : open(on()) {
        if (open) detail::zone_begin(s);
    }
    ~Zone() {
        if (open) detail::zone_end();
    }
    Zone(const Zone&) = delete;
    Zone& operator=(const Zone&) = delete;
};

// Zones one after the other on the calling thread (a loop's phases): to() closes the open one and opens the next; the
// last one closes at the end of the scope (a `continue` too).
struct Phases {
    bool open = false;
    void to(Stage s) {
        stop();
        open = on();
        if (open) detail::zone_begin(s);
    }
    void stop() {
        if (open) detail::zone_end();
        open = false;
    }
    Phases() = default;
    ~Phases() { stop(); }
    Phases(const Phases&) = delete;
    Phases& operator=(const Phases&) = delete;
};

#define RAC2_PROF_CAT2(a, b) a##b
#define RAC2_PROF_CAT(a, b) RAC2_PROF_CAT2(a, b)
#define RAC2_PROF_ZONE(stage) ::rac2::prof::Zone RAC2_PROF_CAT(rac2_prof_zone_, __LINE__)(::rac2::prof::stage)

// The calling thread's name in the Threads list and for the system (debuggers): once per thread.
void thread_name(const char* name);
// The GS stage's lane and its stage named otherwise (before the threads start): in the MRP's frame that thread is not the GS
// replica but the MRP's reader -- the GIF data, the uploads into the local memory, the records made primitives.
void name_gs_lane(const char* lane, const char* stage);

// The host frame's start (the window thread's loop top): the frame before ends there. Samples the threads and the
// memory now and then, and decides whether this frame is recorded.
void frame_mark();
// The game's thread: one vsync done (counted in the host frame it ends in).
void vsync_mark();
// The game's vsyncs since the start (any thread).
std::uint64_t vsyncs_total();

// One command buffer's GPU time, read back after its fence: its first and last timestamps (ms, the GPU's clock) and
// when the CPU submitted it (ms, the steady clock: the trace's calibration).
void gpu_time(GpuLane g, double begin_ms, double end_ms, double submit_ms);
// The GPU's timestamps are not available (no timestamp support on the queue): shown so.
void gpu_unavailable(const char* why);

// The view asks for the profiler this frame (the Profiler tab drawn); `pinned`: the overlay kept on screen.
void request();
void set_pinned(bool on);
bool pinned();
// Recording held (the numbers kept as they are), or going on.
void set_frozen(bool on);
bool frozen();

// ---- What it measured ----

// One host frame, in milliseconds.
struct FrameRec {
    uint64_t index = 0;           // the host frame's number
    double period = 0;            // its start to the next one's
    double stage[kStageCount] = {};
    double gpu[kGpuLaneCount] = {};  // the GPU's time of the command buffers read back in this frame
    int gpu_n[kGpuLaneCount] = {};
    int vsyncs = 0;               // the game's vsyncs that ended in it
};
int history_size();
int history_capacity();
const FrameRec& history_at(int i);  // 0 = the oldest kept

struct Summary {
    int frames = 0;
    double fps = 0, period_avg = 0, period_min = 0, period_max = 0, period_p99 = 0, low1_fps = 0;  // low1: the worst 1 % of the frames' mean, as fps
    double stage[kStageCount] = {}, stage_max[kStageCount] = {};
    double busy[kLaneCount] = {}, waits[kLaneCount] = {};  // per host frame
    double gpu[kGpuLaneCount] = {}, gpu_busy = 0;          // per host frame
    double vsyncs = 0, vsync_rate = 0;  // per host frame; a second
    double gpu_kernel = -1;  // the GPU's time a host frame by the kernel's account (Linux DRM; -1: none): the check on gpu_busy
    int bottleneck = -1;     // the busiest thread (a Lane), or kLaneCount for the GPU; -1: none
    std::string bound_text;
};
// The last `frames` frames' statistics.
Summary summarize(int frames);

// The threads, sampled about twice a second while the profiler is on: CPU % of one core (100 = one core busy).
struct ThreadRow {
    uint64_t tid = 0;
    std::string name;  // ours ("game", "GS replica" ...) or the system's
    bool ours = false;
    double cpu_pct = 0;
};
struct Resources {
    double sampled_at = 0;            // (steady clock, s; 0 = not yet)
    std::vector<ThreadRow> threads;   // busiest first
    double process_cpu_pct = 0;       // of one core
    int cpus = 1;
    uint64_t rss = 0, rss_peak = 0, virt = 0;
    // the GPU: the kernel's account (Linux DRM), bytes
    bool drm = false;
    std::string drm_driver;
    uint64_t drm_vram = 0, drm_gtt = 0, dev_vram_total = 0, dev_vram_used = 0, dev_gtt_total = 0, dev_gtt_used = 0;
    double gpu_busy_pct = -1;         // the kernel's GPU time of this process over the last sample (-1: not given)
    // the renderer's (GpuInfo)
    std::string gpu_name, gpu_driver;
    bool vk_budget = false;           // VK_EXT_memory_budget: the device-local heaps, the driver's budget for this process, its use
    uint64_t vk_heap_size = 0, vk_heap_budget = 0, vk_heap_usage = 0;
    bool mtl_mem = false;             // Metal: what the device has allocated for this process, its recommended working set
    uint64_t mtl_allocated = 0, mtl_working_set = 0;
    std::string gpu_note;             // (why there are no GPU timings)
};
const Resources& resources();

// The renderer's side of the resources (src/render/vk, src/render/metal set it): the device's names and memory, read on the window's
// thread when the resources are sampled.
using GpuInfoFn = void (*)(Resources* r, void* user);
void set_gpu_info(GpuInfoFn fn, void* user);

// ---- Exports ----
// The last `frames` frames as CSV (a row a frame: the stages' and the GPU's ms). False when the file cannot be written.
bool export_csv(const char* path, int frames);
// A Chrome trace (chrome://tracing, ui.perfetto.dev) of the next `frames` host frames: each thread's zones, the GPU's
// command buffers, the host frames and the vsyncs; written when they are done (trace_status says where).
bool trace_start(const char* path, int frames);
bool trace_active();
std::string trace_status();

// The text summary of the last `frames` frames (RAC2_PROFILER_DUMP), with the threads and the memory.
void dump(std::FILE* f, int frames);
// At exit: a pending trace written, the CSV closed.
void shutdown();

}  // namespace rac2::prof
