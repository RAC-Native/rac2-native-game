// See rc_gpu.h.
#include <runtime/recomp/rc_gpu.h>
#include <runtime/recomp/rc_hw.h>
#include <runtime/recomp/rc_kernel.h>

#include <runtime/gs/gs_emu.h>
#include <runtime/kernel/ee_memory.h>
#include <runtime/gs/gs_raster.h>
#include <runtime/vu/vu0.h>
#include <runtime/vu/vu1.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>

namespace rac2::rc {

namespace {

uint64_t g_prims = 0;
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

void gpu_install() {
    vu1::g_force_interpreter = true;  // (no ported VU1 programs: the uploaded code runs on the VU interpreter)
    gs::Gs& gs = gs::gs_global();
    gs.set_primitive_sink([&gs](const gs::Primitive& p) {
        ++g_prims;
        if (g_stats_on) {
            Stat& st = g_stats[static_cast<uint32_t>(p.st.frame & 0x3fffffffu)];
            ++st.n;
            st.vu += p.vu;
            st.tex += p.tex != nullptr;
        }
        static const long dump_vs = std::getenv("RAC2_PRIM_DUMP") != nullptr ? std::atol(std::getenv("RAC2_PRIM_DUMP")) : -1;
        if (dump_vs >= 0 && kernel_vsyncs() == static_cast<uint64_t>(dump_vs)) {  // (testing) one vsync's primitives
            std::fprintf(stderr, "[prim] type %d frame %llx tex0 %llx alpha %llx test %llx vu %d", p.type,
                         (unsigned long long)p.st.frame, p.tex ? (unsigned long long)p.st.tex0 : 0ull,
                         (unsigned long long)p.st.alpha, (unsigned long long)p.st.test, p.vu ? 1 : 0);
            for (const gs::Vertex& v : p.v)
                std::fprintf(stderr, " (%.0f,%.0f rgba %02x%02x%02x%02x uv %.0f,%.0f st %.2f,%.2f)", v.x, v.y, v.r, v.g, v.b, v.a, v.u, v.v, v.s, v.t);
            std::fprintf(stderr, "\n");
        }
        gs::raster(gs, p);
    });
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

bool gpu_vsync(std::vector<uint32_t>& rgba, int& w, int& h) {
    gs::Pcrtc c;
    c.pmode = hw_gs_priv(0x00);
    c.smode2 = hw_gs_priv(0x20);
    c.dispfb1 = hw_gs_priv(0x70);
    c.display1 = hw_gs_priv(0x80);
    c.dispfb2 = hw_gs_priv(0x90);
    c.display2 = hw_gs_priv(0xa0);
    c.bgcolor = hw_gs_priv(0xe0);
    const bool on = gs::read_display(gs::gs_global(), c, rgba, w, h);
    static const long xfer_vs = std::getenv("RAC2_PRIM_DUMP") != nullptr ? std::atol(std::getenv("RAC2_PRIM_DUMP")) : -1;
    gs::g_xfer_trace = xfer_vs >= 0 && kernel_vsyncs() + 1 == static_cast<uint64_t>(xfer_vs);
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
