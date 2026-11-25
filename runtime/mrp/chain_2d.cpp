// See chain_2d.h.
#include <runtime/mrp/chain_2d.h>
#include <runtime/mrp/d2_native.h>
#include <runtime/mrp/fx_particles.h>

#include <runtime/gs/gs_emu.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <string>
#include <unordered_map>
#include <vector>

namespace rac2::mrp {

namespace {

uint64_t bits(uint64_t v, int lo, int n) { return (v >> lo) & ((1ull << n) - 1); }
uint32_t r32(const uint8_t* p) {
    uint32_t v;
    std::memcpy(&v, p, 4);
    return v;
}
uint64_t r64(const uint8_t* p) {
    uint64_t v;
    std::memcpy(&v, p, 8);
    return v;
}
float f32(uint32_t v) {
    float f;
    std::memcpy(&f, &v, 4);
    return f;
}

class Reader final : public gs::GifReader {
public:
    void start(gs::Gs& gs) {
        gs.regs_get(regs_);
        cur_ = gs::Vertex{};
        queue_.clear();
        left_ = 0;
        for (PathTag& t : paths_) t = PathTag{};
    }
    void data(gs::Gs& gs, const uint8_t* p, uint32_t qwc, bool vu) override {
        vu_ = vu;
        switch_path(gs.gif_tag_path());
        for (uint32_t i = 0; i < qwc; ++i) {
            const uint8_t* q = p + 16 * i;
            if (left_ == 0) {  // a tag: PRE's PRIM, the data's size (PACKED nloop x nreg quadwords, REGLIST double words, IMAGE quadwords)
                const uint64_t lo = r64(q), hi = r64(q + 8);
                const uint32_t nloop = bits(lo, 0, 15);
                flg_ = bits(lo, 58, 2);
                nreg_ = bits(lo, 60, 4) == 0 ? 16 : bits(lo, 60, 4);
                regs_list_ = hi;
                reg_ = 0;
                if (stats_on() && !vu) {  // (RAC2_MRP_2D_CALLS_STATS: the 2D still read from packets, by its tag's form)
                    const uint32_t nl = bits(lo, 0, 15);
                    const uint32_t qw = flg_ == 0 ? nl * nreg_ : flg_ == 1 ? (nl * nreg_ + 1) / 2 : nl;
                    Form& f = forms_[static_cast<uint64_t>(flg_) << 62 ^ (bits(lo, 46, 12) << 40) ^ (static_cast<uint64_t>(nreg_) << 36) ^ (hi & 0xfffffffffull)];
                    f.tags += 1, f.qw += 1 + qw, f.regs = hi, f.lo = lo & ~0x7fffull;
                    read_qw_ += 1 + qw;
                }
                if (flg_ == 0 && bits(lo, 46, 1) != 0) write(gs, 0x00, bits(lo, 47, 11));
                left_ = flg_ == 0 || flg_ == 1 ? nloop * nreg_ : nloop;
                // (a VU1 program's ST, RGBAQ, XYZF2 triangles, all here: made at once, as the replica's packed_tris makes them)
                if (flg_ == 0 && nreg_ == 3 && (regs_list_ & 0xfff) == 0x412 && nloop != 0 && vu && gs.packed_ok() && queue_.empty() &&
                    ((regs_[0x00] & 7) == 3 || (regs_[0x00] & 7) == 4) && static_cast<uint64_t>(i) + 1 + 3ull * nloop <= qwc) {
                    packed_tris(gs, q + 16, nloop);
                    i += 3 * nloop;
                    left_ = 0;
                }
                continue;
            }
            if (flg_ == 0) {
                packed(gs, q, bits(regs_list_, static_cast<int>(4 * reg_), 4));
                reg_ = (reg_ + 1) % nreg_;
                --left_;
            } else if (flg_ == 1) {
                for (int h = 0; h < 2 && left_ != 0; ++h) {
                    const uint32_t d = bits(regs_list_, static_cast<int>(4 * reg_), 4);
                    if (d != 0xe && d != 0xf) write(gs, d, r64(q + 8 * h));
                    reg_ = (reg_ + 1) % nreg_;
                    --left_;
                }
            } else {  // IMAGE: uploaded into the local memory (game state) when the reader parses in the replica's place
                const uint32_t run = std::min(left_, qwc - i);
                if (forward()) gs.parsed_image(q, run * 16);
                left_ -= run;
                i += run - 1;
            }
        }
    }
    bool drop_image(int path) override {
        if (path == path_) {
            if (flg_ == 2 && left_ != 0) return left_ = 0, true;
            return false;
        }
        PathTag& t = paths_[path];
        if (t.flg == 2 && t.left != 0) return t.left = 0, true;
        return false;
    }
    void reg(gs::Gs& gs, uint32_t r, uint64_t v) override {
        record_ = true;  // (a record's writes: not drawn here)
        write(gs, r, v);
        record_ = false;
    }
    // (d2_native.h) a game call's textured rectangle: its state written, its two triangles drawn from its own vertices, the register file
    // and the vertex queue left as its packet leaves them; `check`: kept, and compared with the reader's from the packet that follows
    void quad(gs::Gs& gs, const D2Quad& q, bool check) {
        if (check) {
            expect_ = q;
            expect_n_ = 2;
            return;
        }
        native_qw_ += 9;
        write(gs, 0x08, q.clamp);
        write(gs, 0x06, q.tex0);
        write(gs, 0x00, q.prim);
        const uint64_t prim = bits(regs_[0x1a], 0, 1) != 0 ? regs_[0x00] : (regs_[0x1b] & ~7ull) | (regs_[0x00] & 7);
        const int ctx = static_cast<int>(bits(prim, 9, 1));
        const uint64_t off = regs_[0x18 + ctx];
        qv_.resize(4);
        for (int i = 0; i < 4; ++i) {
            write(gs, 0x01, q.rgba[i]);
            write(gs, 0x03, q.uv[i]);
            regs_[0x05] = q.xyz[i];
            if (forward()) gs.parsed_reg(0x05, q.xyz[i]);
            qv_[i] = quad_vertex(q, i, off);
        }
        if (!record_) {
            emit(gs, prim, ctx, off, qv_.begin(), 3, 3, true);
            emit(gs, prim, ctx, off, qv_.begin() + 1, 3, 3, true);
        }
        queue_.assign(qv_.begin() + 2, qv_.end());  // (a strip's last two)
        write(gs, 0x08, q.clamp_after);
    }
    // (fx_particles.h) a particle batch's primitives, from the hand port's records: each record's register writes as its packet's
    // quadwords would make them (packed()), with no packet; `check`: worked out without drawing or forwarding (the register file,
    // the vertex queue put back), kept, and compared with the primitives the kick that follows makes
    void particles(gs::Gs& gs, const FxParticle* ps, uint32_t n, bool check) {
        vu_ = true;
        switch_path(gs.gif_tag_path());
        uint64_t saved[gs::Gs::kRegs];
        gs::Vertex saved_cur;
        std::vector<gs::Vertex> saved_queue;
        if (check) {
            std::memcpy(saved, regs_, sizeof regs_);
            saved_cur = cur_;
            saved_queue = queue_;
            capture_ = true;
        }
        for (uint32_t k = 0; k < n; ++k) particle(gs, ps[k]);
        if (check) {
            std::memcpy(regs_, saved, sizeof regs_);
            cur_ = saved_cur;
            queue_ = std::move(saved_queue);
            capture_ = false;
        }
    }
    // (the particles' check) primitives compared, different; those of the kicks left without a native one
    uint64_t fx_n_[3] = {};
    // (the check) the counts: triangles compared, different
    uint64_t quad_n_[2] = {};
    // (RAC2_MRP_2D_CALLS_STATS) the 2D's GIF data read from packets, by its tags' form; what the calls handed on instead
    struct Form {
        uint64_t tags = 0, qw = 0, regs = 0, lo = 0;
    };
    std::unordered_map<uint64_t, Form> forms_;
    uint64_t read_qw_ = 0, native_qw_ = 0;
    static bool stats_on() {
        static const bool on = std::getenv("RAC2_MRP_2D_CALLS_STATS") != nullptr;
        return on;
    }
    void stats_line() {
        std::vector<Form> v;
        for (const auto& [k, f] : forms_) v.push_back(f);
        std::sort(v.begin(), v.end(), [](const Form& a, const Form& b) { return a.qw > b.qw; });
        std::fprintf(stderr, "[mrp-2d-calls] the 2D's data: %llu quadwords read from packets, %llu handed on by the calls; the most read:", (unsigned long long)read_qw_,
                     (unsigned long long)native_qw_);
        for (size_t i = 0; i < v.size() && i < 12; ++i)
            std::fprintf(stderr, " [tag %016llx regs %016llx: %llu tags, %llu qw]", (unsigned long long)v[i].lo, (unsigned long long)v[i].regs,
                         (unsigned long long)v[i].tags, (unsigned long long)v[i].qw);
        std::fprintf(stderr, "\n");
        forms_.clear();
        read_qw_ = native_qw_ = 0;
    }

private:
    // a call's vertex i as a kick would queue it: the colour, Q and fog the registers have, its UV, its place less XYOFFSET
    gs::Vertex quad_vertex(const D2Quad& q, int i, uint64_t off) const {
        gs::Vertex v = cur_;
        v.r = static_cast<uint8_t>(q.rgba[i]), v.g = static_cast<uint8_t>(q.rgba[i] >> 8), v.b = static_cast<uint8_t>(q.rgba[i] >> 16),
        v.a = static_cast<uint8_t>(q.rgba[i] >> 24);
        v.q = 0.0f;
        v.u = static_cast<float>(bits(q.uv[i], 0, 14)) / 16.0f, v.v = static_cast<float>(bits(q.uv[i], 16, 14)) / 16.0f;
        v.x = (static_cast<float>(bits(q.xyz[i], 0, 16)) - static_cast<float>(bits(off, 0, 16))) / 16.0f;
        v.y = (static_cast<float>(bits(q.xyz[i], 16, 16)) - static_cast<float>(bits(off, 32, 16))) / 16.0f;
        v.z = static_cast<uint32_t>(bits(q.xyz[i], 32, 32));
        return v;
    }
    // (the check) the reader's triangle from the packet against the call's: the state the call's writes set, the vertices
    void quad_check(uint64_t prim, uint64_t off, const gs::Primitive& p) {
        const int t = 2 - expect_n_;
        const D2Quad& q = expect_;
        bool same = p.type == 3 && p.v.size() == 3 && regs_[0x08] == q.clamp && regs_[0x06] == q.tex0 && regs_[0x00] == q.prim;
        for (int i = 0; i < 3 && same; ++i) {
            const gs::Vertex w = quad_vertex(q, t + i, off), &v = p.v[static_cast<size_t>(i)];
            same = v.x == w.x && v.y == w.y && v.z == w.z && v.u == w.u && v.v == w.v && v.r == w.r && v.g == w.g && v.b == w.b && v.a == w.a &&
                   v.q == w.q && v.fog == w.fog;
        }
        ++quad_n_[0];
        if (!same) {
            ++quad_n_[1];
            static int said = 0;
            if (said++ < 20) {
                std::fprintf(stderr, "[mrp-2d-calls] different: triangle %d, prim %llx/%llx clamp %llx/%llx tex0 %llx/%llx", t, (unsigned long long)regs_[0x00],
                             (unsigned long long)q.prim, (unsigned long long)regs_[0x08], (unsigned long long)q.clamp, (unsigned long long)regs_[0x06],
                             (unsigned long long)q.tex0);
                for (int i = 0; i < 3 && i < static_cast<int>(p.v.size()); ++i) {
                    const gs::Vertex w = quad_vertex(q, t + i, off), &v = p.v[static_cast<size_t>(i)];
                    std::fprintf(stderr, " | %.4g,%.4g z%u uv %.4g,%.4g rgba %u %u %u %u q %g / %.4g,%.4g z%u uv %.4g,%.4g rgba %u %u %u %u q %g", v.x, v.y, v.z, v.u, v.v,
                                 v.r, v.g, v.b, v.a, v.q, w.x, w.y, w.z, w.u, w.v, w.r, w.g, w.b, w.a, w.q);
                }
                std::fprintf(stderr, "\n");
            }
        }
        (void)prim;
        --expect_n_;
    }
    // one particle's writes in its packet's order (fx_particles.h's kinds)
    void particle(gs::Gs& gs, const FxParticle& p) {
        alignas(16) uint32_t q[4];
        auto ad = [&](uint64_t v, uint32_t r) {
            q[0] = static_cast<uint32_t>(v), q[1] = static_cast<uint32_t>(v >> 32), q[2] = r, q[3] = 0;
            packed(gs, reinterpret_cast<const uint8_t*>(q), 0xe);
        };
        auto one = [&](const uint32_t* w, uint32_t d) { packed(gs, reinterpret_cast<const uint8_t*>(w), d); };
        write(gs, 0x00, p.prim);  // (the tag's PRE)
        ad(p.alpha, p.alpha_reg);
        switch (p.kind) {
        case 0:
            ad(p.tex0, p.tex0_reg);
            one(p.rgba[0], 0x1);
            for (int i = 0; i < 4; ++i) one(p.st[i], 0x2), one(p.xyz[i], 0x4);
            break;
        case 1:
            ad(p.tex0, p.tex0_reg);
            for (int i = 0; i < 4; ++i) one(p.st[i], 0x2), one(p.rgba[0], 0x1), one(p.xyz[i], 0x4);
            break;
        case -1:
            one(p.rgba[0], 0x1), one(p.xyz[0], 0x4), one(p.rgba[1], 0x1), one(p.xyz[1], 0x4);
            break;
        default:
            ad(p.tex0, p.tex0_reg);
            one(p.rgba[0], 0x1), one(p.st[0], 0x2), one(p.xyz[0], 0x4), one(p.st[1], 0x2), one(p.xyz[1], 0x4);
            one(p.rgba[1], 0x1), one(p.st[2], 0x2), one(p.xyz[2], 0x4), one(p.st[3], 0x2), one(p.xyz[3], 0x4);
            break;
        }
    }
    // (the particles' check) a kick's primitive against the native one made for it: the state emit sets, the vertices
    static bool same_prim(const gs::Primitive& a, const gs::Primitive& b) {
        const gs::DrawState &x = a.st, &y = b.st;
        bool same = a.type == b.type && a.v.size() == b.v.size() && x.prim == y.prim && x.tex0 == y.tex0 && x.clamp == y.clamp && x.tex1 == y.tex1 &&
                    x.miptbp1 == y.miptbp1 && x.alpha == y.alpha && x.test == y.test && x.scissor == y.scissor && x.fba == y.fba && x.frame == y.frame &&
                    x.zbuf == y.zbuf && x.texa == y.texa && x.colclamp == y.colclamp && x.pabe == y.pabe && x.fogcol == y.fogcol && x.dthe == y.dthe &&
                    x.xyoffset == y.xyoffset;
        for (size_t i = 0; i < a.v.size() && same; ++i) {
            const gs::Vertex &v = a.v[i], &w = b.v[i];
            same = v.x == w.x && v.y == w.y && v.z == w.z && v.u == w.u && v.v == w.v && v.r == w.r && v.g == w.g && v.b == w.b && v.a == w.a &&
                   std::memcmp(&v.s, &w.s, 4) == 0 && std::memcmp(&v.t, &w.t, 4) == 0 && std::memcmp(&v.q, &w.q, 4) == 0 && v.fog == w.fog;
        }
        return same;
    }
    void fx_check(const gs::Primitive& p) {
        if (fx_expect_.empty()) {
            ++fx_n_[2];
            return;
        }
        ++fx_n_[0];
        if (!same_prim(fx_expect_.front(), p)) {
            ++fx_n_[1];
            static int said = 0;
            if (said++ < 12) {
                const gs::Primitive& e = fx_expect_.front();
                std::fprintf(stderr, "[mrp-fx-particles] different: type %d/%d prim %llx/%llx tex0 %llx/%llx alpha %llx/%llx", p.type, e.type,
                             (unsigned long long)p.st.prim, (unsigned long long)e.st.prim, (unsigned long long)p.st.tex0, (unsigned long long)e.st.tex0,
                             (unsigned long long)p.st.alpha, (unsigned long long)e.st.alpha);
                for (size_t i = 0; i < p.v.size() && i < e.v.size(); ++i)
                    std::fprintf(stderr, " | %.4g,%.4g z%u stq %g %g %g rgba %u %u %u %u / %.4g,%.4g z%u stq %g %g %g rgba %u %u %u %u", p.v[i].x, p.v[i].y, p.v[i].z,
                                 p.v[i].s, p.v[i].t, p.v[i].q, p.v[i].r, p.v[i].g, p.v[i].b, p.v[i].a, e.v[i].x, e.v[i].y, e.v[i].z, e.v[i].s, e.v[i].t, e.v[i].q,
                                 e.v[i].r, e.v[i].g, e.v[i].b, e.v[i].a);
                std::fprintf(stderr, "\n");
            }
        }
        fx_expect_.pop_front();
    }
    void packed_tris(gs::Gs& gs, const uint8_t* q, uint32_t nloop) {
        const uint64_t prim = bits(regs_[0x1a], 0, 1) != 0 ? regs_[0x00] : (regs_[0x1b] & ~7ull) | (regs_[0x00] & 7);
        const int ctx = static_cast<int>(bits(prim, 9, 1));
        const uint64_t off = regs_[0x18 + ctx];
        const float ox = static_cast<float>(bits(off, 0, 16)), oy = static_cast<float>(bits(off, 32, 16));
        const bool strip = (regs_[0x00] & 7) == 4;
        fv_.resize(nloop);
        fadc_.resize(nloop);
        gs::Vertex c = cur_;
        for (uint32_t i = 0; i < nloop; ++i, q += 48) {
            c.s = f32(r32(q)), c.t = f32(r32(q + 4)), c.q = f32(r32(q + 8));
            c.r = q[16], c.g = q[20], c.b = q[24], c.a = q[28];
            const uint32_t w2 = r32(q + 40), w3 = r32(q + 44);
            gs::Vertex& v = fv_[i];
            v = c;
            v.x = (static_cast<float>(r32(q + 32) & 0xffff) - ox) / 16.0f;
            v.y = (static_cast<float>(r32(q + 36) & 0xffff) - oy) / 16.0f;
            v.z = (w2 >> 4) & 0xffffff;
            v.fog = static_cast<uint8_t>((w3 >> 4) & 0xff);
            fadc_[i] = ((w3 >> 15) & 1) != 0;
        }
        const uint8_t* l = q - 48 + 16;
        cur_ = c;
        regs_[0x01] = l[0] | (l[4] << 8) | (l[8] << 16) | (static_cast<uint64_t>(l[12]) << 24);
        if (forward()) gs.parsed_rgbaq(regs_[0x01]);
        const uint32_t ntri = strip ? (nloop >= 3 ? nloop - 2 : 0) : nloop / 3;
        for (uint32_t t = 0; t < ntri; ++t) {
            const uint32_t i = strip ? t : 3 * t;
            if (fadc_[i + 2]) continue;
            emit(gs, prim, ctx, off, fv_.begin() + i, 3, 3, false);
        }
        // (the vertices a slow kick would have left queued: a strip's last two, a list's unfinished triangle)
        const uint32_t keep = strip ? std::min(nloop, 2u) : nloop % 3;
        queue_.assign(fv_.end() - keep, fv_.end());
    }
    void packed(gs::Gs& gs, const uint8_t* q, uint32_t d) {
        const uint32_t w0 = r32(q), w1 = r32(q + 4), w2 = r32(q + 8), w3 = r32(q + 12);
        switch (d) {
        case 0x0: write(gs, 0x00, w0 & 0x7ff); break;
        case 0x1:
            cur_.r = w0 & 0xff, cur_.g = w1 & 0xff, cur_.b = w2 & 0xff, cur_.a = w3 & 0xff;
            regs_[0x01] = (w0 & 0xff) | ((w1 & 0xff) << 8) | ((w2 & 0xff) << 16) | (static_cast<uint64_t>(w3 & 0xff) << 24);
            if (forward()) gs.parsed_rgbaq(regs_[0x01]);
            break;
        case 0x2: cur_.s = f32(w0), cur_.t = f32(w1), cur_.q = f32(w2); break;
        case 0x3: cur_.u = static_cast<float>(w0 & 0x3fff) / 16.0f, cur_.v = static_cast<float>(w1 & 0x3fff) / 16.0f; break;
        case 0x4: case 0xc: {
            gs::Vertex k = cur_;
            k.x = static_cast<float>(w0 & 0xffff), k.y = static_cast<float>(w1 & 0xffff), k.z = (w2 >> 4) & 0xffffff, k.fog = static_cast<uint8_t>((w3 >> 4) & 0xff);
            kick(gs, k, d == 0x4 && ((w3 >> 15) & 1) == 0);
            break;
        }
        case 0x5: case 0xd: {
            gs::Vertex k = cur_;
            k.x = static_cast<float>(w0 & 0xffff), k.y = static_cast<float>(w1 & 0xffff), k.z = w2;
            kick(gs, k, d == 0x5 && ((w3 >> 15) & 1) == 0);
            break;
        }
        case 0xa: cur_.fog = static_cast<uint8_t>((w3 >> 4) & 0xff); break;
        case 0xe: write(gs, q[8], r64(q)); break;
        case 0xf: break;
        default: write(gs, d, r64(q)); break;
        }
    }
    // whether the data's register writes and uploads go to the replica's register file and local memory (mode 1: the reader parses in
    // its place) or to the check's log (3)
    bool forward() const { return !record_ && !capture_ && (chain_2d_mode() == 1 || chain_2d_mode() == 3); }
    void write(gs::Gs& gs, uint32_t r, uint64_t v) {
        r &= 0x7f;
        regs_[r] = v;
        if (forward()) gs.parsed_reg(r, v);
        switch (r) {
        case 0x00: queue_.clear(); break;  // PRIM
        case 0x01:
            cur_.r = static_cast<uint8_t>(bits(v, 0, 8)), cur_.g = static_cast<uint8_t>(bits(v, 8, 8)), cur_.b = static_cast<uint8_t>(bits(v, 16, 8)),
            cur_.a = static_cast<uint8_t>(bits(v, 24, 8));
            cur_.q = f32(static_cast<uint32_t>(bits(v, 32, 32)));
            break;
        case 0x02: cur_.s = f32(static_cast<uint32_t>(bits(v, 0, 32))), cur_.t = f32(static_cast<uint32_t>(bits(v, 32, 32))); break;
        case 0x03: cur_.u = static_cast<float>(bits(v, 0, 14)) / 16.0f, cur_.v = static_cast<float>(bits(v, 16, 14)) / 16.0f; break;
        case 0x0a: cur_.fog = static_cast<uint8_t>(bits(v, 56, 8)); break;
        case 0x04: case 0x0c: {
            gs::Vertex k = cur_;
            k.x = static_cast<float>(bits(v, 0, 16)), k.y = static_cast<float>(bits(v, 16, 16)), k.z = static_cast<uint32_t>(bits(v, 32, 24));
            k.fog = static_cast<uint8_t>(bits(v, 56, 8));
            kick(gs, k, r == 0x04);
            break;
        }
        case 0x05: case 0x0d: {
            gs::Vertex k = cur_;
            k.x = static_cast<float>(bits(v, 0, 16)), k.y = static_cast<float>(bits(v, 16, 16)), k.z = static_cast<uint32_t>(bits(v, 32, 32));
            kick(gs, k, r == 0x05);
            break;
        }
        default: break;
        }
    }
    // a vertex: queued (XYOFFSET out); a primitive assembled once the type has its vertices, drawn when the kick draws and the data
    // is not a VU1 program's
    void kick(gs::Gs& gs, const gs::Vertex& vin, bool draw) {
        const uint64_t prim = bits(regs_[0x1a], 0, 1) != 0 ? regs_[0x00] : (regs_[0x1b] & ~7ull) | (regs_[0x00] & 7);
        const int ctx = static_cast<int>(bits(prim, 9, 1));
        const uint64_t off = regs_[0x18 + ctx];
        gs::Vertex v = vin;
        v.x = (v.x - static_cast<float>(bits(off, 0, 16))) / 16.0f;
        v.y = (v.y - static_cast<float>(bits(off, 32, 16))) / 16.0f;
        queue_.push_back(v);
        const int type = static_cast<int>(regs_[0x00] & 7);
        int need = 0, assembled = 0;
        switch (type) {
        case 0: need = 1; break;
        case 1: case 2: need = 2, assembled = 1; break;
        case 3: case 4: case 5: need = 3, assembled = 3; break;
        case 6: need = 2, assembled = 6; break;
        default: queue_.clear(); return;
        }
        if (static_cast<int>(queue_.size()) < need) return;
        if (draw && type != 0 && !record_) emit(gs, prim, ctx, off, queue_.end() - need, need, assembled, true);
        switch (type) {
        case 2: queue_.erase(queue_.begin(), queue_.end() - 1); break;
        case 4: queue_.erase(queue_.begin()); break;
        case 5: queue_.erase(queue_.begin() + 1); break;
        default: queue_.clear(); break;
        }
    }
    // a primitive drawn: its state from the reader's registers, its vertices, its textures from the local memory, the wide
    // picture's rules, the marks; into the drawing (or the check)
    void emit(gs::Gs& gs, uint64_t prim, int ctx, uint64_t off, std::vector<gs::Vertex>::const_iterator v0, int need, int assembled, bool frame_hook) {
        {
            gs::Primitive& p = p_;
            p = gs::Primitive{};
            p.type = assembled;
            gs::DrawState& s = p.st;
            s.prim = prim;
            s.tex0 = regs_[0x06 + ctx];
            s.clamp = regs_[0x08 + ctx];
            s.tex1 = regs_[0x14 + ctx];
            s.miptbp1 = regs_[0x34 + ctx];
            s.alpha = regs_[0x42 + ctx];
            s.test = regs_[0x47 + ctx];
            s.scissor = regs_[0x40 + ctx];
            s.fba = regs_[0x4a + ctx];
            s.frame = regs_[0x4c + ctx];
            s.zbuf = regs_[0x4e + ctx];
            s.texa = regs_[0x3b];
            s.colclamp = regs_[0x46];
            s.pabe = regs_[0x49];
            s.fogcol = regs_[0x3d];
            s.dthe = regs_[0x45];
            s.xyoffset = off;
            p.v.assign(v0, v0 + need);
            if (capture_) {  // (the particles' check: the native primitive kept, not drawn)
                fx_expect_.push_back(p);
                return;
            }
            if (vu_ && fx_checking_) fx_check(p);
            if (expect_n_ > 0 && !vu_) quad_check(prim, off, p);
            gs.kick_textures(p, frame_hook);  // (the local memory: game state)
            if (bits(prim, 3, 1) == 0)  // flat: the last vertex's colour
                for (gs::Vertex& w : p.v) w.r = p.v.back().r, w.g = p.v.back().g, w.b = p.v.back().b, w.a = p.v.back().a;
            p.vu = vu_;
            p.vu_start = vu_ ? gs.vu_start() : 0;
            gs.squeeze(p);  // (the wide picture's 2D rules)
            p.moby = gs.moby_kick();
            p.fx = gs.fx_kind();
            if (chain_2d_mode() == 2) gs.check_2d(std::move(p));
            else if (chain_2d_mode() == 1) gs.emit_2d(p);
        }
    }

    uint64_t regs_[gs::Gs::kRegs] = {};
    gs::Vertex cur_;
    std::vector<gs::Vertex> queue_;
    uint32_t left_ = 0, flg_ = 0, nreg_ = 1, reg_ = 0;
    uint64_t regs_list_ = 0;
    // (each GIF path's tag in progress, as the replica's -- Gs::gif_tag_path --: left_ .. regs_list_ are path_'s)
    struct PathTag {
        uint32_t left = 0, flg = 0, nreg = 1, reg = 0;
        uint64_t regs = 0;
    };
    PathTag paths_[3];
    int path_ = 2;
    void switch_path(int path) {
        if (path == path_) return;
        paths_[path_] = {left_, flg_, nreg_, reg_, regs_list_};
        const PathTag& t = paths_[path];
        left_ = t.left, flg_ = t.flg, nreg_ = t.nreg, reg_ = t.reg, regs_list_ = t.regs;
        path_ = path;
    }
    bool vu_ = false, record_ = false;
    bool capture_ = false;  // (the particles' check: their primitives worked out, kept in fx_expect_)
public:
    bool fx_checking_ = false;  // (the particles' check: the kicks of the particle program compared, gs_stage's)
private:
    std::deque<gs::Primitive> fx_expect_;
    D2Quad expect_;  // (the check: the call's rectangle the next two triangles are compared with)
    int expect_n_ = 0;
    std::vector<gs::Vertex> qv_;
    gs::Primitive p_;
    std::vector<gs::Vertex> fv_;
    std::vector<bool> fadc_;
};

Reader g_reader;

}  // namespace

int chain_2d_mode() {
    static const int mode = [] {
        const char* r = std::getenv("RAC2_RENDERER");
        if (r == nullptr || std::string(r) != "mrp") return 0;
        if (const char* c = std::getenv("RAC2_MRP_CHAIN_CHECK"); c != nullptr && std::atoi(c) != 0) return std::atoi(c) == 2 ? 3 : 2;
        const char* e = std::getenv("RAC2_MRP_CHAIN");
        return e == nullptr || (std::string(e) != "replica" && std::string(e) != "0") ? 1 : 0;
    }();
    return mode;
}

void chain_2d_install(gs::Gs& gs) {
    if (chain_2d_mode() == 0) return;
    g_reader.start(gs);
    gs.set_gif_reader(&g_reader, chain_2d_mode());
}

void chain_2d_quad(gs::Gs& gs, const D2Quad& q, bool check) {
    g_reader.quad(gs, q, check);
    static uint64_t n = 0;
    if (check && ++n % 20000 == 0)
        std::fprintf(stderr, "[mrp-2d-calls] check: %llu triangles of the calls' compared with the packets', %llu different\n",
                     (unsigned long long)g_reader.quad_n_[0], (unsigned long long)g_reader.quad_n_[1]);
}

FxParticleSink g_particle_sink = nullptr;

int fx_particles_mode() {
    static const int mode = [] {
        // (the 2D reader drawing; or the hand port's verify: its packets compared with the generated port's)
        if (chain_2d_mode() != 1 && std::getenv("RAC2_VU1_HAND_VERIFY") == nullptr) return 0;
        const char* e = std::getenv("RAC2_MRP_FX_PARTICLES");
        if (e == nullptr) return 1;
        if (std::string(e) == "check") return chain_2d_mode() == 1 ? 2 : 0;
        return std::atoi(e) != 0 ? 1 : 0;
    }();
    return mode;
}

void chain_2d_particles(gs::Gs& gs, const FxParticle* p, uint32_t n, uint32_t start, bool check) {
    gs.vu_native(start, [&] { g_reader.particles(gs, p, n, check); });
}

// (the particles' check, gs_stage) the particle program's kicks compared with the native primitives kept for them
void chain_2d_particles_kick(bool on) { g_reader.fx_checking_ = on; }

void chain_2d_vsync(gs::Gs& gs) {
    if (fx_particles_mode() == 2) {
        static uint64_t fv = 0;
        if (++fv % 600 == 0)
            std::fprintf(stderr, "[mrp-fx-particles] check: %llu primitives of the kicks compared with the particles', %llu different, %llu without one\n",
                         (unsigned long long)g_reader.fx_n_[0], (unsigned long long)g_reader.fx_n_[1], (unsigned long long)g_reader.fx_n_[2]);
    }
    static uint64_t vs = 0;
    if (++vs % 600 == 0 && Reader::stats_on()) g_reader.stats_line();
    static uint64_t n = 0;
    if (chain_2d_mode() < 2 || ++n % 600 != 0) return;
    if (chain_2d_mode() == 3) {
        std::fprintf(stderr, "[mrp-2d] state check: %llu writes and uploads compared, %llu transfers different\n", (unsigned long long)gs.state_n_[0],
                     (unsigned long long)gs.state_n_[1]);
        return;
    }
    std::fprintf(stderr, "[mrp-2d] check: %llu kicked primitives compared, %llu different; the replica's without the reader's %llu, the reader's left %llu\n",
                 (unsigned long long)gs.check_counts(0), (unsigned long long)gs.check_counts(1), (unsigned long long)gs.check_counts(3),
                 (unsigned long long)gs.check_counts(2));
}

}  // namespace rac2::mrp
