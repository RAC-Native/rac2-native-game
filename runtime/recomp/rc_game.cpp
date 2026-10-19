// The replaced game functions: see rc_game.h.
#include <runtime/recomp/rc_game.h>
#include <runtime/recomp/rc_runtime.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <utility>

#include <runtime/recomp/rc_kernel.h>

namespace rac2::rc {

namespace {

// front 0x34ef58 play_movie(a0, a1, a2, a3, t0, t1): opens the movie (0x34f408: the IPU, the decoding thread,
// the stream's reads), plays it (0x34f048), closes it (0x34f690). It returns 1 when the player skipped the movie
// (START, pad bit 0x800), else 0 (played to its end, or not opened: the callers then try it again). Without an IPU the
// decoding would never end: every movie is skipped, as by START.
void play_movie_fn(Ctx& c) {
    static int n = 0;
    if (n++ < 8)
        std::fprintf(stderr, "[game] movie skipped (no IPU yet): a0 %08x a1 %08x a2 %08x a3 %08x t0 %08x t1 %08x ra %08x\n",
                     static_cast<uint32_t>(c.gpr[4].lo), static_cast<uint32_t>(c.gpr[5].lo), static_cast<uint32_t>(c.gpr[6].lo),
                     static_cast<uint32_t>(c.gpr[7].lo), static_cast<uint32_t>(c.gpr[8].lo), static_cast<uint32_t>(c.gpr[9].lo),
                     static_cast<uint32_t>(c.gpr[31].lo));
    c.set32(2, 1);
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

void game_register() {
    register_override("front", 0x0034ef58u, play_movie_fn);
    if (std::getenv("RAC2_TRACE_MPEG") != nullptr)
        register_traced(std::make_integer_sequence<int, static_cast<int>(sizeof kTraced / sizeof kTraced[0])>{});
}

}  // namespace rac2::rc
