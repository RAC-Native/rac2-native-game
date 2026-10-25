// See mrp_world.h.
#include <formats/mrp_world.h>

#include <cstdio>
#include <cstring>

namespace rac2::formats {

namespace {

constexpr std::uint32_t kVersion = 3;

struct Out {
    std::vector<std::uint8_t> b;
    void put(const void* p, std::size_t n) {
        const auto* c = static_cast<const std::uint8_t*>(p);
        b.insert(b.end(), c, c + n);
    }
    void u32(std::uint32_t v) { put(&v, 4); }
    void f32(float v) { put(&v, 4); }
};
struct In {
    const std::vector<std::uint8_t>& b;
    std::size_t at = 0;
    bool ok = true;
    void get(void* p, std::size_t n) {
        if (at + n > b.size()) {
            ok = false;
            std::memset(p, 0, n);
            return;
        }
        std::memcpy(p, b.data() + at, n);
        at += n;
    }
    std::uint32_t u32() {
        std::uint32_t v;
        get(&v, 4);
        return v;
    }
    float f32() {
        float v;
        get(&v, 4);
        return v;
    }
};

std::uint64_t mix(std::uint64_t h, const void* p, std::size_t n) {
    const auto* c = static_cast<const std::uint8_t*>(p);
    for (std::size_t i = 0; i < n; ++i) h = (h ^ c[i]) * 0x100000001b3ull;
    return h;
}

}  // namespace

std::uint64_t tie_packet_key(const TieClassPacket& p) {
    std::uint64_t h = 0xcbf29ce484222325ull;
    for (const TieClassVertex& v : p.verts) {
        h = mix(h, v.pos, 12);
        if (v.morph != 0) h = mix(h, v.delta, 12);
        h = mix(h, v.stq, 12);
        h = mix(h, &v.morph, 1);
    }
    for (const TieClassStrip& s : p.strips) {
        const std::uint32_t n = static_cast<std::uint32_t>(s.vidx.size());
        h = mix(h, &n, 4);
        h = mix(h, s.vidx.data(), s.vidx.size() * 2);
    }
    return h;
}

namespace {

void put_packet(Out& o, const TieClassPacket& p) {
    for (const std::uint32_t c : p.count) o.u32(c);
    o.u32(static_cast<std::uint32_t>(p.verts.size()));
    for (const TieClassVertex& v : p.verts) {
        o.put(v.pos, 16);
        o.put(v.delta, 16);
        o.put(v.stq, 16);
        o.u32(v.morph);
    }
    o.u32(static_cast<std::uint32_t>(p.strips.size()));
    for (const TieClassStrip& s : p.strips) {
        const std::uint8_t h[4] = {static_cast<std::uint8_t>(s.tag), static_cast<std::uint8_t>(s.tag >> 8), s.texture, 0};
        o.put(h, 4);
        o.u32(static_cast<std::uint32_t>(s.vidx.size()));
        o.put(s.vidx.data(), s.vidx.size() * 2);
        if (s.vidx.size() % 2 != 0) o.put("\0\0", 2);
    }
}
bool get_packet(In& in, TieClassPacket& p) {
    for (std::uint32_t& c : p.count) c = in.u32();
    const std::uint32_t nv = in.u32();
    if (!in.ok || nv > 65536) return false;
    p.verts.resize(nv);
    for (TieClassVertex& v : p.verts) {
        in.get(v.pos, 16);
        in.get(v.delta, 16);
        in.get(v.stq, 16);
        v.morph = static_cast<std::uint8_t>(in.u32());
    }
    const std::uint32_t ns = in.u32();
    for (std::uint32_t s = 0; s < ns && in.ok; ++s) {
        TieClassStrip st;
        std::uint8_t h[4];
        in.get(h, 4);
        st.tag = static_cast<std::uint16_t>(h[0] | h[1] << 8);
        st.texture = h[2];
        const std::uint32_t nvx = in.u32();
        if (!in.ok || nvx > 65536) return false;
        st.vidx.resize(nvx);
        in.get(st.vidx.data(), nvx * 2);
        if (nvx % 2 != 0) in.at += 2;
        p.strips.push_back(std::move(st));
    }
    return in.ok;
}

bool write_file(const std::string& path, const std::vector<std::uint8_t>& b, std::string& error) {
    std::FILE* f = std::fopen(path.c_str(), "wb");
    if (f == nullptr) {
        error = "cannot write " + path;
        return false;
    }
    const bool ok = std::fwrite(b.data(), 1, b.size(), f) == b.size();
    std::fclose(f);
    if (!ok) error = "cannot write " + path;
    return ok;
}

}  // namespace

bool write_world(const std::string& path, const World& w, std::string& error) {
    Out o;
    o.put("MRPW", 4);
    o.u32(kVersion);
    o.u32(static_cast<std::uint32_t>(w.ties.size()));
    for (const TieClass& t : w.ties) {
        o.u32(t.id);
        o.f32(t.scale);
        o.f32(t.near_dist);
        o.f32(t.mid_dist);
        o.f32(t.far_dist);
        for (const float f : t.bsphere) o.f32(f);
        o.put(t.textures.data(), 16);
        for (const auto& lod : t.lods) {
            o.u32(static_cast<std::uint32_t>(lod.size()));
            for (const TieClassPacket& p : lod) put_packet(o, p);
        }
    }
    o.u32(static_cast<std::uint32_t>(w.shrubs.size()));
    for (const ShrubClass& c : w.shrubs) {
        o.u32(c.id);
        o.f32(c.scale);
        o.f32(c.mip_distance);
        for (const float f : c.bsphere) o.f32(f);
        o.put(c.textures.data(), 16);
        o.u32(static_cast<std::uint32_t>(c.packets.size()));
        for (std::size_t k = 0; k < c.packets.size(); ++k) {
            put_packet(o, c.packets[k]);
            const auto& t0 = k < c.tex0.size() ? c.tex0[k] : std::vector<std::uint64_t>{};
            o.u32(static_cast<std::uint32_t>(t0.size()));
            for (const std::uint64_t v : t0) o.put(&v, 8);
        }
    }
    o.u32(static_cast<std::uint32_t>(w.tfrags.size()));
    for (const TfragEntry& t : w.tfrags) {
        o.u32(t.index);
        o.put(t.header.data(), 0x40);
        o.u32(static_cast<std::uint32_t>(t.data.size()));
        o.put(t.data.data(), t.data.size());
        for (std::size_t k = t.data.size(); k % 4 != 0; ++k) o.put("", 1);
        for (const TfragLod& l : t.lods) {
            for (const auto& r : l.refs) o.put(r.data(), 4);
            o.put(&l.colour_addr, 2);
            o.put(&l.colour_count, 2);
        }
        o.u32(static_cast<std::uint32_t>(t.textures.size()));
        for (const std::uint32_t x : t.textures) o.u32(x);
    }
    return write_file(path, o.b, error);
}

bool read_world(const std::string& path, World& w, std::string& error) {
    w = World{};
    std::FILE* f = std::fopen(path.c_str(), "rb");
    if (f == nullptr) {
        error = "cannot read " + path;
        return false;
    }
    std::vector<std::uint8_t> b;
    std::uint8_t buf[65536];
    for (std::size_t n; (n = std::fread(buf, 1, sizeof buf, f)) > 0;) b.insert(b.end(), buf, buf + n);
    std::fclose(f);
    In in{b};
    char magic[4];
    in.get(magic, 4);
    if (std::memcmp(magic, "MRPW", 4) != 0 || in.u32() != kVersion) {
        error = path + ": not an MRPW file of this version";
        return false;
    }
    const std::uint32_t nt = in.u32();
    for (std::uint32_t i = 0; i < nt && in.ok; ++i) {
        TieClass t;
        t.id = in.u32();
        t.scale = in.f32();
        t.near_dist = in.f32();
        t.mid_dist = in.f32();
        t.far_dist = in.f32();
        for (float& x : t.bsphere) x = in.f32();
        in.get(t.textures.data(), 16);
        for (auto& lod : t.lods) {
            const std::uint32_t np = in.u32();
            for (std::uint32_t k = 0; k < np && in.ok; ++k) {
                TieClassPacket p;
                if (!get_packet(in, p)) break;
                lod.push_back(std::move(p));
            }
        }
        w.ties.push_back(std::move(t));
    }
    const std::uint32_t ns = in.u32();
    for (std::uint32_t i = 0; i < ns && in.ok; ++i) {
        ShrubClass c;
        c.id = in.u32();
        c.scale = in.f32();
        c.mip_distance = in.f32();
        for (float& x : c.bsphere) x = in.f32();
        in.get(c.textures.data(), 16);
        const std::uint32_t np = in.u32();
        for (std::uint32_t k = 0; k < np && in.ok; ++k) {
            TieClassPacket p;
            if (!get_packet(in, p)) break;
            const std::uint32_t nt0 = in.u32();
            std::vector<std::uint64_t> t0(nt0 < 64 ? nt0 : 0);
            for (std::uint64_t& v : t0) in.get(&v, 8);
            c.packets.push_back(std::move(p));
            c.tex0.push_back(std::move(t0));
        }
        w.shrubs.push_back(std::move(c));
    }
    const std::uint32_t nf = in.u32();
    for (std::uint32_t i = 0; i < nf && in.ok; ++i) {
        TfragEntry t;
        t.index = in.u32();
        in.get(t.header.data(), 0x40);
        const std::uint32_t nd = in.u32();
        if (!in.ok || nd > (1u << 20)) break;
        t.data.resize(nd);
        in.get(t.data.data(), nd);
        in.at += (4 - nd % 4) % 4;
        for (TfragLod& l : t.lods) {
            for (auto& r : l.refs) in.get(r.data(), 4);
            in.get(&l.colour_addr, 2);
            in.get(&l.colour_count, 2);
        }
        const std::uint32_t nt = in.u32();
        for (std::uint32_t k = 0; k < nt && k < 64 && in.ok; ++k) t.textures.push_back(in.u32());
        w.tfrags.push_back(std::move(t));
    }
    if (!in.ok) {
        error = path + ": cut short";
        return false;
    }
    return true;
}

}  // namespace rac2::formats
