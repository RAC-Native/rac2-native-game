// The host's profiler: see host_profiler.h.
#include "profiler/host_profiler.h"
#include "profiler/sample_prof.h"

#include <platform/platform.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <unordered_map>

namespace rac2::prof {

namespace {

constexpr uint32_t rgb(uint32_t r, uint32_t g, uint32_t b) { return 0xff000000u | (b << 16) | (g << 8) | r; }  // (ImGui's ABGR)

StageInfo kStages[kStageCount] = {  // (not const: name_gs_lane)
    {"Events & input", kLaneMain, false, rgb(120, 120, 120)},
    {"UI: overlay, debug tools, menus", kLaneMain, false, rgb(200, 200, 200)},
    {"Wait: frame slot, swapchain image", kLaneMain, true, rgb(230, 60, 60)},
    {"Picture on the window", kLaneMain, false, rgb(130, 130, 200)},
    {"Submit & present", kLaneMain, false, rgb(240, 110, 60)},
    {"Wait: next picture, frame-rate cap", kLaneMain, true, rgb(70, 70, 70)},
    {"Game code (EE vsync)", kLaneGame, false, rgb(60, 110, 230)},
    {"Sound (IOP, 989snd)", kLaneGame, false, rgb(150, 110, 220)},
    {"Wait: GS threads (vsync before)", kLaneGame, true, rgb(240, 170, 40)},
    {"Wait: GS threads drained", kLaneGame, true, rgb(230, 210, 60)},
    {"Wait: pacing (59.94 Hz)", kLaneGame, true, rgb(70, 70, 70)},
    {"VIF1 / VU1 programs", kLaneVu, false, rgb(80, 200, 240)},
    {"GS replica", kLaneGs, false, rgb(80, 190, 80)},
    {"Wait: transfer vs drawing", kLaneGs, true, rgb(200, 200, 90)},
    {"Drawing: primitives", kLaneDraw, false, rgb(60, 220, 140)},
    {"Drawing: image transfers", kLaneDraw, false, rgb(40, 150, 160)},
    {"Drawing: vsync, submit", kLaneDraw, false, rgb(110, 200, 170)},
    {"Wait: GPU (command buffer slot)", kLaneDraw, true, rgb(190, 120, 70)},
    {"Wait: queue (the window's present)", kLaneDraw, true, rgb(220, 90, 150)},
    {"Sound mix (device)", kLaneAudio, false, rgb(170, 140, 250)},
};
const char* kLaneNames[kLaneCount] = {"window (main)", "game", "VU1 stage", "GS replica", "drawing", "sound"};  // (not const: name_gs_lane)
const char* const kGpuNames[kGpuLaneCount] = {"GPU: the GS (game picture)", "GPU: the window (picture, UI)"};
constexpr int kTrackGpu = static_cast<int>(kLaneCount), kTrackFrames = kTrackGpu + static_cast<int>(kGpuLaneCount), kTrackVsyncs = kTrackFrames + 1;

double now_ms() { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

constexpr int kHistory = 1200;

struct TraceEv {
    const char* name;
    int track;
    double ts, dur;
};

struct GpuEv {  // (tracing: calibrated when written)
    int lane;
    double begin, end, submit;
};

// the per-stage self times and the GPU's, summed by every thread since the last frame_mark (ns / us)
std::atomic<int64_t> g_stage_ns[kStageCount];
std::atomic<int64_t> g_gpu_us[kGpuLaneCount];
std::atomic<int> g_gpu_n[kGpuLaneCount];
std::atomic<int> g_vsyncs{0};
std::atomic<std::uint64_t> g_vsync_total{0};  // (every vsync since the start: vsyncs_total)

// a thread's open zones
struct Open {
    int16_t stage;
    double t0, child;
};
thread_local Open t_stack[32];
thread_local int t_depth = 0;

std::mutex g_mu;  // (the trace's events from every thread; the thread names; the GPU's note)
std::atomic<bool> g_trace_on{false};
std::vector<TraceEv> g_trace;
std::vector<GpuEv> g_gpu_trace;
double g_last_vsync = 0;
std::unordered_map<uint64_t, std::string> g_thread_names;
std::string g_gpu_note;

GpuInfoFn g_gpu_info = nullptr;
void* g_gpu_info_user = nullptr;

struct State {
    bool init = false;
    int dump_every = 0;        // RAC2_PROFILER_DUMP
    std::FILE* csv = nullptr;  // RAC2_PROFILER_CSV
    // RAC2_PROFILER_TRACE=<file>[,<from>[,<frames>]]
    std::string env_trace_path;
    uint64_t env_trace_from = 0;
    int env_trace_frames = 0;
    bool requested = false, pinned = false, frozen = false, want_prev = false;
    uint64_t frame_index = 0;
    bool rec = false;
    double t_frame0 = 0;
    std::vector<FrameRec> hist;
    int hist_head = 0, hist_n = 0;
    // tracing
    std::string trace_path, trace_msg;
    uint64_t trace_from = 0, trace_to = 0;
    bool tracing = false;
    double trace_t0 = 0;
    // resources
    Resources res;
    double res_t = 0, drm_t = 0;
    std::unordered_map<uint64_t, double> thread_prev;
    double proc_cpu_prev = -1, drm_engine_prev = -1;
};
State& S() {
    static State s;
    return s;
}

void csv_header(std::FILE* f) {
    std::fprintf(f, "frame,period_ms,vsyncs");
    for (int i = 0; i < kStageCount; ++i) std::fprintf(f, ",\"%s: %s\"", kLaneNames[kStages[i].lane], kStages[i].name);
    for (int g = 0; g < kGpuLaneCount; ++g) std::fprintf(f, ",\"%s\"", kGpuNames[g]);
    std::fprintf(f, "\n");
}

void csv_row(std::FILE* f, const FrameRec& r) {
    std::fprintf(f, "%llu,%.4f,%d", static_cast<unsigned long long>(r.index), r.period, r.vsyncs);
    for (int i = 0; i < kStageCount; ++i) std::fprintf(f, ",%.4f", r.stage[i]);
    for (int g = 0; g < kGpuLaneCount; ++g) std::fprintf(f, ",%.4f", r.gpu[g]);
    std::fprintf(f, "\n");
}

void env_init(State& s) {
    if (s.init) return;
    s.init = true;
    s.hist.resize(kHistory);
    if (const char* d = std::getenv("RAC2_PROFILER_DUMP")) s.dump_every = std::atoi(d) > 0 ? std::atoi(d) : 600;
    if (const char* c = std::getenv("RAC2_PROFILER_CSV")) {
        s.csv = std::fopen(c, "w");
        if (s.csv != nullptr) csv_header(s.csv);
        else std::fprintf(stderr, "[profiler] could not write %s\n", c);
    }
    if (const char* t = std::getenv("RAC2_PROFILER_TRACE")) {
        const char* comma = std::strchr(t, ',');
        s.env_trace_path = comma != nullptr ? std::string(t, comma) : std::string(t);
        unsigned long long from = 600;
        int frames = 300;
        if (comma != nullptr) std::sscanf(comma + 1, "%llu,%d", &from, &frames);
        s.env_trace_from = std::max<unsigned long long>(1, from);
        s.env_trace_frames = std::max(1, frames);
    }
}

void trace_write(State& s) {
    s.tracing = false;
    g_trace_on.store(false);
    std::vector<TraceEv> ev;
    std::vector<GpuEv> gpu;
    {
        std::lock_guard<std::mutex> lk(g_mu);
        ev.swap(g_trace);
        gpu.swap(g_gpu_trace);
    }
    // the GPU's clock against the steady clock: a command buffer cannot start before it was submitted, so the offset is
    // the largest submit - begin (exact for the command buffers that found the GPU idle)
    double offset = -1e300;
    for (const GpuEv& g : gpu) offset = std::max(offset, g.submit - g.begin);
    for (const GpuEv& g : gpu) ev.push_back({kGpuNames[g.lane], kTrackGpu + g.lane, g.begin + offset, g.end - g.begin});
    std::FILE* f = std::fopen(s.trace_path.c_str(), "w");
    if (f == nullptr) {
        s.trace_msg = "could not write " + s.trace_path;
        return;
    }
    std::fprintf(f, "{\"displayTimeUnit\":\"ms\",\"traceEvents\":[\n");
    for (int t = 0; t < kLaneCount; ++t)
        std::fprintf(f, "{\"ph\":\"M\",\"pid\":1,\"tid\":%d,\"name\":\"thread_name\",\"args\":{\"name\":\"%s\"}},\n", t, kLaneNames[t]);
    for (int g = 0; g < kGpuLaneCount; ++g)
        std::fprintf(f, "{\"ph\":\"M\",\"pid\":1,\"tid\":%d,\"name\":\"thread_name\",\"args\":{\"name\":\"%s\"}},\n", kTrackGpu + g, kGpuNames[g]);
    std::fprintf(f, "{\"ph\":\"M\",\"pid\":1,\"tid\":%d,\"name\":\"thread_name\",\"args\":{\"name\":\"host frames\"}},\n", kTrackFrames);
    std::fprintf(f, "{\"ph\":\"M\",\"pid\":1,\"tid\":%d,\"name\":\"thread_name\",\"args\":{\"name\":\"game vsyncs\"}}", kTrackVsyncs);
    for (const TraceEv& e : ev) {
        if (e.ts + e.dur < s.trace_t0) continue;
        std::fprintf(f, ",\n{\"ph\":\"X\",\"pid\":1,\"tid\":%d,\"name\":\"%s\",\"ts\":%.3f,\"dur\":%.3f}", e.track, e.name, (e.ts - s.trace_t0) * 1000.0,
                     std::max(0.0, e.dur) * 1000.0);
    }
    std::fprintf(f, "\n]}\n");
    std::fclose(f);
    char m[512];
    std::snprintf(m, sizeof m, "wrote %s (%zu events, host frames %llu-%llu)", s.trace_path.c_str(), ev.size(),
                  static_cast<unsigned long long>(s.trace_from), static_cast<unsigned long long>(s.trace_to - 1));
    s.trace_msg = m;
    std::fprintf(stderr, "[profiler] trace: %s\n", m);
}

void resources_sample(State& s, bool force) {
    const double t = now_ms();
    if (!force && s.res_t != 0 && t - s.res_t < 500.0) return;
    const double dt = s.res_t != 0 ? t - s.res_t : 0.0;
    s.res_t = t;
    Resources& R = s.res;
    R.sampled_at = t * 1e-3;
    R.cpus = platform::cpu_count();
    std::vector<platform::ThreadTime> th;
    if (platform::process_threads(&th)) {
        std::unordered_map<uint64_t, double> now_map;
        std::vector<ThreadRow> rows;
        std::lock_guard<std::mutex> lk(g_mu);
        for (const platform::ThreadTime& x : th) {
            now_map[x.tid] = x.cpu_ms;
            ThreadRow row;
            row.tid = x.tid;
            const auto it = g_thread_names.find(x.tid);
            row.ours = it != g_thread_names.end();
            row.name = row.ours ? it->second : (x.name.empty() ? "thread " + std::to_string(x.tid) : x.name);
            const auto pv = s.thread_prev.find(x.tid);
            row.cpu_pct = (pv != s.thread_prev.end() && dt > 0) ? std::max(0.0, x.cpu_ms - pv->second) / dt * 100.0 : 0.0;
            rows.push_back(std::move(row));
        }
        std::sort(rows.begin(), rows.end(), [](const ThreadRow& a, const ThreadRow& b) { return a.cpu_pct > b.cpu_pct; });
        R.threads = std::move(rows);
        s.thread_prev = std::move(now_map);
        R.gpu_note = g_gpu_note;
    }
    const double pc = platform::process_cpu_ms();
    R.process_cpu_pct = (s.proc_cpu_prev >= 0 && dt > 0) ? (pc - s.proc_cpu_prev) / dt * 100.0 : 0.0;
    s.proc_cpu_prev = pc;
    platform::ProcessMemory pm;
    if (platform::process_memory(&pm)) {
        R.rss = pm.resident;
        R.rss_peak = pm.resident_peak;
        R.virt = pm.virtual_size;
    }
    if (s.drm_t == 0 || t - s.drm_t >= 1000.0 || force) {  // (the DRM's file descriptors read once a second)
        platform::GpuClientInfo g;
        R.drm = platform::gpu_client_info(&g);
        if (R.drm) {
            R.drm_driver = g.driver;
            R.drm_vram = g.vram;
            R.drm_gtt = g.gtt;
            R.dev_vram_total = g.vram_total;
            R.dev_vram_used = g.vram_used;
            R.dev_gtt_total = g.gtt_total;
            R.dev_gtt_used = g.gtt_used;
            if (g.engine_ms >= 0 && s.drm_engine_prev >= 0 && s.drm_t != 0) R.gpu_busy_pct = (g.engine_ms - s.drm_engine_prev) / (t - s.drm_t) * 100.0;
            s.drm_engine_prev = g.engine_ms;
        }
        s.drm_t = t;
    }
    if (g_gpu_info != nullptr) g_gpu_info(&R, g_gpu_info_user);
}

}  // namespace

namespace detail {
std::atomic<bool> g_on{false};

void zone_begin(Stage st) {
    if (t_depth >= 32) {
        ++t_depth;  // (too deep: not timed, but kept paired)
        return;
    }
    t_stack[t_depth++] = {static_cast<int16_t>(st), now_ms(), 0.0};
}

void zone_end() {
    if (t_depth <= 0) return;
    if (--t_depth >= 32) return;
    const Open& z = t_stack[t_depth];
    const double t1 = now_ms(), incl = t1 - z.t0;
    g_stage_ns[z.stage].fetch_add(static_cast<int64_t>(std::max(0.0, incl - z.child) * 1e6), std::memory_order_relaxed);
    if (t_depth > 0) t_stack[t_depth - 1].child += incl;
    if (g_trace_on.load(std::memory_order_relaxed)) {
        std::lock_guard<std::mutex> lk(g_mu);
        g_trace.push_back({kStages[z.stage].name, kStages[z.stage].lane, z.t0, incl});
    }
}
}  // namespace detail

const StageInfo& stage_info(int s) { return kStages[std::clamp(s, 0, kStageCount - 1)]; }
const char* lane_name(int l) { return kLaneNames[std::clamp(l, 0, kLaneCount - 1)]; }
const char* gpu_lane_name(int g) { return kGpuNames[std::clamp(g, 0, kGpuLaneCount - 1)]; }

void name_gs_lane(const char* lane, const char* stage) {
    kLaneNames[kLaneGs] = lane;
    kStages[kGsReplica].name = stage;
}

void thread_name(const char* name) {
    platform::set_thread_name(name);
    sample_thread_named(name);  // (RAC2_SAMPLE_PROF)
    std::lock_guard<std::mutex> lk(g_mu);
    g_thread_names[platform::thread_id()] = name;
}

std::uint64_t vsyncs_total() { return g_vsync_total.load(std::memory_order_relaxed); }

void vsync_mark() {
    g_vsyncs.fetch_add(1, std::memory_order_relaxed);
    g_vsync_total.fetch_add(1, std::memory_order_relaxed);
    if (g_trace_on.load(std::memory_order_relaxed)) {
        const double t = now_ms();
        std::lock_guard<std::mutex> lk(g_mu);
        if (g_last_vsync != 0) g_trace.push_back({"vsync", kTrackVsyncs, g_last_vsync, t - g_last_vsync});
        g_last_vsync = t;
    }
}

void gpu_time(GpuLane g, double begin_ms, double end_ms, double submit_ms) {
    if (!on()) return;
    g_gpu_us[g].fetch_add(static_cast<int64_t>(std::max(0.0, end_ms - begin_ms) * 1000.0), std::memory_order_relaxed);
    g_gpu_n[g].fetch_add(1, std::memory_order_relaxed);
    if (g_trace_on.load(std::memory_order_relaxed)) {
        std::lock_guard<std::mutex> lk(g_mu);
        g_gpu_trace.push_back({g, begin_ms, end_ms, submit_ms});
    }
}

void gpu_unavailable(const char* why) {
    std::lock_guard<std::mutex> lk(g_mu);
    g_gpu_note = why;
}

void set_gpu_info(GpuInfoFn fn, void* user) {
    g_gpu_info = fn;
    g_gpu_info_user = user;
}

void request() { S().requested = true; }
void set_pinned(bool v) { S().pinned = v; }
bool pinned() { return S().pinned; }
void set_frozen(bool v) { S().frozen = v; }
bool frozen() { return S().frozen; }

void frame_mark() {
    State& s = S();
    env_init(s);
    if (s.frame_index == 0) {  // (named, unless the caller named it: rac2-boot's)
        bool named;
        {
            std::lock_guard<std::mutex> lk(g_mu);
            named = g_thread_names.count(platform::thread_id()) != 0;
        }
        if (!named) thread_name("window (main)");
    }
    const double now = now_ms();
    // the frame that ends here
    if (s.rec) {
        FrameRec r;
        r.index = s.frame_index;
        r.period = now - s.t_frame0;
        for (int i = 0; i < kStageCount; ++i) r.stage[i] = static_cast<double>(g_stage_ns[i].exchange(0, std::memory_order_relaxed)) * 1e-6;
        for (int g = 0; g < kGpuLaneCount; ++g) {
            r.gpu[g] = static_cast<double>(g_gpu_us[g].exchange(0, std::memory_order_relaxed)) * 1e-3;
            r.gpu_n[g] = g_gpu_n[g].exchange(0, std::memory_order_relaxed);
        }
        r.vsyncs = g_vsyncs.exchange(0, std::memory_order_relaxed);
        if (s.tracing && s.frame_index >= s.trace_from && s.frame_index < s.trace_to) {
            std::lock_guard<std::mutex> lk(g_mu);
            g_trace.push_back({"host frame", kTrackFrames, s.t_frame0, r.period});
        }
        if (!s.frozen || s.dump_every > 0) {
            s.hist[static_cast<size_t>(s.hist_head)] = r;
            s.hist_head = (s.hist_head + 1) % kHistory;
            s.hist_n = std::min(s.hist_n + 1, kHistory);
        }
        if (s.csv != nullptr) csv_row(s.csv, r);
        s.rec = false;
    }
    const bool dump_due = s.dump_every > 0 && s.frame_index > 0 && s.frame_index % static_cast<uint64_t>(s.dump_every) == 0;
    ++s.frame_index;
    if (!s.env_trace_path.empty() && s.frame_index == s.env_trace_from) {  // (RAC2_PROFILER_TRACE)
        trace_start(s.env_trace_path.c_str(), s.env_trace_frames);
        s.env_trace_path.clear();
    }
    if (s.tracing) {
        if (s.frame_index == s.trace_from) {
            s.trace_t0 = now;
            g_last_vsync = 0;
            g_trace_on.store(true);
        }
        if (s.frame_index == s.trace_to) g_trace_on.store(false);
        // (written a few frames later: the GPU's command buffers of the last frames read back by then)
        if (s.frame_index >= s.trace_to + 8) trace_write(s);
    }
    const bool want = s.dump_every > 0 || s.csv != nullptr || s.tracing || ((s.pinned || s.requested) && !s.frozen);
    s.requested = false;
    detail::g_on.store(want, std::memory_order_relaxed);
    if (!want) {
        s.want_prev = false;
        return;
    }
    if (!s.want_prev) {  // (started again: what the threads summed while off is not this frame's)
        for (auto& a : g_stage_ns) a.store(0, std::memory_order_relaxed);
        for (auto& a : g_gpu_us) a.store(0, std::memory_order_relaxed);
        for (auto& a : g_gpu_n) a.store(0, std::memory_order_relaxed);
        g_vsyncs.store(0, std::memory_order_relaxed);
        s.thread_prev.clear();
        s.proc_cpu_prev = -1;
        s.res_t = 0;
    }
    s.want_prev = true;
    s.rec = true;
    s.t_frame0 = now;
    resources_sample(s, false);
    if (dump_due) dump(stderr, s.dump_every);
}

int history_size() { return S().hist_n; }
int history_capacity() { return kHistory; }
const FrameRec& history_at(int i) {
    const State& s = S();
    return s.hist[static_cast<size_t>((s.hist_head - s.hist_n + i + kHistory * 2) % kHistory)];
}

Summary summarize(int frames) {
    Summary m;
    const int n = std::min(frames, history_size());
    if (n <= 0) return m;
    std::vector<double> periods;
    periods.reserve(static_cast<size_t>(n));
    m.period_min = 1e30;
    for (int k = history_size() - n; k < history_size(); ++k) {
        const FrameRec& r = history_at(k);
        periods.push_back(r.period);
        m.period_avg += r.period;
        m.period_min = std::min(m.period_min, r.period);
        m.period_max = std::max(m.period_max, r.period);
        for (int i = 0; i < kStageCount; ++i) {
            m.stage[i] += r.stage[i];
            m.stage_max[i] = std::max(m.stage_max[i], r.stage[i]);
        }
        for (int g = 0; g < kGpuLaneCount; ++g) m.gpu[g] += r.gpu[g];
        m.vsyncs += r.vsyncs;
    }
    m.frames = n;
    const double total_ms = m.period_avg;
    const double inv = 1.0 / n;
    m.period_avg *= inv;
    for (int i = 0; i < kStageCount; ++i) {
        m.stage[i] *= inv;
        (kStages[i].wait ? m.waits : m.busy)[kStages[i].lane] += m.stage[i];
    }
    for (int g = 0; g < kGpuLaneCount; ++g) {
        m.gpu[g] *= inv;
        m.gpu_busy += m.gpu[g];
    }
    m.vsync_rate = total_ms > 0 ? m.vsyncs * 1000.0 / total_ms : 0.0;
    m.vsyncs *= inv;
    m.fps = m.period_avg > 0 ? 1000.0 / m.period_avg : 0.0;
    std::sort(periods.begin(), periods.end());
    m.period_p99 = periods[std::min(periods.size() - 1, periods.size() * 99 / 100)];
    {  // the 1 % lows: the mean of the slowest 1 % of the frames, as frames a second
        const size_t worst = std::max<size_t>(1, periods.size() / 100);
        double sw = 0;
        for (size_t i = periods.size() - worst; i < periods.size(); ++i) sw += periods[i];
        m.low1_fps = sw > 0 ? 1000.0 * static_cast<double>(worst) / sw : 0.0;
    }
    if (S().res.gpu_busy_pct >= 0) m.gpu_kernel = S().res.gpu_busy_pct * 0.01 * m.period_avg;
    // the bottleneck: the busiest of the game's pipeline (the game, the VU1 stage, the GS replica, the drawing) and the
    // GPU, as a share of the wall time (a thread busy all the time holds the others back)
    const double P = m.period_avg;
    const int pipeline[] = {kLaneGame, kLaneVu, kLaneGs, kLaneDraw};
    double top = 0;
    for (int l : pipeline)
        if (m.busy[l] > top) top = m.busy[l], m.bottleneck = l;
    const double gpu_load = m.gpu_kernel >= 0 ? m.gpu_kernel : m.gpu_busy;
    if (gpu_load > top) top = gpu_load, m.bottleneck = kLaneCount;
    const char* who = m.bottleneck == kLaneCount ? "the GPU" : m.bottleneck >= 0 ? kLaneNames[m.bottleneck] : "-";
    char t[320];
    if (m.vsyncs <= 0) {
        std::snprintf(t, sizeof t, "No game running (the window's thread: %.2f ms of work a frame)", m.busy[kLaneMain]);
        m.bottleneck = -1;
    } else if (m.vsync_rate < 58.5 && P > 0) {
        std::snprintf(t, sizeof t, "The game is slow: %.1f vsyncs a second (59.94 wanted); the busiest is %s, %.0f %% of the time", m.vsync_rate, who,
                      100.0 * top / P);
    } else {
        std::snprintf(t, sizeof t, "Full speed: %.1f vsyncs a second; the busiest is %s, %.0f %% of the time", m.vsync_rate, who, P > 0 ? 100.0 * top / P : 0.0);
    }
    m.bound_text = t;
    return m;
}

const Resources& resources() { return S().res; }

// ---- Exports ----

bool export_csv(const char* path, int frames) {
    std::FILE* f = std::fopen(path, "w");
    if (f == nullptr) return false;
    csv_header(f);
    const int n = std::min(frames, history_size());
    for (int k = history_size() - n; k < history_size(); ++k) csv_row(f, history_at(k));
    std::fclose(f);
    return true;
}

bool trace_start(const char* path, int frames) {
    State& s = S();
    if (s.tracing || path == nullptr || *path == 0) return false;
    s.tracing = true;
    s.trace_path = path;
    s.trace_from = s.frame_index + 1;
    s.trace_to = s.trace_from + static_cast<uint64_t>(std::max(1, frames));
    {
        std::lock_guard<std::mutex> lk(g_mu);
        g_trace.clear();
        g_gpu_trace.clear();
        g_trace.reserve(static_cast<size_t>(frames) * 256);
    }
    s.trace_msg = "recording " + std::to_string(frames) + " host frames to " + s.trace_path;
    return true;
}
bool trace_active() { return S().tracing; }
std::string trace_status() { return S().trace_msg; }

namespace {
double mb(uint64_t b) { return static_cast<double>(b) / (1024.0 * 1024.0); }
}  // namespace

void dump(std::FILE* f, int frames) {
    State& s = S();
    const Summary m = summarize(frames);
    if (m.frames == 0) return;
    std::fprintf(f, "[profiler] host frames %llu..%llu (%d): %.1f fps, frame %.2f ms (min %.2f, max %.2f, p99 %.2f; 1%% low %.1f fps); game %.2f vsyncs/s\n",
                 static_cast<unsigned long long>(history_at(history_size() - m.frames).index), static_cast<unsigned long long>(history_at(history_size() - 1).index), m.frames,
                 m.fps, m.period_avg, m.period_min, m.period_max, m.period_p99, m.low1_fps, m.vsync_rate);
    std::fprintf(f, "[profiler]   %s\n", m.bound_text.c_str());
    std::fprintf(f, "[profiler]   %-14s %-36s %8s %8s\n", "thread", "stage (ms a host frame)", "avg", "max");
    for (int i = 0; i < kStageCount; ++i) {
        if (m.stage_max[i] < 0.005) continue;
        std::fprintf(f, "[profiler]   %-14s %-36s %8.3f %8.3f\n", kLaneNames[kStages[i].lane], kStages[i].name, m.stage[i], m.stage_max[i]);
    }
    for (int l = 0; l < kLaneCount; ++l)
        if (m.busy[l] + m.waits[l] > 0.001)
            std::fprintf(f, "[profiler]   %-14s busy %.3f ms (%.0f %%), waits %.3f ms\n", kLaneNames[l], m.busy[l], m.period_avg > 0 ? 100.0 * m.busy[l] / m.period_avg : 0.0,
                         m.waits[l]);
    for (int g = 0; g < kGpuLaneCount; ++g) std::fprintf(f, "[profiler]   %-51s %8.3f\n", kGpuNames[g], m.gpu[g]);
    if (m.gpu_kernel >= 0) std::fprintf(f, "[profiler]   GPU by the kernel's account: %.3f ms a host frame\n", m.gpu_kernel);
    resources_sample(s, true);
    const Resources& R = s.res;
    if (!R.gpu_note.empty()) std::fprintf(f, "[profiler]   GPU timings: %s\n", R.gpu_note.c_str());
    std::fprintf(f, "[profiler]   process CPU %.0f %% of a core (%d logical CPUs);", R.process_cpu_pct, R.cpus);
    int shown = 0;
    for (const ThreadRow& t : R.threads) {
        if (t.cpu_pct < 1.0 || shown >= 10) continue;
        std::fprintf(f, " %s %.0f%%%s", t.name.c_str(), t.cpu_pct, shown + 1 < 10 ? "," : "");
        ++shown;
    }
    std::fprintf(f, "\n");
    std::fprintf(f, "[profiler]   memory: resident %.0f MB (peak %.0f), address space %.0f MB\n", mb(R.rss), mb(R.rss_peak), mb(R.virt));
    std::fprintf(f, "[profiler]   GPU %s", R.gpu_name.empty() ? "(no window: the GS's device)" : (R.gpu_name + " (" + R.gpu_driver + ")").c_str());
    if (R.vk_budget)
        std::fprintf(f, "; Vulkan device-local heaps %.0f MB, this process uses %.0f MB of a %.0f MB budget", mb(R.vk_heap_size), mb(R.vk_heap_usage), mb(R.vk_heap_budget));
    if (R.mtl_mem)
        std::fprintf(f, "; Metal: this process %.0f MB allocated, of a %.0f MB recommended working set", mb(R.mtl_allocated), mb(R.mtl_working_set));
    if (R.drm)
    {
        std::fprintf(f, "; %s: this process %.0f MB VRAM + %.0f MB GTT; the device's VRAM %.0f / %.0f MB", R.drm_driver.c_str(), mb(R.drm_vram), mb(R.drm_gtt),
                     mb(R.dev_vram_used), mb(R.dev_vram_total));
        if (R.gpu_busy_pct >= 0) std::fprintf(f, "; GPU busy %.0f %%", R.gpu_busy_pct);
    }
    std::fprintf(f, "\n");
    std::fflush(f);
}

void shutdown() {
    State& s = S();
    if (s.tracing) trace_write(s);
    if (s.csv != nullptr) {
        std::fclose(s.csv);
        s.csv = nullptr;
    }
}

}  // namespace rac2::prof
