// rac2-boot: the recompiled game headless (ADR 1). It loads the boot ELF from the player's ISO into EE RAM as the
// PS2's loader does (its PT_LOAD segments), registers the generated code, and runs the EE kernel for N vsyncs.
//
// usage: rac2-boot <iso> [--frames N] [--trace-syscalls] [--trace-iop]
//
// The movies are skipped (as by START), so that the tests' pad scripts keep their timing; RAC2_MOVIES=1 plays them.
#include "host/game.h"
#include "game/hero/weapon_step.h"
#include "host/controls_menu.h"
#include "host/exit_menu.h"
#include "host/graphics_menu.h"
#include "native/world_adapter.h"
#include <runtime/recomp/rc_menu_screen.h>
#include <runtime/recomp/rc_font.h>
#include <runtime/recomp/rc_icons.h>
#include "host/progress.h"
#include "game/hero/fireboots.h"
#include "game/hero/laser_mines.h"
#ifdef RAC2_DEVTOOLS
#include "_devtools/dev_game.h"
#endif

#include <formats/iso9660.h>
#include <runtime/kernel/languages.h>
#include <runtime/recomp/rc_game.h>
#include <runtime/recomp/rc_gpu.h>
#include <runtime/recomp/rc_iop.h>
#if RAC2_HAVE_GPU_GS
#include "render/gs_renderer.h"
#include "rac_game/prof.h"
#include <runtime/mrp/tfrag_mrp.h>
#include <runtime/mrp/moby_mrp.h>
#endif
#include <rac/crash/crash.h>
#include <rac/ps2/movie_hw.h>
#include <runtime/kernel/ee_memory.h>
#include <runtime/recomp/rc_kernel.h>
#include <runtime/vu/vu0.h>
#include <runtime/vu/vu1.h>
#include <runtime/vu/vu_prof.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <thread>
#include <cstdlib>
#include <cstring>
#if !defined(_WIN32)
#include <dlfcn.h>  // (NVML for RAC2_HWMON_LOG; not on Windows)
#endif
#include <string>
#include <vector>

int main(int argc, char** argv) {
    rac::crash::Options crash;  // (a crash: the report alone, engine docs/crash-reports.md)
    crash.title = "rac2-boot";
    crash.version = "(test program)";
    crash.message = false;
    if (rac::crash::start(crash)) return 0;
    if (const char* r = std::getenv("RAC2_VU1_REPLAY")) return rac2::vu1::replay(r);  // (testing)
    if (const char* r = std::getenv("RAC2_VU0_REPLAY")) return rac2::vu0::replay_releases(r);  // (testing)
    if (argc < 2) {
        std::fprintf(stderr, "usage: rac2-boot <iso> [--frames N] [--trace-syscalls] [--trace-iop]\n");
        return 2;
    }
    rac2::movie_hw_enable(std::getenv("RAC2_MOVIES") != nullptr);
    if (const char* a = std::getenv("RAC2_ASPECT")) rac2::rc::set_view_aspect(static_cast<float>(std::atof(a)));  // (the window's setting)
    if (const char* v = std::getenv("RAC2_VENDOR_BUY_ALL")) rac2::rc::set_vendor_buy_all(v[0] == '1');
    if (const char* v = std::getenv("RAC2_QUICK_RINGS")) rac2::rc::set_quick_rings(v[0] == '3');
    if (const char* v = std::getenv("RAC2_QUICK_TAP")) rac2::game::quick_tap_set(std::atoi(v));  // (2, 3)
    if (const char* v = std::getenv("RAC2_FIREBOOTS")) rac2::game::fireboots_set(v[0] == '1');
    if (const char* v = std::getenv("RAC2_LASER_MINES")) rac2::game::laser_mines_set(v[0] == '1');
    if (const char* v = std::getenv("RAC2_FAST_FADES")) rac2::rc::set_fast_fades(v[0] == '1');
    if (const char* v = std::getenv("RAC2_SKIP_CUTSCENES")) rac2::rc::set_skip_scenes(v[0] == '1');
    if (const char* v = std::getenv("RAC2_SKIP_INTRO")) rac2::rc::set_skip_intro(v[0] == '1');
    if (const char* v = std::getenv("RAC2_FOV")) rac2::rc::set_view_fov(static_cast<float>(std::atof(v)) / 100.0f);  // (percent)
    if (const char* h = std::getenv("RAC2_HUD")) {  // (the window's HUD setting: 0 4:3, 1 16:9, 2 21:9, 3 the picture's width, 4 32:9)
        const int i = std::atoi(h);
        rac2::rc::set_hud_aspect(i == 1 ? 16.0f / 9.0f : i == 2 ? 64.0f / 27.0f : i == 3 ? 1.0e6f : i == 4 ? 32.0f / 9.0f : 0.0f);
    }
    int frames = 60;
    for (int i = 2; i < argc; ++i) {
        if (std::strcmp(argv[i], "--frames") == 0 && i + 1 < argc) frames = std::atoi(argv[++i]);
        else if (std::strcmp(argv[i], "--trace-syscalls") == 0) rac2::rc::kernel_trace(true);
        else if (std::strcmp(argv[i], "--trace-iop") == 0) rac2::rc::iop_trace(true);
    }
    rac2::formats::Iso iso;
    if (!iso.open(argv[1])) {
        std::fprintf(stderr, "rac2-boot: %s\n", iso.error().c_str());
        return 1;
    }
    std::string error;
#if RAC2_HAVE_GPU_GS
    // RAC2_GPU_GS=1: the GS drawn by the GPU (as in the window), without one, on the window's API (Metal on macOS, else
    // Vulkan); =metal / =vulkan / =d3d12: on that one (if the build has it)
    std::unique_ptr<rac2::render::GsRenderer> gpu_gs;
    const char* gpu_e = std::getenv("RAC2_GPU_GS");
    const bool gpu_metal = gpu_e != nullptr && std::strcmp(gpu_e, "metal") == 0;
    const bool gpu_vulkan = gpu_e != nullptr && std::strcmp(gpu_e, "vulkan") == 0;
    const bool gpu_d3d12 = gpu_e != nullptr && std::strcmp(gpu_e, "d3d12") == 0;
    if (gpu_e != nullptr && (std::atoi(gpu_e) != 0 || gpu_metal || gpu_vulkan || gpu_d3d12)) {
        const rac2::render::Api api = gpu_metal    ? rac2::render::Api::Metal
                                      : gpu_vulkan ? rac2::render::Api::Vulkan
                                      : gpu_d3d12  ? rac2::render::Api::D3D12
                                                   : rac2::render::default_api();
        gpu_gs = rac2::render::create_headless_gs(api, error);
        if (gpu_gs == nullptr) {
            std::fprintf(stderr, "rac2-boot: the GPU GS: %s\n", error.c_str());
            return 1;
        }
        if (const char* sc = std::getenv("RAC2_SCALE")) gpu_gs->set_scale(std::atoi(sc));  // (the window's resolution setting)
        rac2::rc::gpu_set_backend(gpu_gs.get());
        std::fprintf(stderr, "rac2-boot: the GS on the GPU (headless)\n");
    }
#endif
    if (const char* p = std::getenv("RAC2_PROGRESS")) rac2::host::progress_enable(p);  // (testing: only when set)
#ifdef RAC2_DEVTOOLS
    if (std::getenv("RAC2_DEVTOOLS_SCRIPT") != nullptr) rac2::devtools::game_tools_install();  // (testing: the debug tools' actions)
#endif
    // (testing) RAC2_GRAPHICS_PAGE=1: Options > Graphics in the pause menu, on settings of this run's own (not saved)
    rac2::host::Settings graphics_settings;
    if (const char* h = std::getenv("RAC2_HUD")) graphics_settings.hud = rac2::host::Settings::hud_number(std::atoi(h));
    if (const char* h = std::getenv("RAC2_HD_MENUS")) graphics_settings.hd_menus = std::atoi(h) != 0;
    rac2::rc::MenuPicture menu_picture;
    int menu_w = 1280, menu_h = 720;
    if (const char* size = std::getenv("RAC2_MRP_OUTPUT")) std::sscanf(size, "%dx%d", &menu_w, &menu_h);
    if (const char* h = std::getenv("RAC2_HD_FONTS")) graphics_settings.hd_fonts = std::atoi(h) != 0;
    if (const char* h = std::getenv("RAC2_HD_ICONS")) graphics_settings.hd_icons = std::atoi(h) != 0;
    rac2::rc::set_hd_fonts(graphics_settings.hd_fonts);
    rac2::rc::set_hd_icons(graphics_settings.hd_icons);
    rac2::rc::font_output_height(menu_h);
    const char* menu_dir = std::getenv("RAC2_DUMP_MENU");
    const int menu_from = std::getenv("RAC2_DUMP_FROM") ? std::atoi(std::getenv("RAC2_DUMP_FROM")) : 0;
    const int menu_every = std::getenv("RAC2_DUMP_EVERY") ? std::max(1, std::atoi(std::getenv("RAC2_DUMP_EVERY"))) : 60;
    rac2::host::GraphicsMenu graphics_menu(graphics_settings);
    rac2::host::ExitMenu exit_menu;
    const auto enabled = [](const char* key) { const char* e = std::getenv(key); return e && std::atoi(e) != 0; };
    const bool enhanced = enabled("RAC2_GRAPHICS_ENHANCED");
    rac2::native::materials_set(enhanced && enabled("RAC2_SURFACE_DETAIL"), enhanced && enabled("RAC2_PLACED_LIGHTS"));
    const bool graphics_page = std::getenv("RAC2_GRAPHICS_PAGE") != nullptr;
    // (and Options > PC Controls: its file RAC2_CONTROLS_FILE, else the player's; no devices: a rebinding times out)
    std::unique_ptr<rac2::host::ControlsMenu> controls_menu;
    if (graphics_page) {
        controls_menu = std::make_unique<rac2::host::ControlsMenu>();
        graphics_menu.attach({controls_menu->page()}, exit_menu.page());
    }
    if (!rac2::host::game_boot(iso, argv[1], error)) {
        std::fprintf(stderr, "rac2-boot: %s\n", error.c_str());
        return 1;
    }
    std::vector<uint32_t> picture;
    int pw = 0, ph = 0;
    rac::prof::thread_name("game (rac2-boot)");  // (RAC2_PROFILER_*: a host frame is a vsync here)
    // (testing) RAC2_BOOT_PACE=<vsync>: from that vsync on (1: all), each vsync paced to 1/59.94 s as the window's game thread paces it (GameThread::run: the next slot
    // slept to; a vsync more than half a slot late starts the slots again from now) -- what a player at 60 gets, not the uncapped rate.
    // The frames a second the profiler prints are then at most 59.94; a vsync over its slot shows as a longer host frame.
    using pace_clock = std::chrono::steady_clock;
    const int pace_from = std::getenv("RAC2_BOOT_PACE") != nullptr ? std::atoi(std::getenv("RAC2_BOOT_PACE")) : 0;
    const bool pace = pace_from > 0;
    const auto period = std::chrono::duration_cast<pace_clock::duration>(std::chrono::duration<double>(1001.0 / 60000.0));
    auto next = pace_clock::now();
    uint64_t pace_late = 0, pace_resync = 0;
    const auto pace_spin = rac2::host::pace_spin_us();
    uint64_t pace_over[4] = {}, pace_past[3] = {};
    // (testing) RAC2_HWMON_LOG=<file>: ten times a second the GPU's clock and the APU's power (the amdgpu hwmon's freq1_input, power1_average)
    // and the device's VRAM and GTT in use, with the vsync, from a thread of its own -- a slow frame at a low clock is the power limit, at the full clock the content
    std::atomic<bool> hwmon_stop{false};
    std::thread hwmon_thread;
    if (const char* hw = std::getenv("RAC2_HWMON_LOG"); hw != nullptr && *hw != 0) {
        std::string freq, power;
        std::error_code ec;
        for (const auto& card : std::filesystem::directory_iterator("/sys/class/drm", ec)) {
            const std::filesystem::path h = card.path() / "device" / "hwmon";
            if (!std::filesystem::is_directory(h, ec) || card.path().filename().string().find('-') != std::string::npos) continue;
            for (const auto& m : std::filesystem::directory_iterator(h, ec))
                if (std::filesystem::exists(m.path() / "freq1_input", ec)) freq = (m.path() / "freq1_input").string(), power = (m.path() / "power1_average").string();
            if (!freq.empty()) break;
        }
        hwmon_thread = std::thread([path = std::string(hw), freq, power, dev = freq.empty() ? std::string() : std::filesystem::path(freq).parent_path().parent_path().parent_path().string(), &hwmon_stop] {
            std::FILE* out = std::fopen(path.c_str(), "w");
            if (out == nullptr) return;
            // (the NVIDIA GPU, through NVML when its library is there: the GS's device is the discrete GPU when there is one -- the amdgpu
            // columns are then the APU's integrated GPU and package; nv_*: the graphics clock, the board's power, its memory in use,
            // the busy share and the performance state, P0 the fastest)
            struct NvMem { unsigned long long total, free, used; };
            struct NvUtil { unsigned gpu, memory; };
            using NvInit = int (*)();
            using NvHandle = int (*)(unsigned, void**);
            using NvClock = int (*)(void*, int, unsigned*);
            using NvPower = int (*)(void*, unsigned*);
            using NvMemInfo = int (*)(void*, NvMem*);
            using NvUtilFn = int (*)(void*, NvUtil*);
            using NvPstate = int (*)(void*, int*);
            void* nv = nullptr;
            NvClock nv_clock = nullptr;
            NvPower nv_power = nullptr;
            NvMemInfo nv_mem = nullptr;
            NvUtilFn nv_util = nullptr;
            NvPstate nv_pstate = nullptr;
#if !defined(_WIN32)  // (Linux: the NVIDIA columns through NVML; Windows: left empty)
            if (void* lib = dlopen("libnvidia-ml.so.1", RTLD_NOW | RTLD_LOCAL); lib != nullptr) {
                auto init = reinterpret_cast<NvInit>(dlsym(lib, "nvmlInit_v2"));
                auto handle = reinterpret_cast<NvHandle>(dlsym(lib, "nvmlDeviceGetHandleByIndex_v2"));
                if (init != nullptr && handle != nullptr && init() == 0 && handle(0, &nv) == 0) {
                    nv_clock = reinterpret_cast<NvClock>(dlsym(lib, "nvmlDeviceGetClockInfo"));
                    nv_power = reinterpret_cast<NvPower>(dlsym(lib, "nvmlDeviceGetPowerUsage"));
                    nv_mem = reinterpret_cast<NvMemInfo>(dlsym(lib, "nvmlDeviceGetMemoryInfo"));
                    nv_util = reinterpret_cast<NvUtilFn>(dlsym(lib, "nvmlDeviceGetUtilizationRates"));
                    nv_pstate = reinterpret_cast<NvPstate>(dlsym(lib, "nvmlDeviceGetPerformanceState"));
                } else {
                    nv = nullptr;
                }
            }
#endif
            std::fprintf(out, "seconds,vsync,sclk_mhz,power_w,vram_mb,gtt_mb,nv_mhz,nv_w,nv_mem_mb,nv_util,nv_pstate\n");
            auto read = [](const std::string& f) -> double {
                std::FILE* in = f.empty() ? nullptr : std::fopen(f.c_str(), "r");
                if (in == nullptr) return -1;
                double v = -1;
                if (std::fscanf(in, "%lf", &v) != 1) v = -1;
                std::fclose(in);
                return v;
            };
            const auto t0 = std::chrono::steady_clock::now();
            while (!hwmon_stop.load()) {
                const double sec = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
                std::fprintf(out, "%.2f,%llu,%.0f,%.1f,%.0f,%.0f", sec, static_cast<unsigned long long>(rac2::rc::kernel_vsyncs()), read(freq) / 1e6, read(power) / 1e6,
                             read(dev + "/mem_info_vram_used") / 1048576.0, read(dev + "/mem_info_gtt_used") / 1048576.0);
                unsigned mhz = 0, mw = 0;
                NvMem mem{};
                NvUtil util{};
                int ps = -1;
                if (nv != nullptr) {
                    if (nv_clock != nullptr) nv_clock(nv, 0, &mhz);  // (NVML_CLOCK_GRAPHICS)
                    if (nv_power != nullptr) nv_power(nv, &mw);
                    if (nv_mem != nullptr) nv_mem(nv, &mem);
                    if (nv_util != nullptr) nv_util(nv, &util);
                    if (nv_pstate != nullptr) nv_pstate(nv, &ps);
                }
                std::fprintf(out, ",%u,%.1f,%.0f,%u,%d\n", mhz, mw / 1000.0, static_cast<double>(mem.used) / 1048576.0, util.gpu, ps);
                std::fflush(out);
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
            }
            std::fclose(out);
        });
    }
    for (int f = 0; f < frames; ++f) {
        if (pace && f + 1 < pace_from) next = pace_clock::now();
        if (pace && f + 1 >= pace_from) {
            next += period;
            auto now = pace_clock::now();
            if (now > next) {
                ++pace_late;
                if (now > next + period / 2) next = now, ++pace_resync;
            } else {
                if (next - now > pace_spin * 2) {
                    std::this_thread::sleep_until(next - pace_spin);
                    // (the sleep's overshoot past its target: 0.5, 1, 2, 4 ms and more)
                    const auto over = pace_clock::now() - (next - pace_spin);
                    for (int b = 0; b < 4 && over > std::chrono::microseconds(500 << b); ++b) ++pace_over[b];
                }
                while (pace_clock::now() < next) std::this_thread::yield();
                // (the yield past the slot: 0.5, 1, 2 ms and more)
                const auto past = pace_clock::now() - next;
                for (int b = 0; b < 3 && past > std::chrono::microseconds(500 << b); ++b) ++pace_past[b];
            }
        }
        rac::prof::frame_mark();
        bool running = true;
        rac2::host::game_vsync(picture, pw, ph, running);
        if (menu_dir && menu_w > 0 && menu_w <= 16384 && menu_h > 0 && menu_h <= 8192) {
            const auto* rgba = menu_picture.get(menu_w, menu_h, float(menu_w) / menu_h);
            if (rgba && f+1 >= menu_from && (f+1) % menu_every == 0) {
                const auto file = std::string(menu_dir) + "/menu_" + std::to_string(f+1) + ".ppm";
                if (auto* fp = std::fopen(file.c_str(), "wb")) {
                    std::fprintf(fp, "P6\n%d %d\n255\n", menu_w, menu_h);
                    std::vector<uint8_t> rgb(menu_w * 3);
                    for (int j = 0; j < menu_h; ++j) {
                        for (int i = 0; i < menu_w; ++i)
                            for (int c = 0; c < 3; ++c) rgb[i*3+c] = uint8_t(rgba[j*menu_w+i] >> (8*c));
                        std::fwrite(rgb.data(), 1, rgb.size(), fp);
                    }
                    std::fclose(fp);
                }
            }
        }
        static const bool speed_log = std::getenv("RAC2_SPEED_LOG") != nullptr;  // (testing) where Game Speed would apply
        if (speed_log) rac2::host::game_speed_applies();
        if (controls_menu) controls_menu->frame(rac2::host::controls::HostState{}, 1000.0 / 60.0, rac2::host::controls::PadStyle::kPlayStation);
        {  // (testing) RAC2_VOICE_CHANGE=<vsync>:<code>: the voice changed there, as the Language page would (docs/languages.md)
            static const std::string vc = std::getenv("RAC2_VOICE_CHANGE") != nullptr ? std::getenv("RAC2_VOICE_CHANGE") : "";
            const size_t colon = vc.find(':');
            if (colon != std::string::npos && std::atoi(vc.c_str()) == f + 1) {
                rac2::languages_set(rac2::text_language(), rac2::language_from_code(vc.substr(colon + 1)));
                std::fprintf(stderr, "rac2-boot: vsync %d: voice %s\n", f + 1, vc.substr(colon + 1).c_str());
            }
        }
        if (graphics_page && graphics_menu.sync({"Display 1", "Display 2"})) {
            std::fprintf(stderr, "rac2-boot: vsync %d: Graphics: render %d, aspect %d, fit %d, hud %d, vsync %d, cap %d, text %s, voice %s\n", f + 1,
                         graphics_settings.render_scale, graphics_settings.aspect, graphics_settings.fit, graphics_settings.hud,
                         graphics_settings.vsync, graphics_settings.fps_cap, rac2::language_code(graphics_settings.text_language_value()),
                         rac2::language_code(graphics_settings.voice_language_value()));
            rac2::languages_set(graphics_settings.text_language_value(), graphics_settings.voice_language_value());
            rac2::native::world_draw_set(graphics_settings.world_renderer != 0);
            const bool on = graphics_settings.materials_available(0);
            rac2::native::materials_set(on && graphics_settings.surface_detail, on && graphics_settings.placed_lights);
        }
        if (exit_menu.chosen()) {
            std::fprintf(stderr, "rac2-boot: vsync %d: Exit to Desktop chosen\n", f + 1);
            break;
        }
        rac::prof::vsync_mark();
        // (testing) RAC2_RAM_DUMP=<vsync>[,<vsync>...]: the EE's 32 MB written to ram_<vsync>.bin
        static const std::string ram_dump = std::getenv("RAC2_RAM_DUMP") != nullptr ? "," + std::string(std::getenv("RAC2_RAM_DUMP")) + "," : "";
        if (!ram_dump.empty() && ram_dump.find("," + std::to_string(f + 1) + ",") != std::string::npos) {
            if (FILE* out = std::fopen(("ram_" + std::to_string(f + 1) + ".bin").c_str(), "wb")) {
                std::fwrite(rac2::ee_detail::g_ram, 1, 0x2000000, out);
                std::fclose(out);
            }
        }
        // (testing) RAC2_GAME_WIDE=1: the game's own 16:9 option (Options > Display; its byte 0x1a7bb1) set, every vsync
        static const bool game_wide = std::getenv("RAC2_GAME_WIDE") != nullptr && std::atoi(std::getenv("RAC2_GAME_WIDE")) != 0;
        if (game_wide) rac2::ee_detail::g_ram[0x1a7bb1] = 1;
        // (testing) RAC2_ASPECT_AT=<vsync>:<aspect>: the setting changed there, as the window's menu changes it
        static const char* aspect_at = std::getenv("RAC2_ASPECT_AT");
        if (aspect_at != nullptr && std::atoi(aspect_at) == f + 1 && std::strchr(aspect_at, ':') != nullptr)
            rac2::rc::set_view_aspect(static_cast<float>(std::atof(std::strchr(aspect_at, ':') + 1)));
        static const bool chain = std::getenv("RAC2_VU0_CHAIN") != nullptr;  // testing: the VU0 state's hash chain, every 100 vsyncs
        if (chain && f % 100 == 99) std::printf("rac2-boot: vsync %d vu0 chain %016llx\n", f + 1, static_cast<unsigned long long>(rac2::vu0::chain_hash()));
        if (!running) {
            hwmon_stop.store(true);
            if (hwmon_thread.joinable()) hwmon_thread.join();
            if (pace) std::fprintf(stderr, "rac2-boot: paced to 59.94 Hz: %llu vsyncs late, %llu of them past half a slot (the slots started again); the sleep %lld us before the slot woke over 0.5 / 1 / 2 / 4 ms late %llu / %llu / %llu / %llu times, the yield left the slot over 0.5 / 1 / 2 ms late %llu / %llu / %llu times\n",
                                   static_cast<unsigned long long>(pace_late), static_cast<unsigned long long>(pace_resync),
                                   static_cast<long long>(pace_spin.count() / 1000), static_cast<unsigned long long>(pace_over[0]), static_cast<unsigned long long>(pace_over[1]),
                                   static_cast<unsigned long long>(pace_over[2]), static_cast<unsigned long long>(pace_over[3]),
                                   static_cast<unsigned long long>(pace_past[0]), static_cast<unsigned long long>(pace_past[1]), static_cast<unsigned long long>(pace_past[2]));
            std::printf("rac2-boot: the game exited at vsync %llu\n", static_cast<unsigned long long>(rac2::rc::kernel_vsyncs()));
            rac2::rc::gpu_stop();
            rac2::vu0::fallback_report();
            rac2::vu1::fallback_report();
            rac2::vu1::hand_verify_report();
            if (rac2::vuprof::enabled()) rac2::vuprof::report();
            rac::prof::shutdown();
            return 0;
        }
    }
    hwmon_stop.store(true);
    if (hwmon_thread.joinable()) hwmon_thread.join();
    if (pace) std::fprintf(stderr, "rac2-boot: paced to 59.94 Hz: %llu vsyncs late, %llu of them past half a slot (the slots started again); the sleep %lld us before the slot woke over 0.5 / 1 / 2 / 4 ms late %llu / %llu / %llu / %llu times, the yield left the slot over 0.5 / 1 / 2 ms late %llu / %llu / %llu times\n",
                           static_cast<unsigned long long>(pace_late), static_cast<unsigned long long>(pace_resync),
                                   static_cast<long long>(pace_spin.count() / 1000), static_cast<unsigned long long>(pace_over[0]), static_cast<unsigned long long>(pace_over[1]),
                                   static_cast<unsigned long long>(pace_over[2]), static_cast<unsigned long long>(pace_over[3]),
                                   static_cast<unsigned long long>(pace_past[0]), static_cast<unsigned long long>(pace_past[1]), static_cast<unsigned long long>(pace_past[2]));
    std::printf("rac2-boot: %d vsyncs\n", frames);
    rac2::rc::gpu_stop();  // (the GS thread done before the backend goes)
    rac2::mrp::tfrag_check_report();
    rac2::mrp::moby_check_report();
    rac::prof::shutdown();
    rac2::vu0::fallback_report();  // (RAC2_VU_FALLBACK=1: the VU programs that had no port)
    rac2::vu1::fallback_report();
    rac2::vu1::hand_verify_report();
    if (rac2::vuprof::enabled()) rac2::vuprof::report();  // (RAC2_VU_PROF=1)
    return 0;
}
