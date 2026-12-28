// See game.h.
#include "game/control_style.h"
#include "host/behav_trace.h"
#include "host/game.h"
#include "host/mods_menu.h"
#include "host/progress.h"

#include <formats/iso9660.h>
#include <runtime/kernel/mods.h>
#include <game/image_table.h>
#include <game/ports.h>
#include "rac_game/prof.h"
#include <rac/crash/crash.h>
#include <runtime/ee/ps2_fpu.h>
#include <rac/ps2/snd989_iop.h>
#include <rac/ps2/snd989_stream.h>
#include <rac/ps2/movie_hw.h>
#include <runtime/kernel/ee_memory.h>
#include <cstdlib>
#include <runtime/recomp/rc_game.h>
#include <runtime/recomp/rc_menu_screen.h>
#include <runtime/recomp/rc_gpu.h>
#include <runtime/recomp/rc_hw.h>
#include <runtime/recomp/rc_iop.h>
#include <runtime/recomp/rc_kernel.h>
#include <runtime/recomp/rc_libkernel.h>
#include <runtime/recomp/rc_pad.h>
#include <runtime/recomp/rc_mc.h>
#include <runtime/recomp/rc_runtime.h>

#include <algorithm>
#if defined(__linux__)
#include <sys/resource.h>
#endif
#ifdef __APPLE__
#include <pthread.h>
#include <sys/qos.h>
#endif
#include <chrono>
#include <condition_variable>
#include <thread>
#include <cstdio>
#include <cstring>

namespace rac2::rc {
void register_generated_images();
}

namespace rac2::host {

namespace {

constexpr std::uint64_t kElfRamSize = 64ull * 1024 * 1024;  // (runtime/kernel/ee_memory.cpp's RAM_SIZE: the EE's RAM as built)

std::uint32_t rd32(const std::vector<std::uint8_t>& b, std::size_t o) {
    std::uint32_t v;
    std::memcpy(&v, b.data() + o, 4);
    return v;
}

// The boot ELF named by SYSTEM.CNF's BOOT2 line ("cdrom0:\SCUS_972.68;1").
bool boot_elf(const formats::Iso& iso, std::string& name, std::vector<std::uint8_t>& elf) {
    std::vector<std::uint8_t> cnf;
    if (!iso.read_file("SYSTEM.CNF", cnf)) return false;
    const std::string s(cnf.begin(), cnf.end());
    const std::size_t p = s.find("BOOT2");
    if (p == std::string::npos) return false;
    const std::size_t a = s.find('\\', p), e = s.find(';', p);
    if (a == std::string::npos || e == std::string::npos) return false;
    name = s.substr(a + 1, e - a - 1);
    return iso.read_file(name, elf);
}

}  // namespace

bool game_boot(formats::Iso& iso, const std::string& iso_path, std::string& error) {
    mods_install(iso_path);  // (the mods' sectors over the disc's, docs/mods.md: before the game's first read; no mod, or RAC2_MODS=0: the disc as it is)
    mods_menu_attach();  // (Options > Mods in the title's menu, when there are mods)
    std::string name;
    std::vector<std::uint8_t> elf;
    if (!boot_elf(iso, name, elf)) {
        error = "no boot ELF on the disc";
        return false;
    }
    rac::crash::set(rac::crash::Field::kDisc, name.c_str());
    // The ELF's header and segments checked against the file and the EE's RAM first (a damaged or wrong image is an
    // error, not a write outside RAM).
    if (elf.size() < 0x34 || std::memcmp(elf.data(), "\x7f" "ELF", 4) != 0 || elf[4] != 1 /*ELFCLASS32*/) {
        error = "the disc's boot program (" + name + ") is not a PS2 ELF";
        return false;
    }
    const std::uint32_t entry = rd32(elf, 0x18), phoff = rd32(elf, 0x1c);
    std::uint16_t phnum;
    std::memcpy(&phnum, elf.data() + 0x2c, 2);
    if (std::uint64_t(phoff) + 32ull * phnum > elf.size()) {
        error = "the disc's boot program (" + name + ") is damaged";
        return false;
    }
    for (std::uint32_t i = 0; i < phnum; ++i) {
        const std::size_t ph = phoff + 32u * i;
        if (rd32(elf, ph) != 1) continue;
        const std::uint64_t off = rd32(elf, ph + 4), vaddr = rd32(elf, ph + 8), filesz = rd32(elf, ph + 16), memsz = rd32(elf, ph + 20);
        if (off + filesz > elf.size() || filesz > memsz || vaddr + memsz > kElfRamSize) {
            error = "the disc's boot program (" + name + ") is damaged";
            return false;
        }
    }
    init_memory();
    std::uint8_t* ram = ee_detail::g_ram;
    for (std::uint32_t i = 0; i < phnum; ++i) {
        const std::size_t ph = phoff + 32u * i;
        if (rd32(elf, ph) != 1) continue;  // PT_LOAD
        const std::uint32_t off = rd32(elf, ph + 4), vaddr = rd32(elf, ph + 8), filesz = rd32(elf, ph + 16), memsz = rd32(elf, ph + 20);
        std::memset(ram + vaddr, 0, memsz);
        std::memcpy(ram + vaddr, elf.data() + off, filesz);
    }
    rc::register_generated_images();
    rc::libkernel_register();
    rc::game_register();
    rc::pad_register();
    game::ports_register();
    game::control_style_install();  // (the Modern style's triggers; nothing in Third Person)
    rc::iop_start(&iso, iso_path.c_str());
    rc::hw_install();
    rc::gpu_install();
    ps2fpu::enter_ee_rounding();
    rc::kernel_boot(entry, "cdrom0:\\" + name + ";1");
    behav_trace_init();  // (RAC2_BEHAV_TRACE, docs/verify.md)
    if (behav_trace_active()) std::atexit(behav_trace_shutdown);
    return true;
}

#if defined(__linux__)
namespace {
// (RAC2_VSYNC_RUSAGE=<ms>, testing) a vsync of the game's thread longer than <ms>: its wall time, its CPU time (user, system), its
// page faults and context switches (voluntary: it waited; involuntary: it was preempted) on stderr -- what a slow vsync waited for
struct VsyncRusage {
    double limit = -1;
    rusage r0{};
    std::chrono::steady_clock::time_point t0;
    VsyncRusage() {
        static const double lim = [] {
            const char* e = std::getenv("RAC2_VSYNC_RUSAGE");
            return e != nullptr ? std::atof(e) : -1.0;
        }();
        limit = lim;
        if (limit < 0) return;
        getrusage(RUSAGE_THREAD, &r0);
        t0 = std::chrono::steady_clock::now();
    }
    ~VsyncRusage() {
        if (limit < 0) return;
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        if (ms < limit) return;
        rusage r1{};
        getrusage(RUSAGE_THREAD, &r1);
        auto tv = [](const timeval& a, const timeval& b) { return (b.tv_sec - a.tv_sec) * 1e3 + (b.tv_usec - a.tv_usec) * 1e-3; };
        std::fprintf(stderr, "[vsync-rusage] vsync %llu: %.2f ms, user %.2f, system %.2f; faults major %ld minor %ld; switches voluntary %ld involuntary %ld\n",
                     static_cast<unsigned long long>(rc::kernel_vsyncs()), ms, tv(r0.ru_utime, r1.ru_utime), tv(r0.ru_stime, r1.ru_stime),
                     r1.ru_majflt - r0.ru_majflt, r1.ru_minflt - r0.ru_minflt, r1.ru_nvcsw - r0.ru_nvcsw, r1.ru_nivcsw - r0.ru_nivcsw);
    }
};
}  // namespace
#endif

bool game_speed_applies() {
    // the game's mode (docs/graphics.md, "Game Speed"): 0 in play; 1, 4 the front end's menus and loads, 2 an in-engine cutscene,
    // 3 the pause menu and the map, 5 a vendor, 6 a level's start (the landing). The front end's image never applies (its
    // logos, its menus), nor a movie
    const game::ImageTable* t = game::image_table();
    const int mode = t != nullptr ? rc::rd<std::int32_t>(t->g.game_mode) : -1;
    const bool front = t == nullptr || std::strncmp(t->image, "front", 5) == 0, movie = movie_hw_is_open();
    const bool applies = !front && mode == 0 && !movie;
    static const bool log = std::getenv("RAC2_SPEED_LOG") != nullptr;
    static int last_mode = -2, last = -1;
    static bool last_movie = false;
    static const game::ImageTable* last_t = nullptr;
    if (log && (t != last_t || mode != last_mode || movie != last_movie || static_cast<int>(applies) != last)) {
        std::fprintf(stderr, "[speed] vsync %llu: %s, game mode %d, movie %d: Game Speed %s\n", static_cast<unsigned long long>(rc::kernel_vsyncs()),
                     t != nullptr ? t->image : "-", mode, movie, applies ? "applies" : "not (full speed)");
        last_t = t, last_mode = mode, last_movie = movie, last = applies;
    }
    return applies;
}

// A level's load (the game's mode 6): the ship's flight, then the landing.
static bool level_loading() {
    const game::ImageTable* t = game::image_table();
    return t != nullptr && rc::rd<std::int32_t>(t->g.game_mode) == 6;
}

bool game_vsync(std::vector<std::uint32_t>& rgba, int& w, int& h, bool& running, void (*drawn)(void*), void* arg) {
#if defined(__linux__)
    VsyncRusage vsync_rusage;
#endif
    RAC_PROF_ZONE(kGameCode);  // (the vsync's host work too; its waits and its sound in their own stages)
    rc::pad_vsync();
    rc::intro_vsync();
    rc::mc_image(rc::overlay_name());
    static bool async = false;  // (RAC2_GS_DEPTH: the GS threads tell it themselves, a vsync or more behind; once they run)
    if (drawn != nullptr && !async) async = rc::gpu_vsync_drawn_async(drawn, arg);
    const bool shown = rc::gpu_vsync(rgba, w, h);
    // (a new game without a save leaves its question's page open: HD Menus would keep it over the whole flight)
    if (level_loading()) rc::menu_hide();
    else rc::menu_tick();
    if (drawn != nullptr && !async) drawn(arg);
    running = rc::kernel_frame();
    progress_vsync();
    {  // the IOP's 1/60 s (ADR 0013; the engine's group iop): the sounds' state the game reads advances (a sound ends, its handle
       // frees), the movie's sound of that 1/60 s is taken, and the commands of this vsync go to the host's mirror (the audio thread,
       // when a device plays)
        RAC_PROF_ZONE(kGameSound);
        static const bool set = [] {
            static std::FILE* const dump = std::getenv("RAC2_PCM_DUMP") != nullptr ? std::fopen(std::getenv("RAC2_PCM_DUMP"), "wb") : nullptr;
            static const bool stats = std::getenv("RAC2_PCM_STATS") != nullptr;  // (testing) the sound's peak, every 10 s
            static std::FILE* const dump_ = dump;
            if (dump_ != nullptr || stats) {
                rac2::snd989_set_sink([](const rac2::Snd989Out& out, int frames) {
                    // (testing) the IOP's sound, raw 48 kHz s16 stereo, 800 frames a vsync
                    if (dump_ != nullptr) std::fwrite(out.pcm, sizeof(std::int16_t) * 2, static_cast<size_t>(frames), dump_);
                    if (!stats) return;
                    // the game's 52 sound slots (0x70 bytes from 0x1886d0, every level; state byte +4): their peak
                    static int slot_peak = 0, n = 0, peak = 0;
                    int in_use = 0;
                    for (std::uint32_t i = 0; i < 52; ++i) in_use += *static_cast<const std::uint8_t*>(ee_ram_ptr_read(0x1886d4u + i * 0x70u)) != 0;
                    slot_peak = std::max(slot_peak, in_use);
                    for (int i = 0; i < frames * 2; ++i) peak = std::max(peak, std::abs(static_cast<int>(out.pcm[i])));
                    if (++n == 600) {
                        std::fprintf(stderr, "[pcm] vsync %llu: peak %d, sounds %d, slots peak %d\n", static_cast<unsigned long long>(rc::kernel_vsyncs()),
                                     peak, rac2::snd989_iop_active_sounds(), slot_peak);
                        slot_peak = 0;
                        n = peak = 0;
                    }
                });
            }
            rac2::snd989_set_unheard(true);  // (the game's IOP mixes only for a sink: the mirror's is what is heard)
            return true;
        }();
        (void)set;
        rac2::snd989_iop_vsync();
    }
    static const bool speed = std::getenv("RAC2_SPEED") != nullptr;  // (testing) the game's vsyncs a second
    if (speed) {
        static auto t0 = std::chrono::steady_clock::now();
        static int n = 0;
        if (++n == 60) {
            const auto t1 = std::chrono::steady_clock::now();
            std::fprintf(stderr, "[speed] vsync %llu: %.1f vsync/s\n", static_cast<unsigned long long>(rc::kernel_vsyncs()),
                         60.0 / std::chrono::duration<double>(t1 - t0).count());
            t0 = t1;
            n = 0;
        }
    }
    if (behav_trace_active()) behav_trace_frame(rc::kernel_vsyncs());  // (the vsync's game frame and its sound commands done)
    return shown;
}

std::chrono::nanoseconds pace_spin_us() {
    static const long us = [] {
        const char* e = std::getenv("RAC2_PACE_SPIN_US");
        return e != nullptr && *e != 0 ? std::max(0L, std::atol(e)) : 500L;
    }();
    return std::chrono::microseconds(us);
}

GameThread::~GameThread() {
    stop_ = true;
    if (thread_.joinable()) thread_.join();
}

bool GameThread::start(const std::string& iso_path, std::string& error) {
    iso_ = std::make_unique<formats::Iso>();
    if (!iso_->open(iso_path)) {
        error = iso_->error();
        return false;
    }
    iso_path_ = iso_path;
    thread_ = std::thread([this] { run(); });
    // wait for the boot's answer
    for (;;) {
        {
            std::lock_guard<std::mutex> lock(boot_m_);
            if (boot_done_) {
                if (!boot_ok_) error = boot_error_;
                return boot_ok_;
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
}

bool GameThread::picture(std::vector<std::uint32_t>& rgba, int& w, int& h, std::uint64_t& serial) {
    std::lock_guard<std::mutex> lock(m_);
    if (serial_ == serial || pic_.empty()) return false;
    rgba = pic_;
    w = pw_;
    h = ph_;
    serial = serial_;
    return true;
}

std::uint64_t GameThread::wait_picture(std::uint64_t after, double timeout_ms) {
    std::unique_lock<std::mutex> lock(m_);
    pic_cv_.wait_for(lock, std::chrono::duration<double, std::milli>(timeout_ms), [&] { return shown_ > after; });
    return shown_;
}

void GameThread::set_pad(const rc::PadState& s, double read_at) {
    std::lock_guard<std::mutex> lock(m_);
    pad_ = s;
    pad_at_ = read_at;
}

// The n-th vsync publishes what the game sent in the vsync before it.
double GameThread::pad_of(std::uint64_t n) {
    std::lock_guard<std::mutex> lock(m_);
    const std::uint64_t begun = vsyncs() + 1;
    return n >= 2 && n - 2 < begun && begun - (n - 2) < pads_at_.size() ? pads_at_[(n - 2) % pads_at_.size()] : 0.0;
}

void GameThread::run() {
    prof::thread_name("game");
    rac::crash::thread_start();
#ifdef __APPLE__
    // the pacer's sleeps on time: at the default QoS macOS coalesces a thread's timers, and the vsyncs started up to 8 ms late
    pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
#endif
    {
        std::string err;
        rc::gpu_set_backend(backend_);
        const bool ok = game_boot(*iso_, iso_path_, err);
        std::lock_guard<std::mutex> lock(boot_m_);
        boot_ok_ = ok;
        boot_error_ = err;
        boot_done_ = true;
        if (!ok) return;
    }
    using clock = std::chrono::steady_clock;
    const auto period = std::chrono::nanoseconds(1000000000LL / 60);  // 1 / 60.0 s
    auto next = clock::now();
    const bool stats = std::getenv("RAC2_PACE_STATS") != nullptr;
    const auto spin = pace_spin_us();
    int st_n = 0, st_late = 0, st_resync = 0, st_ticks = 0, st_untimed = 0;
    auto st_t0 = next;
    std::vector<std::uint32_t> pic;
    int w = 0, h = 0;
    while (!stop_) {
        if ((paused_ || held_) && steps_ == 0) {  // (the debug tools, Pause on Focus Loss: held between two vsyncs)
            RAC_PROF_ZONE(kGamePacing);
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
            next = clock::now();
            continue;
        }
        if (steps_ > 0) steps_.fetch_sub(1);
        const auto start = clock::now();
        {
            std::lock_guard<std::mutex> lock(m_);
            rc::pad_set(0, pad_);
            pads_at_[vsyncs() % pads_at_.size()] = pad_at_;
        }
        bool running = true;
        // (the GPU GS: the vsync before drawn, its picture published - counted now, at this vsync's start on the clock)
        auto drawn = [](void* self) {
            auto* t = static_cast<GameThread*>(self);
            {
                std::lock_guard<std::mutex> lock(t->m_);
                ++t->shown_;
            }
            t->pic_cv_.notify_all();
        };
        const bool shown = game_vsync(pic, w, h, running, backend_ != nullptr ? +drawn : nullptr, this);
        vsyncs_.fetch_add(1, std::memory_order_relaxed);
        prof::vsync_mark();
        {
            std::lock_guard<std::mutex> lock(m_);
            if (shown) {
                pic_.swap(pic);
                pw_ = w;
                ph_ = h;
            } else {
                std::fill(pic_.begin(), pic_.end(), 0u);
            }
            ++serial_;
            if (backend_ == nullptr) ++shown_;  // (the software GS's picture: read at this vsync, there now)
        }
        if (backend_ == nullptr) pic_cv_.notify_all();
        if (!running) {
            std::fprintf(stderr, "rac2: the game exited\n");
            break;
        }
        // the next vsync's slot (rac1-native's HostPacer): slept to 0.5 ms before it, then yielded to it (a sleep alone
        // wakes late by up to a timer tick, more on Windows); late by more than half a vsync, the slots start again from
        // now - no catching up (a burst of fast vsyncs after a stall: the game's speed spikes), the game slows as the
        // console's does
        // (the debug tools' speed, times the player's Game Speed while the game is in play: the menus, the loads, the
        // movies and the cutscenes at full speed, on the display's refresh again)
        const float player = player_speed_.load();
        const float speed = speed_.load() * (player != 1.0f && game_speed_applies() ? player : 1.0f);
        pace_speed_.store(speed, std::memory_order_relaxed);
        next += speed == 1.0f ? period : std::chrono::duration_cast<clock::duration>(period / static_cast<double>(speed));
        auto now = clock::now();
        if (unpaced_) {  // (the debug tools: no pacing)
            next = now;
            continue;
        }
        if (stats && ++st_n == 600) {  // (RAC2_PACE_STATS=1) every 10 s
            const double s10 = std::chrono::duration<double>(now - st_t0).count();
            std::fprintf(stderr, "[pace] 600 vsyncs in %.3f s (%.2f a second): %d on the display's refresh (%d of them waited for it longer than 2 vsyncs), %d late, %d restarted\n",
                         s10, 600.0 / s10, st_ticks, st_untimed, st_late, st_resync);
            st_n = st_late = st_resync = st_ticks = st_untimed = 0;
            st_t0 = now;
        }
        if (ticking_.load() && speed == 1.0f) {  // the window's refresh paces the vsyncs (display_tick)
            RAC_PROF_ZONE(kGamePacing);
            std::unique_lock<std::mutex> lock(tick_m_);
            if (!tick_cv_.wait_for(lock, period * 2, [this] { return tick_ || !ticking_.load() || stop_.load(); })) {
                ticking_ = false;  // the window stopped presenting (a drag, a resize): the clock again, until its next tick
                ++st_untimed;
            }
            const bool tick = tick_;
            tick_ = false;
            lock.unlock();
            now = clock::now();
            if (tick) {
                // never faster than the game's 59.94 Hz (but for the display's 60.00): a tick held while the vsync ran
                // starts the next at once, and no tick starts one within 97 % of a vsync of this one's start - whatever
                // the window's frames do (a burst of them, a wrong refresh), the game is not sped up
                if (const auto soonest = start + period * 97 / 100; now < soonest) {
                    std::this_thread::sleep_until(soonest);
                    now = clock::now();
                }
                next = now;
                ++st_ticks;
                continue;
            }
            // no tick (display_untick, or none for 2 vsyncs): the clock's slot after the last vsync's start, as if it
            // had paced that one too (a vsync at once here ran ahead of the game's time at each change)
        }
        if (now > next) {
            ++st_late;
            if (now > next + period / 2) next = now, ++st_resync;
            continue;
        }
        RAC_PROF_ZONE(kGamePacing);
        if (next - now > spin * 2) std::this_thread::sleep_until(next - spin);
        while (clock::now() < next) std::this_thread::yield();
    }
    rc::gpu_stop();  // (the GS thread done before the backend goes)
    exited_ = true;
}

}  // namespace rac2::host
