// The replaced game functions: see rc_game.h.
#include <runtime/kernel/languages.h>
#include <runtime/recomp/rc_game.h>
#include <runtime/recomp/rc_intro.h>
#include <runtime/recomp/rc_menu_screen.h>
#include <runtime/recomp/rc_runtime.h>
#include <runtime/recomp/rc_ops.h>
#include <runtime/vu/vu_native.h>
#include <runtime/recomp/rc_kernel.h>
#include <runtime/recomp/rc_pad.h>
#include <runtime/gs/gs_emu.h>
#include <rac/ps2/movie_hw.h>
#include <runtime/mrp/mrp_view.h>
#include <runtime/kernel/ee_page_filter.h>
#include <runtime/mrp/mark_cache.h>

#include <algorithm>
#include <array>
#include <set>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

namespace rac2::rc {

namespace {
void picture_squeeze_update();  // (the wide view, below)

// front 0x34ef58 play_movie(a0, a1, a2, a3, t0, t1): opens the movie (0x34f408: the IPU, the decoding thread,
// the stream's reads), plays it (0x34f048), closes it (0x34f690). It returns 1 when the player skipped the movie
// (START, pad bit 0x800), else 0 (played to its end, or not opened: the callers then try it again). a0 is the PSS's
// sector, a1 its bytes, t0 the sound track; a2 / a3 the player's EE buffers.
// The host plays it instead (runtime/ipu/movie_hw: no IPU model): the pictures decoded with libavcodec and shown by the
// host over the frame, the sound mixed into the host's output; the game's thread gives each vsync to the others (its
// sound, its loads) as the player's waits do. A movie that cannot be opened (no libavcodec, RAC2_NO_MOVIES) is skipped,
// as by START (rac2-boot's default).
// Each image's copy of the movie player (front, level00..26: each level's code has its own): play_movie, the two words it
// keeps its buffers in (a2, a3), the function that makes the picture's display packet (called with t1). The picture's
// packet is made by play_movie + 0xec0 in all of them.
struct MoviePlayer {
    const char* image;
    uint32_t play, buffers, display;
};
constexpr MoviePlayer kMoviePlayers[29] = {
    {"front", 0x0034ef58u, 0x001b23c8u, 0x00284088u},
    {"level00", 0x00444898u, 0x001b2728u, 0x002ef6a0u},
    {"level01", 0x004478a0u, 0x001b2de8u, 0x002e4a08u},
    {"level02", 0x0046fcd0u, 0x001b3e28u, 0x002f35a8u},
    {"level03", 0x00455808u, 0x001b32a8u, 0x002f05a8u},
    {"level04", 0x00487f68u, 0x001b2d68u, 0x003103e8u},
    {"level05", 0x0045ff90u, 0x001b2da8u, 0x00307bc8u},
    {"level06", 0x004964f8u, 0x001b30a8u, 0x0032eb78u},
    {"level07", 0x00440430u, 0x001b2b68u, 0x002e58c0u},
    {"level08", 0x00460788u, 0x001b3268u, 0x002fb388u},
    {"level09", 0x00453580u, 0x001b30e8u, 0x002eba20u},
    {"level10", 0x00461b50u, 0x001b2da8u, 0x0030a0e0u},
    {"level11", 0x004a61f0u, 0x001b3e28u, 0x00301b50u},
    {"level12", 0x0045b038u, 0x001b3728u, 0x002f2ef8u},
    {"level13", 0x00458990u, 0x001b31a8u, 0x002f9cf0u},
    {"level14", 0x00462b88u, 0x001b2e28u, 0x002f7228u},
    {"level15", 0x0046cc10u, 0x001b2ea8u, 0x003081c8u},
    {"level16", 0x004502e0u, 0x001b33a8u, 0x002e8a98u},
    {"level17", 0x00451368u, 0x001b34a8u, 0x002f0510u},
    {"level18", 0x00472060u, 0x001b30a8u, 0x00309ea8u},
    {"level19", 0x00455c40u, 0x001b32a8u, 0x002eced8u},
    {"level20", 0x0047ba08u, 0x001b3828u, 0x00303818u},
    {"level21", 0x00448470u, 0x001b35a8u, 0x002f6400u},
    {"level22", 0x00445298u, 0x001b29a8u, 0x002f5030u},
    {"level23", 0x0045a8d0u, 0x001b3028u, 0x002f9750u},
    {"level24", 0x00423780u, 0x001b2028u, 0x002edde0u},
    {"level25", 0x00450f18u, 0x001b2928u, 0x00302198u},
    {"level26", 0x00436e30u, 0x001b24a8u, 0x002ef900u},
    {"front2", 0x00349c60u, 0x001b23a8u, 0x0027f928u},
};

// The pictures through the game's own packets (as the player's decoding thread and vsync handler make them): each
// picture written to the player's EE buffer in the IPU's order (16 x 16 RGBA32 blocks, a column of them after the
// other), the packet that loads it into the GS, draws it and adds the game's text over it (play_movie + 0xec0, which calls
// 0x2b6480: the subtitles of the movie, or the title loop's "Press Start") made by the game's code, then sent to the
// GIF. RAC2_MOVIE_HOST_SHOW=1: the host shows the pictures over the frame instead (no text).
struct GamePictures {
    const MoviePlayer& player;
    uint32_t buf = 0, ctl = 0;  // the player's buffers (a2, a3)
    GamePictures(Ctx& c, const MoviePlayer& p) : player(p), buf(c.r32(6)), ctl(c.r32(7)) {
        wr<uint32_t>(player.buffers, buf);  // as play_movie sets them: its buffers, the display packet (t1)
        wr<uint32_t>(player.buffers + 4, ctl);
        Ctx sub = c;
        sub.gpr[4] = c.gpr[9];
        sub.gpr[5] = c.gpr[9];
        call(sub, player.display);
        picture_squeeze_update();
        gs::set_movie_fill(true);
    }
    ~GamePictures() {
        gs::set_movie_fill(false);
        wr<uint32_t>(player.buffers, 0);
        wr<uint32_t>(player.buffers + 4, 0);
    }
    // The packet ends in a DMA "next" to the list 0x2b6480 made (a reference to the drawing environment, then the
    // picture's strips and the text). Put in between, after the environment: a black sprite across the whole frame.
    // The picture's strips are 2D the wide picture narrows (Gs::squeeze_2d), the sprite is not: the sides go black, not
    // the frame drawn before the movie.
    void blank_sides(uint32_t end_tag) {
        if (rd<uint32_t>(end_tag) != 0x20000000u) return;
        const uint32_t list = rd<uint32_t>(end_tag + 4);
        if ((rd<uint32_t>(list) & 0xffff0000u) != 0x30000000u) return;  // (the environment's reference)
        const uint32_t at = buf + 0x1a0000u + 0x138c0u + 0x40u;          // (the second picture slot's packet: unused)
        auto q = [](uint32_t a, uint64_t lo, uint64_t hi) {
            wr<uint64_t>(a, lo);
            wr<uint64_t>(a + 8, hi);
        };
        q(at, rd<uint64_t>(list), rd<uint64_t>(list + 8));               // the environment
        q(at + 0x10, 0x10000005u, 0);                                      // cnt: 5 quadwords
        q(at + 0x20, 1ull | 1ull << 15 | 1ull << 46 | 6ull << 47 | 4ull << 60, 0x551e);  // GIF: a sprite; A+D, RGBAQ, XYZ2 x2
        q(at + 0x30, 0x30000, 0x47);                                       // TEST_1: depth always passes
        q(at + 0x40, 0, 0x80ull << 32);                                    // black
        q(at + 0x50, 0, 0);
        q(at + 0x60, 0xffffull | 0xffffull << 32, 0);                     // (the scissor clips it to the frame)
        q(at + 0x70, 0x20000000u | static_cast<uint64_t>(list + 0x10) << 32, 0);  // next: the strips and the text
        wr<uint32_t>(end_tag + 4, at);
    }
    void show(Ctx& c, const std::vector<uint8_t>& rgba, int w, int h) {
        if (w <= 0 || h <= 0 || rgba.size() < static_cast<size_t>(w) * h * 4) return;  // (a picture smaller than the header said)
        const int mw = w / 16, mh = h / 16;
        uint8_t* pic = ee_detail::g_ram + (buf & 0x03ffffffu);
        for (int x = 0; x < mw; ++x)
            for (int y = 0; y < mh; ++y) {
                uint8_t* mb = pic + (static_cast<size_t>(x) * mh + y) * 0x400;
                for (int r = 0; r < 16; ++r) {
                    const uint8_t* src = &rgba[(static_cast<size_t>(y * 16 + r) * w + x * 16) * 4];
                    for (int k = 0; k < 16; ++k) {
                        mb[(r * 16 + k) * 4 + 0] = src[k * 4 + 0];
                        mb[(r * 16 + k) * 4 + 1] = src[k * 4 + 1];
                        mb[(r * 16 + k) * 4 + 2] = src[k * 4 + 2];
                        mb[(r * 16 + k) * 4 + 3] = 0x80;
                    }
                }
            }
        const uint32_t packet = buf + 0x1a0000u + 0x40u;  // the first picture slot's packet
        Ctx sub = c;
        auto arg = [&](int r, uint32_t v) { sub.gpr[r].lo = v; sub.gpr[r].hi = 0; };
        arg(4, packet);
        arg(5, buf);
        arg(6, static_cast<uint32_t>(w));
        arg(7, static_cast<uint32_t>(h));
        arg(8, 0);
        call(sub, player.play + 0xec0u);
        for (uint32_t t = packet; t < packet + 0x138c0u; t += 16)  // (its last tag: next, to the slot's list)
            if (rd<uint32_t>(t) == 0x20000000u && rd<uint32_t>(t + 4) == buf + 0x1c81c0u) {
                blank_sides(t);
                break;
            }
        sub = c;
        arg(4, 0);
        arg(5, 0);
        call(sub, 0x001244b8u);  // (the GIF's path idle, as the vsync handler waits)
        sub = c;
        arg(4, 2);
        call(sub, 0x00126f38u);  // the GIF's DMA channel
        const uint32_t chan = static_cast<uint32_t>(sub.gpr[2].lo);
        sub = c;
        arg(4, chan);
        arg(5, packet);
        call(sub, 0x00127220u);
    }
};

void wait_vsync() {
    const uint64_t v = kernel_vsyncs();
    while (kernel_vsyncs() == v) kernel_spin_wait();
}

IntroMovies g_intro;  // (the game's thread)
std::atomic<bool> g_skip_intro{false};

void play_movie(Ctx& c, const MoviePlayer& player) {
    const uint32_t lba = static_cast<uint32_t>(c.gpr[4].lo), bytes = static_cast<uint32_t>(c.gpr[5].lo);
    const int track = static_cast<int>(c.gpr[8].lo);
    static const bool off = std::getenv("RAC2_NO_MOVIES") != nullptr;
    uint32_t s_lba = 0, s_bytes = 0;  // (the voices' language: another disc's sound, languages.h)
    int s_track = 0;
    if (!movie_voice(lba, s_lba, s_bytes, s_track)) s_bytes = 0;
    const bool intro = g_skip_intro.load(std::memory_order_relaxed) && g_intro.own(player.image);
    if (off || intro || !movie_hw_enabled() || kernel_current_thread() == 0 || !movie_hw_open(lba, bytes, track, s_lba, s_bytes, s_track)) {
        std::fprintf(stderr, "[game] movie at sector %#x (%u bytes) skipped%s\n", lba, bytes, intro ? " (Intro Movies)" : "");
        c.set32(2, 1);
        return;
    }
    // New Game can enter the movie loop without another menu tick. Release
    // the frozen dialog and let the movie submit its own subtitle packets.
    menu_hide();
    static const char* const dump = std::getenv("RAC2_MOVIE_DUMP");  // (testing) <dir>: every 60th picture as movie_<n>.ppm
    const double fps = movie_hw_fps();
    const uint64_t v0 = kernel_vsyncs();
    std::vector<uint8_t> rgba, framed;
    long taken = 0;  // pictures decoded
    bool skipped = false;
    bool start_held = (pad_seen(0).buttons & kPadStart) != 0;  // (held as it starts: a press is a new one)
    static const bool host_show = std::getenv("RAC2_MOVIE_HOST_SHOW") != nullptr;
    const int mw = movie_hw_width(), mh = movie_hw_height();
    std::optional<GamePictures> game_pictures;
    if (!host_show && mw % 16 == 0 && mh % 16 == 0 && mw * mh * 4 <= 0xd0000) game_pictures.emplace(c, player);
    for (;;) {
        // the pictures due: by the sound the host has played (its device's clock), else by the vsyncs
        double t = movie_hw_audio_seconds();
        if (t < 0) t = static_cast<double>(kernel_vsyncs() - v0) / 60.0;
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
        if (fresh && game_pictures) {
            game_pictures->show(c, rgba, mw, mh);
        } else if (fresh) {  // shown as the player places it: centred in the 448 lines of the game's frame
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

template <int I>
void play_movie_at(Ctx& c) {
    play_movie(c, kMoviePlayers[I]);
}
template <int... I>
void register_movie_players(std::integer_sequence<int, I...>) {
    (register_override(kMoviePlayers[I].image, kMoviePlayers[I].play, play_movie_at<I>), ...);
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

// --- the wide view (tools/recomp/fixes.py _wide_view, _render_window) ---------------------------------------------
// As rac1-native's render_view_projection: the game's own projection (4:3) is the one the game's logic ever sees; a widened
// one exists only while the frame is drawn. The projection code (a camera at v1) is the game's: wide_view_out, after it
// derives the vertical view scale (+0xb4) from the horizontal one (+0xb0), widens the horizontal one by aspect / (4:3) in
// the widened copy only. That copy (view_shadow) runs the whole projection function again on a copy of the context: when
// the frame's drawing starts (view_window_open) and after each of the game's own projections while it draws
// (wide_view_end). What it changed in memory is noted byte by byte, its 4:3 value with it, and put back when the drawing
// ends (view_window_close; a byte written since by anything else is left), so the game's update reads its own view.
// wide_view_in: the camera's own scale put back before the projection or the camera's logic reads it.
namespace {
std::atomic<float> g_view_aspect{4.0f / 3.0f};
std::atomic<float> g_hud_aspect{0.0f};  // (set_hud_aspect)
std::atomic<float> g_view_fov{1.0f};     // (set_view_fov) the field of view's scale, both angles
std::atomic<bool> g_view_dirty{false};  // the setting changed: the projection derived again (wide_hud_scale)
uint32_t g_wide_at = 0, g_wide_own = 0, g_wide = 0;  // the camera's +0xb0, its own scale, the one written (bits)
std::array<std::pair<uint32_t, uint32_t>, 16> g_wide_seen{};  // the last scales written, with the own each was widened from
uint32_t g_wide_next = 0;
uint32_t g_projection = 0;  // the projection function (its address: the level's code), from its last call
uint32_t g_side_own = 0, g_side_of = 0;  // the 4:3 side scale (+0xb8, bits) and the own +0xb0 it was derived from
uint32_t g_wide_own_y = 0, g_wide_y = 0;  // the camera's own vertical scale (+0xb4) and the one written (the field of view)
uint32_t g_side_own_y = 0, g_side_of_y = 0;  // its side scale (+0xbc) and the own +0xb4 it was derived from
uint32_t g_side_moby = 0;  // (moby_side_in) the moby the pass draws in the side bands only
int g_window = 0;          // the frame's drawing running (view_window_open .. close; nested calls counted)
bool g_shadow = false;     // the widened copy of the projection running
uint64_t g_window_vsync = 0;  // the vsync of the last drawing seen (none for a while: the game's own widened, see legacy)
const bool g_wide_log = std::getenv("RAC2_WIDE_LOG") != nullptr;

// the widened copy's scales over the game's: horizontal (the picture's shape and the field of view), vertical
// The game's own 16:9 option (Options; its byte 0x1a7bb1, in every image's code): its frame is then 16:9 squeezed into the
// 4:3 frame (anamorphic: its view cropped vertically, its movies zoomed), the 2D still drawn for 4:3.
bool game_wide() { return ee_detail::g_ram != nullptr && rd<uint8_t>(0x1a7bb1u) != 0; }  // (no RAM yet: the setting at the start)
float game_aspect() { return game_wide() ? 16.0f / 9.0f : 4.0f / 3.0f; }
float view_scale_x() { return g_view_aspect.load(std::memory_order_relaxed) / game_aspect() * g_view_fov.load(std::memory_order_relaxed); }
float view_scale_y() { return g_view_fov.load(std::memory_order_relaxed); }
bool view_scaled() { return std::fabs(view_scale_x() - 1.0f) > 0.0001f || std::fabs(view_scale_y() - 1.0f) > 0.0001f; }

// The game's own projections are widened themselves (the view as before this, its state not kept) when no frame's drawing
// has been seen for a few vsyncs: a screen drawn by another function than the frame's (the front end's: its menus, the
// flight between planets), never a 4:3 world. Their scales are put back as each returns (wide_view_end).
bool wide_legacy() { return !g_shadow && kernel_vsyncs() > g_window_vsync + 4; }

// The camera's side scale (+0xb8) for a horizontal scale `own` (+0xb0, bits), as the projection derives it: 1 / b(a(1, own)),
// the game's own two functions run on a copy of the context (what they leave below the stack put back).
uint32_t side_scale(const Ctx& c, uint32_t own, uint32_t a, uint32_t b) {
    Ctx sub = c;
    const uint32_t sp = static_cast<uint32_t>(sub.gpr[29].lo) & 0x03ffffffu;
    if (sp < 0x400u) return 0;
    std::array<uint8_t, 0x400> below;
    std::memcpy(below.data(), ee_detail::g_ram + sp - 0x400u, below.size());
    const VUState vu0 = vu0_sync();
    sub.fpr[12] = 1.0f;
    std::memcpy(&sub.fpr[13], &own, 4);
    call(sub, a);
    sub.fpr[12] = sub.fpr[0];
    call(sub, b);
    sub.fpr[20] = 1.0f;
    I_DIV_S(sub, 0, 20, 0);
    vu0_sync() = vu0;
    std::memcpy(ee_detail::g_ram + sp - 0x400u, below.data(), below.size());
    uint32_t r;
    std::memcpy(&r, &sub.fpr[0], 4);
    return r;
}

void wide_restore() {
    if (g_wide_at != 0 && rd<uint32_t>(g_wide_at) == g_wide) wr<uint32_t>(g_wide_at, g_wide_own);
    g_wide_at = 0;
}

// What the widened copy may write: per projection function, the RAM pages it changed in its first runs (the whole RAM
// compared, kLearn times), the scratchpad, the stack below the caller's.
constexpr int kLearn = 4;
constexpr uint32_t kPage = 0x1000u, kStackBelow = 0x2000u;
struct ShadowPages {
    std::vector<uint32_t> pages;
    int learned = 0;
};
std::map<uint32_t, ShadowPages> g_shadow_pages;
std::vector<uint8_t> g_ram_copy;  // (learning)
// the bytes the widened copies changed, by EE address (the scratchpad's at 0x70000000 ..): the 4:3 value, the widened
std::map<uint32_t, std::pair<uint8_t, uint8_t>> g_undo;
// The same bytes kept by page, a bit each (RAC2_VIEW_UNDO_MAP=1: the map above, as before): the map's nodes, one a byte the
// copies changed, were most of view_shadow's time. The pages are kept once made, their bits cleared at the window's close.
struct UndoPage {
    uint32_t base = 0;
    uint64_t has[kPage / 64] = {};
    uint8_t was[kPage], now[kPage];
};
std::vector<std::unique_ptr<UndoPage>> g_undo_pages;
const bool g_undo_map = [] {
    const char* e = std::getenv("RAC2_VIEW_UNDO_MAP");
    return e != nullptr && e[0] == '1';
}();
UndoPage* undo_find(uint32_t base) {
    for (auto& u : g_undo_pages)
        if (u->base == base) return u.get();
    return nullptr;
}
// [a, e) of one page compared, its bytes before (`was`) and now: a byte noted that this run left as it was no longer the copy's;
// one it changed noted (as the map's loop below)
void undo_note(uint32_t a, uint32_t e, const uint8_t* was, const uint8_t* now) {
    const uint32_t base = a & ~(kPage - 1);
    UndoPage* u = undo_find(base);  // (made only when a byte is noted in it)
    for (uint32_t i = 0; i < e - a;) {
        const uint32_t o = a + i - base;
        if ((o & 63) == 0 && i + 64 <= e - a && std::memcmp(was + i, now + i, 64) == 0) {
            if (u != nullptr) u->has[o / 64] = 0;
            i += 64;
            continue;
        }
        if (was[i] != now[i]) {
            if (u == nullptr) {
                g_undo_pages.push_back(std::make_unique<UndoPage>());
                u = g_undo_pages.back().get();
                u->base = base;
            }
            u->has[o / 64] |= 1ull << (o & 63);
            u->was[o] = was[i];
            u->now[o] = now[i];
        } else if (u != nullptr) {
            u->has[o / 64] &= ~(1ull << (o & 63));
        }
        ++i;
    }
}

uint8_t* view_byte(uint32_t a) { return a >= SPR_BASE ? ee_detail::g_spr + (a - SPR_BASE) : ee_detail::g_ram + a; }

void view_shadow(const Ctx& c) {
    if (!view_scaled() || g_projection == 0 || g_shadow) return;
    const uint32_t sp = static_cast<uint32_t>(c.gpr[29].lo) & 0x03ffffffu;
    if (sp < kStackBelow) return;
    ShadowPages& sh = g_shadow_pages[g_projection];
    const bool learn = sh.learned < kLearn;
    // the ranges compared: [first, end)
    static std::vector<std::pair<uint32_t, uint32_t>> ranges;  // (kept: their capacity)
    static std::vector<uint8_t> before;
    ranges.clear();
    before.clear();
    for (uint32_t pg : sh.pages) ranges.push_back({pg, pg + kPage});
    ranges.push_back({sp - kStackBelow, sp});
    ranges.push_back({SPR_BASE, SPR_BASE + static_cast<uint32_t>(SPR_SIZE)});
    for (const auto& [a, e] : ranges) before.insert(before.end(), view_byte(a), view_byte(a) + (e - a));
    if (learn) {
        g_ram_copy.resize(0x02000000u);
        std::memcpy(g_ram_copy.data(), ee_detail::g_ram, g_ram_copy.size());
    }
    Ctx sub = c;
    g_shadow = true;
    call(sub, g_projection);
    g_shadow = false;
    if (learn) {
        for (uint32_t pg = 0; pg < 0x02000000u; pg += kPage)
            if (std::memcmp(g_ram_copy.data() + pg, ee_detail::g_ram + pg, kPage) != 0 && (pg + kPage <= sp - kStackBelow || pg >= sp) &&
                std::find(sh.pages.begin(), sh.pages.end(), pg) == sh.pages.end()) {
                // (a page found now: compared from the copy, put in the ranges for this run)
                sh.pages.push_back(pg);
                ranges.insert(ranges.begin(), {pg, pg + kPage});
                before.insert(before.begin(), g_ram_copy.begin() + pg, g_ram_copy.begin() + pg + kPage);
            }
        if (++sh.learned == kLearn && g_wide_log)
            std::fprintf(stderr, "[wide] projection %08x: its widened copy writes %zu page(s)\n", g_projection, sh.pages.size());
    }
    size_t at = 0;
    for (const auto& [a, e] : ranges) {
        const uint8_t* was = before.data() + at;
        const uint8_t* now = view_byte(a);
        if (!g_undo_map) {
            for (uint32_t p = a; p < e;) {  // (by page)
                const uint32_t q = std::min(e, (p & ~(kPage - 1)) + kPage);
                undo_note(p, q, was + (p - a), view_byte(p));
                p = q;
            }
            at += e - a;
            continue;
        }
        // a byte noted before that this run left as the game's own: no longer the widened copy's
        for (auto it = g_undo.lower_bound(a); it != g_undo.end() && it->first < e;)
            it = was[it->first - a] == now[it->first - a] ? g_undo.erase(it) : std::next(it);
        for (uint32_t i = 0; i < e - a;) {
            if (i + 8 <= e - a && std::memcmp(was + i, now + i, 8) == 0) {
                i += 8;
                continue;
            }
            if (was[i] != now[i]) g_undo[a + i] = {was[i], now[i]};
            ++i;
        }
        at += e - a;
    }
}
}  // namespace

void wide_view_in(Ctx&) { wide_restore(); }

void wide_view_out(Ctx& c, uint32_t projection, uint32_t side_a, uint32_t side_b) {
    g_projection = projection;
    const uint32_t cam = static_cast<uint32_t>(c.gpr[3].lo) + 0xb0u;
    const float k = view_scale_x(), ky = view_scale_y();
    if (!view_scaled() || (!g_shadow && !wide_legacy())) {
        if (!view_scaled()) {  // (the frame drawn with the game's own view: the MRP's screen passes take it; else the widened copy's, below)
            float tx, ty;
            std::memcpy(&tx, ee_detail::g_ram + (cam & 0x03ffffffu), 4);
            std::memcpy(&ty, ee_detail::g_ram + ((cam + 4) & 0x03ffffffu), 4);
            mrp::g_view_tan_x.store(tx, std::memory_order_relaxed);
            mrp::g_view_tan_y.store(ty, std::memory_order_relaxed);
        }
        return;
    }
    g_wide_at = cam;
    g_wide_own = rd<uint32_t>(cam);
    // A scale this code widened, back in the camera as its own: the game kept a copy of the camera while widened (the
    // pause menu's) and put it back. Its own is the one it was widened from, or it would widen again at each such copy.
    for (const auto& [wide, own] : g_wide_seen)
        if (wide == g_wide_own && own != 0) {
            if (g_wide_log)
                std::fprintf(stderr, "[wide] vsync %llu: cam %08x widened scale %08x back, own %08x (ra %08x)\n",
                             static_cast<unsigned long long>(kernel_vsyncs()), cam, wide, own, static_cast<uint32_t>(c.gpr[31].lo));
            g_wide_own = own;
            break;
        }
    float f;
    std::memcpy(&f, &g_wide_own, 4);
    f *= k;
    std::memcpy(&g_wide, &f, 4);
    wr<uint32_t>(cam, g_wide);
    // the vertical one (+0xb4, just derived from the own horizontal one) by the field of view
    g_wide_own_y = rd<uint32_t>(cam + 4);
    std::memcpy(&f, &g_wide_own_y, 4);
    f *= ky;
    std::memcpy(&g_wide_y, &f, 4);
    wr<uint32_t>(cam + 4, g_wide_y);
    if (game_wide()) {  // the game's 16:9 then narrows the vertical one by 0x3f400001 (0.75): as the pass sees them
        Ctx m = c;
        std::memcpy(&m.fpr[1], "\x01\x00\x40\x3f", 4);
        for (uint32_t* v : {&g_wide_y, &g_wide_own_y}) {
            std::memcpy(&m.fpr[0], v, 4);
            I_MUL_S(m, 0, 0, 1);
            std::memcpy(v, &m.fpr[0], 4);
        }
    }
    if (g_side_of != g_wide_own || g_side_own == 0) {
        g_side_own = side_scale(c, g_wide_own, side_a, side_b);
        g_side_of = g_wide_own;
    }
    if (g_side_of_y != g_wide_own_y || g_side_own_y == 0) {  // (+0xbc: the same derivation from +0xb4)
        g_side_own_y = side_scale(c, g_wide_own_y, side_a, side_b);
        g_side_of_y = g_wide_own_y;
    }
    {  // (the widened view the frame is drawn with: the MRP's screen passes, runtime/mrp/mrp_view.h)
        float tx, ty;
        std::memcpy(&tx, &g_wide, 4);
        std::memcpy(&ty, &g_wide_y, 4);
        mrp::g_view_tan_x.store(tx, std::memory_order_relaxed);
        mrp::g_view_tan_y.store(ty, std::memory_order_relaxed);
    }
    if (g_wide_seen[g_wide_next].first != g_wide && g_wide_seen[(g_wide_next + 15) % 16].first != g_wide) {
        g_wide_seen[g_wide_next] = {g_wide, g_wide_own};
        g_wide_next = (g_wide_next + 1) % 16;
    }
}

// (the projection's return) one of the game's own while the frame is drawn: the widened copy after it. One widened itself
// (wide_legacy): its scales put back now, what it derived from them kept. What reads them after it is the game's logic:
// the front end's flight between planets frames its camera with +0xb0, and with a widened one past 21:9 moved it closer.
void wide_view_end(Ctx& c) {
    if (g_window > 0 && !g_shadow) view_shadow(c);
    else if (g_window == 0 && !g_shadow && g_wide_at != 0) {
        if (rd<uint32_t>(g_wide_at + 4) == g_wide_y) wr<uint32_t>(g_wide_at + 4, g_wide_own_y);
        wide_restore();
    }
}

void view_window_open(Ctx& c) {
    g_window_vsync = kernel_vsyncs();
    picture_squeeze_update();
    if (g_window++ == 0) view_shadow(c);
}

void view_window_close(Ctx&) {
    if (g_window == 0 || --g_window > 0) return;
    for (const auto& [a, v] : g_undo) {
        uint8_t* p = view_byte(a);
        if (*p == v.second) *p = v.first;
    }
    g_undo.clear();
    for (auto& u : g_undo_pages)
        for (uint32_t w = 0; w < kPage / 64; ++w)
            for (uint64_t m = u->has[w]; m != 0; m &= m - 1) {
                const uint32_t o = w * 64 + static_cast<uint32_t>(__builtin_ctzll(m));
                uint8_t* p = view_byte(u->base + o);
                if (*p == u->now[o]) *p = u->was[o];
            }
    for (auto& u : g_undo_pages) std::memset(u->has, 0, sizeof u->has);
    g_wide_at = 0;
}


// (fixes.py _wide_hud) the HUD models' horizontal scale, in f2 before it is stored: cam+0x200 / cam+0xb0, the
// divisor still in f0. Read while the camera's +0xb0 is widened (the pause menu's buttons) it is put back to the 4:3
// one; the GS narrows the HUD with the rest of the 2D (gs::set_hud_squeeze).
void wide_hud_scale(Ctx& c) {
    // The setting changed: the projection (the function the wide view hooks: no arguments, the camera's globals)
    // derived again now. The game derives it only while it runs; paused (the menu, where the setting is changed) the world
    // would keep the old view until the menu closed. Here (the HUD's models, drawn in the menu too) on a copy of the
    // context, the VU0 state put back after.
    if (g_view_dirty.exchange(false, std::memory_order_relaxed) && g_projection != 0) {
        Ctx sub = c;
        const VUState vu0 = vu0_sync();
        call(sub, g_projection);
        vu0_sync() = vu0;
    }
    uint32_t div;
    std::memcpy(&div, &c.fpr[0], 4);
    if (g_wide_at == 0 || div != g_wide || div == g_wide_own) return;
    float f, w, own;
    std::memcpy(&f, &c.fpr[2], 4);
    std::memcpy(&w, &g_wide, 4);
    std::memcpy(&own, &g_wide_own, 4);
    f *= w / own;
    std::memcpy(&c.fpr[2], &f, 4);
}

// The moby pass (rac1-native's 0x255d18 loop): vf2 the moby's position in the view (x, y made absolute), vf1.w its
// radius; it is drawn when z * vf20.x - (|x| - r * vf22.x) and the same in y are not negative. Both again with the
// game's own scales (+0xb0, +0xb8 and +0xb4, +0xbc as its projection has them), as the VU computes them.
void moby_side_in(Ctx& c) {
    g_side_moby = 0;
    if (g_wide_at == 0 || g_side_own == 0) return;
    const VUState& s = vu0_sync();
    if (s.vf[20].u[0] != g_wide || s.vf[20].u[1] != g_wide_y) return;  // (not the widened camera's pass)
    using namespace vun;
    FlagRegs f;
    const uint32_t own[2] = {g_wide_own, g_wide_own_y}, side[2] = {g_side_own, g_side_own_y};
    for (int i = 0; i < 2; ++i) {
        const uint32_t v5 = macw(f, i, cop(own[i]) * cop(s.vf[2].u[2]));
        const uint32_t v8 = macw(f, i, cop(side[i]) * cop(s.vf[1].u[3]));
        const uint32_t v6 = macw(f, i, cop(s.vf[2].u[i]) - cop(v8));
        const uint32_t v7 = macw(f, i, cop(v5) - cop(v6));
        if ((v7 & 0x80000000u) != 0) g_side_moby = static_cast<uint32_t>(c.gpr[30].lo);
    }
}
// (after the pass's store) a moby in the side bands only: +0x31 as the 4:3 pass leaves a moby it culls
void moby_side_out(Ctx& c) {
    if (g_side_moby != 0 && g_side_moby == static_cast<uint32_t>(c.gpr[30].lo)) wr<uint8_t>(g_side_moby + 0x31u, 0);
    g_side_moby = 0;
}

void set_view_aspect(float aspect) {
    aspect = std::clamp(aspect, 4.0f / 3.0f, 32.0f / 9.0f);
    if (g_view_aspect.exchange(aspect, std::memory_order_relaxed) != aspect) g_view_dirty.store(true, std::memory_order_relaxed);
    gs::set_hud_squeeze(aspect * 0.75f);  // (the 2D keeps its shape)
    picture_squeeze_update();
    set_hud_aspect(g_hud_aspect.load(std::memory_order_relaxed));
}
float view_aspect() { return g_view_aspect.load(std::memory_order_relaxed); }

namespace {
// the pictures' (the movies', the front end's pages) narrowing: to their own shape, 4:3, or 16:9 with the game's option
// (its movies made for it); polled where the game's option may have changed (a frame drawn, a movie started)
// The game's own 16:9 option is kept off (its byte, as the menu or a save left it): the host's Aspect Ratio widens the view
// instead, and the game's would crop it vertically (the cut-scenes' cameras then too close, inside Ratchet).
void picture_squeeze_update() {
    if (game_wide()) wr<uint8_t>(0x1a7bb1u, 0);
    gs::set_picture_squeeze(g_view_aspect.load(std::memory_order_relaxed) / game_aspect());
}
}  // namespace

namespace {
std::atomic<bool> g_skip_scenes{false}, g_fast_fades{false};
}
void set_skip_scenes(bool always) { g_skip_scenes.store(always, std::memory_order_relaxed); }
// before the test's `and v0,v0,v1` (v1 0xffff0000): v0 with a bit of it set
void skip_scenes_in(Ctx& c) {
    if (g_skip_scenes.load(std::memory_order_relaxed)) c.set32(2, static_cast<int32_t>(0xffff0000u));
}

void set_skip_intro(bool skip) { g_skip_intro.store(skip, std::memory_order_relaxed); }
void intro_vsync() { g_intro.vsync(overlay_name(), pad_seen(0).buttons); }

void set_fast_fades(bool fast) { g_fast_fades.store(fast, std::memory_order_relaxed); }
// the fade's count of frames, in v0
void fade_in(Ctx& c) {
    if (g_fast_fades.load(std::memory_order_relaxed)) c.set32(2, 0);
}

void set_view_fov(float scale) {
    scale = std::clamp(scale, 0.5f, 2.0f);
    if (g_view_fov.exchange(scale, std::memory_order_relaxed) != scale) g_view_dirty.store(true, std::memory_order_relaxed);
}

// --- the HUD's elements in a wide picture (tools/recomp/fixes.py _hud_sides) -----------------------------------------
// Two kinds of HUD element: the 13 slots (0x90 bytes each, the flags at +0x60: 4 sliding in from the left, 8 from the
// right; a slot keeps its place), and the widgets (the top bar's models, bars, sprites and texts: their place
// on the 512 x 448 screen, y below 40: x 10 .. 64 for the left corner's, 440 .. 498 for the right's, the middle's in
// between). Each element's packets, [cursor before, cursor after), are noted; the DMA hands them to the GS within the next
// vsyncs (the packets are double-buffered: the same memory is written again two frames on), so a note lasts 2 vsyncs. The
// GS replica narrows every HUD primitive with the 2D, the HUD's 3D models among them (they are depth tested at depths
// the world's effects have, which the 2D's narrowing otherwise leaves alone), and moves those of a side element toward
// the picture's side (Options > Graphics > HUD; gs::set_hud_side, Gs::squeeze_2d).
namespace {
struct HudNote {
    uint32_t first, end;
    uint8_t side;  // 1 left, 2 right, 3 none (the HUD's, where it is), 4 by place (the ship's HUD, fixes.py _ship_hud), 5 about
                   // its middle (a lock-on box, fixes.py _lock_box)
    uint16_t middle;  // (side 5) the box's middle, x on the 512-wide screen in sixteenths
    uint64_t vsync;
};
std::vector<HudNote> g_hud_notes;
EePageFilter g_hud_pages;  // (the pages g_hud_notes touch)
uint64_t g_hud_gen = 0;    // (mrp/mark_cache.h: moved at each note made, grown or dropped)
mrp::MarkCache g_hud_cache;
// The elements being drawn, outermost first (a slot, a widget inside it): the side (an element with none inherits its
// parent's) and the cursor before it. The outermost element with a side notes its packets with it; every other element
// notes them as the HUD's (a note with a side wins where they overlap: hud_side_at).
struct HudOpen {
    uint8_t side;
    uint32_t at;
    uint16_t middle;
};
std::vector<HudOpen> g_hud_open;
bool hud_wide() {
    const float a = g_hud_aspect.load(std::memory_order_relaxed);
    return a > 4.0f / 3.0f + 0.001f && g_view_aspect.load(std::memory_order_relaxed) > 4.0f / 3.0f + 0.001f;
}
bool view_wide() { return g_view_aspect.load(std::memory_order_relaxed) > 4.0f / 3.0f + 0.001f; }
// A widget's side from its place: the top bar's corners only (the weapon's at x 10 .. 64, the bolts' at 440 .. 498, y 10 ..
// 18.5; health in the middle stays). The bounds are tight: the Load Game page's first slot frame is at 87, 74, the weapons
// page's first icon at 34 .. 50, 59 .. 77.
uint8_t hud_corner(float x, float y) { return !hud_wide() || y >= 40.0f ? 0 : x < 72.0f ? 1 : x > 432.0f ? 2 : 0; }
void hud_note(uint32_t first, uint32_t end, uint8_t side, uint16_t middle = 0) {
    const uint64_t now = kernel_vsyncs();
    ++g_hud_gen;
    if (!g_hud_notes.empty() && g_hud_notes.back().end == first && g_hud_notes.back().side == side && g_hud_notes.back().middle == middle)
        g_hud_notes.back().end = end, g_hud_notes.back().vsync = now;
    else
        g_hud_notes.push_back({first, end, side, middle, now});
    g_hud_pages.add(first, end);
}
void hud_begin(uint8_t side, uint32_t cursor, Ctx* c = nullptr, float x = 0, float y = 0, uint16_t middle = 0) {
    static const bool log = std::getenv("RAC2_HUD_LOG") != nullptr;  // (testing) each element with a side
    if (log && c != nullptr && side != 0)
        std::fprintf(stderr, "[hud] vsync %llu: side %u at %.1f, %.1f, ra %08x, depth %zu\n", static_cast<unsigned long long>(kernel_vsyncs()),
                     side, x, y, static_cast<uint32_t>(c->gpr[31].lo), g_hud_open.size());
    if (g_hud_open.size() >= 16) g_hud_open.clear();  // (unbalanced: never expected)
    const uint8_t parent = g_hud_open.empty() ? 0 : g_hud_open.back().side;
    g_hud_open.push_back({parent != 0 && side != 5 ? parent : side, rd<uint32_t>(cursor) & 0x03ffffffu, middle});
}
void hud_end(uint32_t cursor) {
    if (g_hud_open.empty()) return;
    const HudOpen o = g_hud_open.back();
    g_hud_open.pop_back();
    const uint32_t end = rd<uint32_t>(cursor) & 0x03ffffffu;
    if (end <= o.at || end - o.at >= 0x100000u) return;
    if (o.side == 5) hud_note(o.at, end, 5, o.middle);  // (a lock-on box: its own, wherever it is drawn)
    else if (o.side != 0 && (g_hud_open.empty() || g_hud_open.back().side == 0)) hud_note(o.at, end, o.side);
    else hud_note(o.at, end, 3);
}
}  // namespace

void set_hud_aspect(float aspect) {
    g_hud_aspect.store(aspect, std::memory_order_relaxed);
    const float view = g_view_aspect.load(std::memory_order_relaxed);
    // the box the side elements are anchored to: its width over the 4:3 frame's
    const float box = std::min(std::max(aspect, 4.0f / 3.0f), view) * 0.75f;
    gs::set_hud_widen(box);
}

void hud_slot_in(Ctx& c, uint32_t cursor) {
    if (!view_wide()) return g_hud_open.clear();
    const uint32_t f = rd<uint32_t>(static_cast<uint32_t>(c.gpr[16].lo) + 0x60);  // (s0: the slot; a0 is set in the call's delay slot)
    static const bool log = std::getenv("RAC2_HUD_LOG") != nullptr && std::atoi(std::getenv("RAC2_HUD_LOG")) == 2;
    if (log) {  // (testing) each slot once: its address, draw function and flags
        static std::set<uint64_t> seen;
        const uint32_t s0 = static_cast<uint32_t>(c.gpr[16].lo);
        if (seen.insert(static_cast<uint64_t>(rd<uint32_t>(s0 + 0x18)) << 32 | f).second)
            std::fprintf(stderr, "[hud] vsync %llu: slot %08x draw %08x flags %08x\n", static_cast<unsigned long long>(kernel_vsyncs()), s0,
                         rd<uint32_t>(s0 + 0x18), f);
    }
    // a slot keeps its place: its flags are where it slides in from (the quick select's ring, 4: from the left, its
    // middle place in the 4:3 frame), not a corner; the corners' widgets inside it take theirs from their place
    hud_begin(0, cursor);
}
void hud_slot_out(Ctx&, uint32_t cursor) { hud_end(cursor); }

void hud_widget_in(Ctx& c, uint32_t cursor) {
    if (!view_wide()) return g_hud_open.clear();
    const uint32_t place = rd<uint32_t>(static_cast<uint32_t>(c.gpr[4].lo));  // (a0: the widget; its place, x then y)
    const uint32_t xb = rd<uint32_t>(place), yb = rd<uint32_t>(place + 4);
    float x, y;
    std::memcpy(&x, &xb, 4);
    std::memcpy(&y, &yb, 4);
    // (the quick select's ring, y 113 .. 298, and the menus' widgets, the pause menu's at x 124, are left where they are)
    hud_begin(hud_corner(x, y), cursor, &c, x, y);
}
void hud_widget_out(Ctx&, uint32_t cursor) { hud_end(cursor); }

// (fixes.py _hud_bolts) drawn outside the widgets, at the right corner's side: the main counter's thousands separators
// and the bolts just picked up (their box and number, under the main counter)
void hud_element_in(Ctx&, uint32_t cursor, uint32_t side) {
    if (!view_wide()) return g_hud_open.clear();
    hud_begin(hud_wide() ? static_cast<uint8_t>(side) : 0, cursor);
}
void hud_element_out(Ctx&, uint32_t cursor) { hud_end(cursor); }

// (fixes.py _lock_box) a lock-on box: four corners turned about its middle (f12, f13: its place on the 512-wide screen), drawn on
// the 4:3 screen where the widened view puts the enemy -- its place right, its corners stretched with the 2D; noted with its middle,
// the GS replica narrows its primitives about it (whatever the HUD option: a shape, not a place)
void hud_lock_in(Ctx& c, uint32_t cursor) {
    if (!view_wide()) return g_hud_open.clear();
    const float x = std::clamp(c.fpr[12], 0.0f, 4095.0f);
    hud_begin(5, cursor, &c, x, c.fpr[13], static_cast<uint16_t>(x * 16.0f));
}
void hud_lock_out(Ctx&, uint32_t cursor) { hud_end(cursor); }

// the HUD's model draw (fixes.py _wide_hud), within a slot or a widget or not (the weapon's icon): its packets the HUD's,
// in the 2D list and in the 3D one (the icons' models)
namespace {
uint32_t g_hud_model_3d = 0;  // the 3D packets' cursor when the model draw started
}  // namespace
void hud_model_in(Ctx& c, uint32_t cursor, uint32_t gp_cursor) {
    if (!view_wide()) return g_hud_open.clear();
    // (its side its widget's, as it is drawn inside one -- the top bar's icons --; one drawn on its own is a menu's, the weapons
    // page's grid's at the top left among them, and stays)
    hud_begin(0, cursor);
    g_hud_model_3d = rd<uint32_t>(static_cast<uint32_t>(c.gpr[28].lo) + static_cast<uint32_t>(static_cast<int16_t>(gp_cursor))) & 0x03ffffffu;
}
void hud_model_out(Ctx& c, uint32_t cursor, uint32_t gp_cursor) {
    const uint8_t side = g_hud_open.empty() || g_hud_open.back().side == 0 ? 3 : g_hud_open.back().side;
    hud_end(cursor);
    if (!view_wide() || g_hud_model_3d == 0) return;
    const uint32_t end = rd<uint32_t>(static_cast<uint32_t>(c.gpr[28].lo) + static_cast<uint32_t>(static_cast<int16_t>(gp_cursor))) & 0x03ffffffu;
    if (end > g_hud_model_3d && end - g_hud_model_3d < 0x100000u) hud_note(g_hud_model_3d, end, side);
    g_hud_model_3d = 0;
}

namespace {
// the scan (an address on a page the notes touch): the mark of the notes covering `a` (a note with a side wins), its side and
// (side 5) its middle above (hud_mark_at); `e` the range it holds for (mrp/mark_cache.h)
uint32_t hud_scan(uint32_t a, mrp::MarkCache::Entry& e) {
    e.gen = g_hud_gen;
    e.check = 0;
    e.lo = 0, e.hi = 0x04000000u;  // (the 64 MB: the EE's 32 and the host's lists above them)
    uint32_t mark = 0;
    for (const HudNote& n : g_hud_notes) {
        mrp::mark_bounds(a, n.first, n.end, e.lo, e.hi);
        if (a >= n.first && a < n.end && ((mark & 0xff) == 0 || (mark & 0xff) == 3)) mark = n.side | static_cast<uint32_t>(n.middle) << 8;
    }
    return mark;
}
}  // namespace

uint32_t hud_mark_at(uint32_t a) {
    if (g_hud_notes.empty()) return 0;
    const uint64_t now = kernel_vsyncs();
    if (g_hud_notes.front().vsync + 2 < now) {
        g_hud_notes.erase(std::remove_if(g_hud_notes.begin(), g_hud_notes.end(), [now](const HudNote& n) { return n.vsync + 2 < now; }),
                          g_hud_notes.end());
        g_hud_pages.clear();
        for (const HudNote& n : g_hud_notes) g_hud_pages.add(n.first, n.end);
        ++g_hud_gen;
    }
    a &= 0x03ffffffu;
    if (!g_hud_pages.maybe(a)) return 0;  // (most transfers: a page no note touches)
    if (const mrp::MarkCache::Entry* c = g_hud_cache.find(g_hud_gen, a)) {
        if (mrp::marks_check_on()) {
            mrp::MarkCache::Entry e;
            mrp::marks_check(0, hud_scan(a, e) == c->val);
        }
        return c->val;
    }
    mrp::MarkCache::Entry e;
    e.val = hud_scan(a, e);
    g_hud_cache.put(e);
    return e.val;
}

void trace_call(Ctx& c, uint32_t addr) {
    static std::map<uint32_t, long> seen;
    static const long most = std::getenv("RAC2_TRACE_MOST") != nullptr ? std::atol(std::getenv("RAC2_TRACE_MOST")) : 40;
    if (seen[addr]++ >= most) return;
    std::fprintf(stderr, "[call] %08x(%08x, %08x, %08x, %08x, %08x, %08x) ra %08x vsync %llu\n", addr, static_cast<uint32_t>(c.gpr[4].lo),
                 static_cast<uint32_t>(c.gpr[5].lo), static_cast<uint32_t>(c.gpr[6].lo), static_cast<uint32_t>(c.gpr[7].lo),
                 static_cast<uint32_t>(c.gpr[8].lo), static_cast<uint32_t>(c.gpr[9].lo), static_cast<uint32_t>(c.gpr[31].lo),
                 static_cast<unsigned long long>(kernel_vsyncs()));
}

// The movie player's copy in each level's code (the movies a level plays: Aranos' third, ...): the same function as the
// front end's (0x34ef58), at these addresses (level00 .. level26, front2)
void game_register() {
    register_movie_players(std::make_integer_sequence<int, 29>{});
    if (std::getenv("RAC2_TRACE_MPEG") != nullptr)
        register_traced(std::make_integer_sequence<int, static_cast<int>(sizeof kTraced / sizeof kTraced[0])>{});
}

}  // namespace rac2::rc
