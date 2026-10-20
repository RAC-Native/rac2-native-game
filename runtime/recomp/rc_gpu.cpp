// See rc_gpu.h.
#include <runtime/recomp/rc_gpu.h>
#include <runtime/recomp/rc_hw.h>
#include <runtime/recomp/rc_kernel.h>

#include <runtime/gs/gs_backend.h>
#include <runtime/gs/gs_emu.h>
#include <runtime/kernel/ee_memory.h>
#include <runtime/gs/gs_raster.h>
#include <runtime/vu/vu0.h>
#include <runtime/vu/vu1.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <string>

namespace rac2::rc {

namespace {

uint64_t g_prims = 0;
gs::Backend* g_backend = nullptr;
// (testing, RAC2_GPU_STATS) per frame: the primitives by frame buffer and source
struct Stat {
    uint64_t n = 0, vu = 0, tex = 0;
};
std::map<uint32_t, Stat> g_stats;
const bool g_stats_on = std::getenv("RAC2_GPU_STATS") != nullptr;
// VIF1: a chain's tag with CHCR.TTE hands its upper 8 bytes (two VIF codes) before its data; gs_emu reads them as one stream
uint8_t g_tag[16];
bool g_tag_pending = false;
std::vector<uint8_t> g_buf;

void vif1_sink(const uint8_t* data, uint32_t qwc, bool tag) {
    gs::Gs& gs = gs::gs_global();
    if (gs::g_xfer_trace && !tag && qwc >= 64) {
        const uint8_t* ram = ee_detail::g_ram;
        std::fprintf(stderr, "[vif1] data ee %08llx qwc %u\n",
                     static_cast<unsigned long long>(data >= ram && data < ram + 0x2000000 ? data - ram : 0xffffffffull), qwc);
    }
    if (tag) {
        std::memset(g_tag, 0, 8);
        std::memcpy(g_tag + 8, data, 8);
        g_tag_pending = true;
        return;
    }
    if (g_tag_pending) {
        g_tag_pending = false;
        g_buf.assign(g_tag, g_tag + 16);
        if (qwc != 0) g_buf.insert(g_buf.end(), data, data + qwc * 16);
        gs.vif1_packet(g_buf.data(), static_cast<uint32_t>(g_buf.size()));
    } else if (qwc != 0) {
        gs.vif1_packet(data, qwc * 16);
    }
}

// VIF0: the same tag handling, the codes to VU0
uint8_t g_tag0[16];
bool g_tag0_pending = false;
std::vector<uint8_t> g_buf0;
void vif0_sink(const uint8_t* data, uint32_t qwc, bool tag) {
    if (tag) {
        std::memset(g_tag0, 0, 8);
        std::memcpy(g_tag0 + 8, data, 8);
        g_tag0_pending = true;
        return;
    }
    if (g_tag0_pending) {
        g_tag0_pending = false;
        g_buf0.assign(g_tag0 + 8, g_tag0 + 16);
        if (qwc != 0) g_buf0.insert(g_buf0.end(), data, data + qwc * 16);
        vu0::vif0_packet(g_buf0.data(), static_cast<uint32_t>(g_buf0.size()));
    } else if (qwc != 0) {
        vu0::vif0_packet(data, qwc * 16);
    }
}

void gif_sink(const uint8_t* data, uint32_t qwc, bool tag) {
    if (!tag && qwc != 0) gs::gs_global().gif(data, qwc);
}

}  // namespace

// RAC2_PRIM_DUMP=<vsync>[:<last>:<step>]: the vsyncs whose primitives are printed (testing)
static bool prim_dump_at(uint64_t vs) {
    static long a = -1, b = -1, step = 1;
    static bool parsed = false;
    if (!parsed) {
        parsed = true;
        if (const char* e = std::getenv("RAC2_PRIM_DUMP")) {
            if (std::sscanf(e, "%ld:%ld:%ld", &a, &b, &step) < 3) b = a, step = 1;
            step = std::max(1L, step);
        }
    }
    return a >= 0 && vs >= static_cast<uint64_t>(a) && vs <= static_cast<uint64_t>(b) && (vs - a) % step == 0;
}
static bool prim_dump_now() { return prim_dump_at(kernel_vsyncs()); }

// RAC2_DUAL=<vsync> (testing, with a GPU backend): from 4 vsyncs before, a copy of the GS replica is fed the same GIF
// data and drawn by the software raster; at <vsync> both pictures are written (dual_gpu_N.ppm, dual_soft_N.ppm)
std::unique_ptr<gs::Gs> g_dual;
// (RAC2_DUAL=<first>:<last>:<step>: every step-th vsync, step >= 8)
long g_dual_vs = -1, g_dual_last = -1, g_dual_step = 0;
const bool g_dual_parsed = [] {
    if (const char* e = std::getenv("RAC2_DUAL")) {
        if (std::sscanf(e, "%ld:%ld:%ld", &g_dual_vs, &g_dual_last, &g_dual_step) < 3) g_dual_last = g_dual_vs, g_dual_step = 8;
        g_dual_step = std::max(8L, g_dual_step);
    }
    return true;
}();

void write_ppm(const std::string& path, const std::vector<uint32_t>& rgba, int w, int h) {
    if (FILE* f = std::fopen(path.c_str(), "wb")) {
        std::fprintf(f, "P6\n%d %d\n255\n", w, h);
        for (uint32_t px : rgba) {
            const unsigned char rgb[3] = {static_cast<unsigned char>(px), static_cast<unsigned char>(px >> 8), static_cast<unsigned char>(px >> 16)};
            std::fwrite(rgb, 1, 3, f);
        }
        std::fclose(f);
    }
}

void dual_vsync(gs::Gs& gs, const gs::Pcrtc& c) {
    if (g_backend == nullptr || g_dual_vs < 0) return;
    const uint64_t vs = kernel_vsyncs();
    if (vs + 4 == static_cast<uint64_t>(g_dual_vs)) {
        g_backend->sync_all(gs);
        g_dual = std::make_unique<gs::Gs>(gs);
        g_dual->set_mirror(nullptr);
        g_dual->drop_snapshots();
        gs::Gs* d = g_dual.get();
        g_dual->set_primitive_sink([d](const gs::Primitive& p) { gs::raster(*d, p); });
        gs.set_mirror(d);
        std::fprintf(stderr, "[dual] vsync %llu: the software copy starts\n", static_cast<unsigned long long>(vs));
    } else if (g_dual != nullptr && vs == static_cast<uint64_t>(g_dual_vs)) {
        gs.set_mirror(nullptr);
        g_backend->sync_all(gs);
        std::vector<uint32_t> rgba;
        int w = 0, h = 0;
        if (gs::read_display(gs, c, rgba, w, h)) write_ppm("dual_gpu_" + std::to_string(vs) + ".ppm", rgba, w, h);
        if (gs::read_display(*g_dual, c, rgba, w, h)) write_ppm("dual_soft_" + std::to_string(vs) + ".ppm", rgba, w, h);
        if (const char* e = std::getenv("RAC2_DUAL_ALPHA")) {  // (testing) <fbp block>,<fbw>,<w>,<h>: the frame's alpha, both
            unsigned fbp = 0, fbw = 0, aw = 0, ah = 0;
            if (std::sscanf(e, "%x,%u,%u,%u", &fbp, &fbw, &aw, &ah) == 4) {
                gs::Gs* both[2] = {&gs, g_dual.get()};
                for (int k = 0; k < 2; ++k) {
                    std::vector<uint32_t> a(static_cast<size_t>(aw) * ah);
                    for (unsigned y = 0; y < ah; ++y)
                        for (unsigned x = 0; x < aw; ++x) {
                            const uint32_t v = std::min(255u, (both[k]->read_pixel(0, fbp, fbw, x, y) >> 24) * 2);
                            a[static_cast<size_t>(y) * aw + x] = v | v << 8 | v << 16;
                        }
                    write_ppm(std::string(k == 0 ? "dual_gpu_alpha_" : "dual_soft_alpha_") + std::to_string(vs) + ".ppm", a, static_cast<int>(aw), static_cast<int>(ah));
                }
            }
        }
        std::fprintf(stderr, "[dual] vsync %llu: pictures written (%dx%d)\n", static_cast<unsigned long long>(vs), w, h);
        g_dual.reset();
        if (g_dual_vs + g_dual_step <= g_dual_last) g_dual_vs += g_dual_step;
    }
}

void gpu_install() {
    vu1::g_interpreter_fallback = true;  // (the generated ports, tools/codegen/gen_vu1.py; other code on the VU interpreter)
    gs::Gs& gs = gs::gs_global();
    gs.set_primitive_sink([&gs](const gs::Primitive& p) {
        ++g_prims;
        if (g_stats_on) {
            Stat& st = g_stats[static_cast<uint32_t>(p.st.frame & 0x3fffffffu)];
            ++st.n;
            st.vu += p.vu;
            st.tex += p.tex != nullptr;
        }
        if (prim_dump_now()) {  // (testing) one vsync's primitives
            std::fprintf(stderr, "[prim] vs %llu type", (unsigned long long)kernel_vsyncs());
            std::fprintf(stderr, " %d prim %llx tex1 %llx fogcol %llx frame %llx tex0 %llx alpha %llx test %llx vu %d zbuf %llx", p.type,
                         (unsigned long long)p.st.prim, (unsigned long long)p.st.tex1, (unsigned long long)p.st.fogcol,
                         (unsigned long long)p.st.frame, p.tex ? (unsigned long long)p.st.tex0 : 0ull,
                         (unsigned long long)p.st.alpha, (unsigned long long)p.st.test, p.vu ? 1 : 0, (unsigned long long)p.st.zbuf);
            if (p.vu) std::fprintf(stderr, " mp %x", vu1::g_last_start);
            if (p.vu && p.type == 3 && p.v.size() == 3) {  // (testing, RAC2_VU1_BADCAP: a triangle with an edge across more than 2500 pixels)
                static int saved = 0;
                float e = 0;
                for (int i = 0; i < 3; ++i) e = std::max(e, std::abs(p.v[i].x - p.v[(i + 1) % 3].x) + std::abs(p.v[i].y - p.v[(i + 1) % 3].y));
                char path[64];
                std::snprintf(path, sizeof path, "badcap_%d.bin", saved);
                if (e > 2500 && saved < 8 && vu1::badcap_save(path)) {
                    ++saved;
                    std::fprintf(stderr, " [badcap %s]", path);
                }
            }
            for (const gs::Vertex& v : p.v)
                std::fprintf(stderr, " (%.0f,%.0f z %x rgba %02x%02x%02x%02x f %d uv %.0f,%.0f st %.2f,%.2f q %.3g)", v.x, v.y, v.z, v.r, v.g, v.b, v.a, v.fog, v.u, v.v, v.s, v.t, v.q);
            std::fprintf(stderr, "\n");
        }
        if (g_backend != nullptr) g_backend->draw(gs, p);
        else gs::raster(gs, p);
    });
    if (g_backend != nullptr) {
        gs::set_store_image_hook([](uint32_t bp, uint32_t bw, uint32_t psm) { g_backend->store(gs::gs_global(), bp, bw, psm); });
        gs::set_upload_hook([](uint32_t bp, uint32_t bw, uint32_t psm, uint32_t x, uint32_t y, uint32_t w, uint32_t h) {
            g_backend->upload(gs::gs_global(), bp, bw, psm, x, y, w, h);
        });
    }
    HwGsLink link;
    link.finish_count = [] { return gs::gs_global().finish_count(); };
    link.read_pending = [] { return gs::gs_global().image_read_pending(); };
    link.read = [](uint8_t* dst, uint32_t qwc) { return gs::gs_global().read_image(dst, qwc); };
    hw_set_gs_link(link);
    hw_set_dma_sink(0, vif0_sink);
    hw_set_dma_sink(1, vif1_sink);
    hw_set_dma_sink(2, gif_sink);
}

uint64_t gpu_primitives() { return g_prims; }

void gpu_set_backend(gs::Backend* backend) { g_backend = backend; }

bool gpu_vsync(std::vector<uint32_t>& rgba, int& w, int& h) {
    gs::Pcrtc c;
    c.pmode = hw_gs_priv(0x00);
    c.smode2 = hw_gs_priv(0x20);
    c.dispfb1 = hw_gs_priv(0x70);
    c.display1 = hw_gs_priv(0x80);
    c.dispfb2 = hw_gs_priv(0x90);
    c.display2 = hw_gs_priv(0xa0);
    c.bgcolor = hw_gs_priv(0xe0);
    bool on = false;
    if (g_backend != nullptr) g_backend->vsync(gs::gs_global(), c);
    else on = gs::read_display(gs::gs_global(), c, rgba, w, h);
    dual_vsync(gs::gs_global(), c);
    gs::g_xfer_trace = prim_dump_at(kernel_vsyncs() + 1);
    static const char* dir = std::getenv("RAC2_DUMP_FRAMES");
    static const int every = std::getenv("RAC2_DUMP_EVERY") != nullptr ? std::max(1, std::atoi(std::getenv("RAC2_DUMP_EVERY"))) : 60;
    const uint64_t vs = kernel_vsyncs();
    if (g_stats_on && vs % 60 == 0) {
        std::fprintf(stderr, "[gpu] vsync %llu:", static_cast<unsigned long long>(vs));
        for (const auto& [frame, st] : g_stats)
            std::fprintf(stderr, " frame %08x: %llu (vu %llu, tex %llu)", frame, (unsigned long long)st.n, (unsigned long long)st.vu, (unsigned long long)st.tex);
        std::fprintf(stderr, "\n");
    }
    g_stats.clear();
    if (dir != nullptr && vs % static_cast<uint64_t>(every) == 0) {
        if (g_backend != nullptr) {  // (the GPU's frames read back into the local memory first)
            g_backend->sync_all(gs::gs_global());
            on = gs::read_display(gs::gs_global(), c, rgba, w, h);
        }
        std::fprintf(stderr, "[gpu] vsync %llu: %llu primitives; pmode %llx smode2 %llx dispfb1 %llx display1 %llx dispfb2 %llx display2 %llx\n",
                     static_cast<unsigned long long>(vs), static_cast<unsigned long long>(g_prims), (unsigned long long)c.pmode,
                     (unsigned long long)c.smode2, (unsigned long long)c.dispfb1, (unsigned long long)c.display1, (unsigned long long)c.dispfb2,
                     (unsigned long long)c.display2);
        if (on) {
            const std::string path = std::string(dir) + "/frame_" + std::to_string(vs) + ".ppm";
            if (FILE* f = std::fopen(path.c_str(), "wb")) {
                std::fprintf(f, "P6\n%d %d\n255\n", w, h);
                for (uint32_t px : rgba) {
                    const unsigned char rgb[3] = {static_cast<unsigned char>(px), static_cast<unsigned char>(px >> 8), static_cast<unsigned char>(px >> 16)};
                    std::fwrite(rgb, 1, 3, f);
                }
                std::fclose(f);
            }
        }
    }
    return on;
}

}  // namespace rac2::rc
