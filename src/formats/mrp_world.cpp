// See mrp_world.h.
#include <formats/mrp_world.h>

#include <cstdio>
#include <cstring>

namespace rac2::formats {

namespace {

constexpr std::uint32_t kVersion = 1;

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

bool write_world(const std::string& path, const std::vector<TieClass>& ties, std::string& error) {
    Out o;
    o.put("MRPW", 4);
    o.u32(kVersion);
    o.u32(static_cast<std::uint32_t>(ties.size()));
    for (const TieClass& t : ties) {
        o.u32(t.id);
        o.f32(t.scale);
        o.f32(t.near_dist);
        o.f32(t.mid_dist);
        o.f32(t.far_dist);
        for (const float f : t.bsphere) o.f32(f);
        o.put(t.textures.data(), 16);
        for (const auto& lod : t.lods) {
            o.u32(static_cast<std::uint32_t>(lod.size()));
            for (const TieClassPacket& p : lod) {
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
        }
    }
    std::FILE* f = std::fopen(path.c_str(), "wb");
    if (f == nullptr) {
        error = "cannot write " + path;
        return false;
    }
    const bool ok = std::fwrite(o.b.data(), 1, o.b.size(), f) == o.b.size();
    std::fclose(f);
    if (!ok) error = "cannot write " + path;
    return ok;
}

bool read_world(const std::string& path, std::vector<TieClass>& ties, std::string& error) {
    ties.clear();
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
    const std::uint32_t n = in.u32();
    for (std::uint32_t i = 0; i < n && in.ok; ++i) {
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
                for (std::uint32_t& c : p.count) c = in.u32();
                const std::uint32_t nv = in.u32();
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
                    st.vidx.resize(nvx);
                    in.get(st.vidx.data(), nvx * 2);
                    if (nvx % 2 != 0) in.at += 2;
                    p.strips.push_back(std::move(st));
                }
                lod.push_back(std::move(p));
            }
        }
        ties.push_back(std::move(t));
    }
    if (!in.ok) {
        error = path + ": cut short";
        return false;
    }
    return true;
}

}  // namespace rac2::formats
