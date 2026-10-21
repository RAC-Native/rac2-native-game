// The replaced game functions: see rc_game.h.
#include <runtime/recomp/rc_game.h>
#include <runtime/recomp/rc_runtime.h>
#include <runtime/recomp/rc_kernel.h>
#include <runtime/recomp/rc_pad.h>
#include <runtime/gs/gs_emu.h>
#include <runtime/ipu/movie_hw.h>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <utility>
#include <vector>

namespace rac2::rc {

namespace {

// front 0x34ef58 play_movie(a0, a1, a2, a3, t0, t1): opens the movie (0x34f408: the IPU, the decoding thread,
// the stream's reads), plays it (0x34f048), closes it (0x34f690). It returns 1 when the player skipped the movie
// (START, pad bit 0x800), else 0 (played to its end, or not opened: the callers then try it again). a0 is the PSS's
// sector, a1 its bytes, t0 the sound track; a2 / a3 the player's EE buffers.
// The host plays it instead (runtime/ipu/movie_hw: no IPU model): the pictures decoded with libavcodec and shown by the
// host over the frame, the sound mixed into the host's output; the game's thread gives each vsync to the others (its
// sound, its loads) as the player's waits do. A movie that cannot be opened (no libavcodec, RAC2_NO_MOVIES) is skipped,
// as by START (rac2-boot's default).
void wait_vsync() {
    const uint64_t v = kernel_vsyncs();
    while (kernel_vsyncs() == v) kernel_spin_wait();
}

void play_movie_fn(Ctx& c) {
    const uint32_t lba = static_cast<uint32_t>(c.gpr[4].lo), bytes = static_cast<uint32_t>(c.gpr[5].lo);
    const int track = static_cast<int>(c.gpr[8].lo);
    static const bool off = std::getenv("RAC2_NO_MOVIES") != nullptr;
    if (off || !movie_hw_enabled() || kernel_current_thread() == 0 || !movie_hw_open(lba, bytes, track)) {
        std::fprintf(stderr, "[game] movie at sector %#x (%u bytes) skipped\n", lba, bytes);
        c.set32(2, 1);
        return;
    }
    static const char* const dump = std::getenv("RAC2_MOVIE_DUMP");  // (testing) <dir>: every 60th picture as movie_<n>.ppm
    const double fps = movie_hw_fps();
    const uint64_t v0 = kernel_vsyncs();
    std::vector<uint8_t> rgba, framed;
    long taken = 0;  // pictures decoded
    bool skipped = false;
    bool start_held = (pad_seen(0).buttons & kPadStart) != 0;  // (held as it starts: a press is a new one)
    for (;;) {
        // the pictures due: by the sound the host has played (its device's clock), else by the vsyncs
        double t = movie_hw_audio_seconds();
        if (t < 0) t = static_cast<double>(kernel_vsyncs() - v0) / 59.94;
        const long due = static_cast<long>(t * fps) + 1;
        bool ended = false, fresh = false;
        while (taken < due) {
            if (!movie_hw_next_picture(rgba)) {
                ended = true;
                break;
            }
            ++taken;
            fresh = true;
            if (dump != nullptr && taken % 60 == 1) {
                char path[512];
                std::snprintf(path, sizeof path, "%s/movie_%ld.ppm", dump, taken);
                if (std::FILE* f = std::fopen(path, "wb")) {
                    std::fprintf(f, "P6\n%d %d\n255\n", movie_hw_width(), movie_hw_height());
                    for (size_t i = 0; i + 3 < rgba.size(); i += 4) std::fwrite(&rgba[i], 1, 3, f);
                    std::fclose(f);
                }
            }
        }
        if (fresh) {  // shown as the player places it: centred in the 448 lines of the game's frame
            const int w = movie_hw_width(), h = movie_hw_height(), fh = std::max(h, 448);
            if (fh == h) {
                movie_hw_show(rgba, w, h);
            } else {
                framed.assign(static_cast<size_t>(w) * fh * 4, 0);
                for (size_t i = 3; i < framed.size(); i += 4) framed[i] = 0x80;
                std::memcpy(&framed[static_cast<size_t>(w) * ((fh - h) / 2) * 4], rgba.data(), std::min(rgba.size(), framed.size()));
                movie_hw_show(framed, w, fh);
            }
        }
        if (ended) break;
        const bool start = (pad_seen(0).buttons & kPadStart) != 0;
        if (start && !start_held) {
            skipped = true;
            break;
        }
        start_held = start;
        wait_vsync();
    }
    // the sound's last part (it runs a little past the last picture), then the picture goes
    for (int i = 0; !skipped && i < 120 && movie_hw_audio_seconds() >= 0 && movie_hw_audio_queued() > 0; ++i) wait_vsync();
    movie_hw_show_clear();
    movie_hw_close();
    std::fprintf(stderr, "[game] movie at sector %#x: %ld pictures, %s, %llu vsyncs\n", lba, taken, skipped ? "skipped (START)" : "played",
                 static_cast<unsigned long long>(kernel_vsyncs() - v0));
    c.set32(2, skipped ? 1 : 0);
}

// (testing, RAC2_TRACE_MPEG) the movie code's calls: their arguments and results
struct Traced {
    const char* image;
    uint32_t addr;
    const char* name;
};
constexpr Traced kTraced[] = {
    {"core", 0x0012eb30u, "mpeg_12eb30"}, {"core", 0x0012ee28u, "mpeg_12ee28"}, {"core", 0x0012f690u, "mpeg_12f690"},
    {"core", 0x0012f738u, "sceMpegCreate?"}, {"core", 0x0012fa70u, "sceMpegAddCallback?"}, {"core", 0x0012f940u, "sceMpegReset?"},
    {"core", 0x0012f950u, "sceMpegGetPicture?"}, {"core", 0x0012f9a8u, "mpeg_12f9a8"}, {"core", 0x0012f9b8u, "mpeg_12f9b8"},
    {"core", 0x0012f9c8u, "sceMpegDelete?"},
    {"front", 0x00351720u, "videoDecCreate"}, {"front", 0x00351890u, "videoDecReset"}, {"front", 0x00351960u, "videoDec_351960"},
    {"front", 0x00351a80u, "videoDecMain"}, {"front", 0x00351b20u, "decodeOne"}, {"front", 0x0034f408u, "movie_open"},
};
Fn g_traced_orig[sizeof kTraced / sizeof kTraced[0]];

template <int I>
void traced_fn(Ctx& c) {
    static int n = 0;
    const bool say = n++ < 12;
    const uint32_t a0 = static_cast<uint32_t>(c.gpr[4].lo), a1 = static_cast<uint32_t>(c.gpr[5].lo),
                   a2 = static_cast<uint32_t>(c.gpr[6].lo), a3 = static_cast<uint32_t>(c.gpr[7].lo),
                   ra = static_cast<uint32_t>(c.gpr[31].lo);
    if (say)
        std::fprintf(stderr, "[mpeg] > %s(%08x, %08x, %08x, %08x) ra %08x vsync %llu\n", kTraced[I].name, a0, a1, a2, a3, ra,
                     static_cast<unsigned long long>(kernel_vsyncs()));
    g_traced_orig[I](c);
    if (say) std::fprintf(stderr, "[mpeg] < %s = %08x\n", kTraced[I].name, static_cast<uint32_t>(c.gpr[2].lo));
}

template <int... I>
void register_traced(std::integer_sequence<int, I...>) {
    ((g_traced_orig[I] = generated(kTraced[I].image, kTraced[I].addr),
      g_traced_orig[I] != nullptr ? register_override(kTraced[I].image, kTraced[I].addr, traced_fn<I>) : void()),
     ...);
}

}  // namespace

// --- the wide view (tools/recomp/fixes.py _wide_view) ---------------------------------------------------------------
// The projection code, a camera at v1: wide_view_out after it derives the vertical view scale (+0xb4) from the
// horizontal one (+0xb0): the horizontal one widened by aspect / (4:3), left there for the frame (the projection, the
// culling). wide_view_in: the camera's own put back (before the projection reads it, and before the camera's logic
// reads it to derive the next one).
namespace {
std::atomic<float> g_view_aspect{4.0f / 3.0f};
uint32_t g_wide_at = 0, g_wide_own = 0, g_wide = 0;  // the camera's +0xb0, its own scale, the one written (bits)

void wide_restore() {
    if (g_wide_at != 0 && rd<uint32_t>(g_wide_at) == g_wide) wr<uint32_t>(g_wide_at, g_wide_own);
    g_wide_at = 0;
}
}  // namespace

void wide_view_in(Ctx&) { wide_restore(); }

void wide_view_out(Ctx& c) {
    const uint32_t cam = static_cast<uint32_t>(c.gpr[3].lo) + 0xb0u;
    const float k = g_view_aspect.load(std::memory_order_relaxed) * 0.75f;
    if (k <= 1.0001f) return;
    g_wide_at = cam;
    g_wide_own = rd<uint32_t>(cam);
    float f;
    std::memcpy(&f, &g_wide_own, 4);
    f *= k;
    std::memcpy(&g_wide, &f, 4);
    wr<uint32_t>(cam, g_wide);
}


// (fixes.py _wide_hud) the HUD models' horizontal scale, in f2 before it is stored: cam+0x200 / cam+0xb0, the
// divisor still in f0. Read while the camera's +0xb0 is widened (the pause menu's buttons) it is put back to the 4:3
// one; the GS narrows the HUD with the rest of the 2D (gs::set_hud_squeeze).
void wide_hud_scale(Ctx& c) {
    const float k = g_view_aspect.load(std::memory_order_relaxed) * 0.75f;
    uint32_t div;
    std::memcpy(&div, &c.fpr[0], 4);
    if (k <= 1.0001f || g_wide_at == 0 || div != g_wide) return;
    float f;
    std::memcpy(&f, &c.fpr[2], 4);
    f *= k;
    std::memcpy(&c.fpr[2], &f, 4);
}

void set_view_aspect(float aspect) {
    aspect = std::clamp(aspect, 4.0f / 3.0f, 4.0f);
    g_view_aspect.store(aspect, std::memory_order_relaxed);
    gs::set_hud_squeeze(aspect * 0.75f);  // (the 2D keeps its shape)
}
float view_aspect() { return g_view_aspect.load(std::memory_order_relaxed); }

void game_register() {
    register_override("front", 0x0034ef58u, play_movie_fn);
    if (std::getenv("RAC2_TRACE_MPEG") != nullptr)
        register_traced(std::make_integer_sequence<int, static_cast<int>(sizeof kTraced / sizeof kTraced[0])>{});
}

}  // namespace rac2::rc
