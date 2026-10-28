// See chain_2d.h.
#include <runtime/mrp/chain_2d.h>

#include <runtime/gs/gs_emu.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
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
    }
    void data(gs::Gs& gs, const uint8_t* p, uint32_t qwc, bool vu) override {
        vu_ = vu;
        for (uint32_t i = 0; i < qwc; ++i) {
            const uint8_t* q = p + 16 * i;
            if (left_ == 0) {  // a tag: PRE's PRIM, the data's size (PACKED nloop x nreg quadwords, REGLIST double words, IMAGE quadwords)
                const uint64_t lo = r64(q), hi = r64(q + 8);
                const uint32_t nloop = bits(lo, 0, 15);
                flg_ = bits(lo, 58, 2);
                nreg_ = bits(lo, 60, 4) == 0 ? 16 : bits(lo, 60, 4);
                regs_list_ = hi;
                reg_ = 0;
                if (flg_ == 0 && bits(lo, 46, 1) != 0) write(gs, 0x00, bits(lo, 47, 11));
                left_ = flg_ == 0 || flg_ == 1 ? nloop * nreg_ : nloop;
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
            } else {  // IMAGE: the replica's (the uploads into the local memory)
                const uint32_t run = std::min(left_, qwc - i);
                left_ -= run;
                i += run - 1;
            }
        }
    }
    void reg(gs::Gs& gs, uint32_t r, uint64_t v) override {
        const bool vu = vu_;
        vu_ = true;  // (not the 2D's: a record's writes)
        write(gs, r, v);
        vu_ = vu;
    }

private:
    void packed(gs::Gs& gs, const uint8_t* q, uint32_t d) {
        const uint32_t w0 = r32(q), w1 = r32(q + 4), w2 = r32(q + 8), w3 = r32(q + 12);
        switch (d) {
        case 0x0: write(gs, 0x00, w0 & 0x7ff); break;
        case 0x1:
            cur_.r = w0 & 0xff, cur_.g = w1 & 0xff, cur_.b = w2 & 0xff, cur_.a = w3 & 0xff;
            regs_[0x01] = (w0 & 0xff) | ((w1 & 0xff) << 8) | ((w2 & 0xff) << 16) | (static_cast<uint64_t>(w3 & 0xff) << 24);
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
    void write(gs::Gs& gs, uint32_t r, uint64_t v) {
        r &= 0x7f;
        regs_[r] = v;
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
        if (draw && type != 0 && !vu_) {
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
            p.v.assign(queue_.end() - need, queue_.end());
            gs.kick_textures(p);  // (the local memory: game state)
            if (bits(prim, 3, 1) == 0)  // flat: the last vertex's colour
                for (gs::Vertex& w : p.v) w.r = p.v.back().r, w.g = p.v.back().g, w.b = p.v.back().b, w.a = p.v.back().a;
            gs.squeeze(p);  // (the wide picture's 2D rules)
            p.fx = gs.fx_kind();
            if (chain_2d_mode() == 2) gs.check_2d(std::move(p));
            else gs.emit_2d(p);
        }
        switch (type) {
        case 2: queue_.erase(queue_.begin(), queue_.end() - 1); break;
        case 4: queue_.erase(queue_.begin()); break;
        case 5: queue_.erase(queue_.begin() + 1); break;
        default: queue_.clear(); break;
        }
    }

    uint64_t regs_[gs::Gs::kRegs] = {};
    gs::Vertex cur_;
    std::vector<gs::Vertex> queue_;
    uint32_t left_ = 0, flg_ = 0, nreg_ = 1, reg_ = 0;
    uint64_t regs_list_ = 0;
    bool vu_ = false;
    gs::Primitive p_;
};

Reader g_reader;

}  // namespace

int chain_2d_mode() {
    static const int mode = [] {
        const char* r = std::getenv("RAC2_RENDERER");
        if (r == nullptr || std::string(r) != "mrp") return 0;
        if (const char* c = std::getenv("RAC2_MRP_CHAIN_CHECK"); c != nullptr && std::atoi(c) != 0) return 2;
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

void chain_2d_vsync(gs::Gs& gs) {
    static uint64_t n = 0;
    if (chain_2d_mode() != 2 || ++n % 600 != 0) return;
    std::fprintf(stderr, "[mrp-2d] check: %llu primitives of the 2D compared, %llu different; the replica's without the reader's %llu\n",
                 (unsigned long long)gs.check_counts(0), (unsigned long long)gs.check_counts(1), (unsigned long long)gs.check_counts(3));
}

}  // namespace rac2::mrp
