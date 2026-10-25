// (testing, RAC2_MRP_ASSET_CHECK=<dir>) The MRP's exported textures (docs/formats/level-core.md, `rac2-extract export`)
// against the game's: every T8 texture with a CT32 CLUT the GS replica decodes is looked for, by content, among the
// exported ones (each mip of each texture of every level, its indices through its palette). The counts on stderr:
// those found, those not -- a texture the levels' data does not hold (the HUD's, the fonts', the effects', the
// frame's) is not, but one of an exported size that is not found is reported.
#include <runtime/gs/gs_emu.h>

#include <formats/mrp_textures.h>
#include <formats/mrp_world.h>
#include <runtime/mrp/tfrag_assets.h>
#include <runtime/mrp/tfrag_mrp.h>
#include <runtime/mrp/tie_mrp.h>

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <set>
#include <unordered_map>
#include <unordered_set>

namespace rac2::mrp {

namespace {

std::unordered_set<std::uint64_t> g_known;          // (the exported images' hashes)
std::set<std::pair<int, int>> g_sizes;              // (their sizes)
std::atomic<std::uint64_t> g_found{0}, g_missed{0}, g_other{0};
std::mutex g_mu;
std::set<std::uint64_t> g_seen;                     // (decodes counted once by content)
std::unordered_set<std::uint64_t> g_ties, g_tie_verts;
std::unordered_map<std::uint64_t, formats::TieClassPacket> g_by_verts;  // (study: a packet by its vertices)  // (the exported tie packets: by vertices and strips; by vertices)
std::atomic<std::uint64_t> g_tie_found{0}, g_tie_verts_only{0}, g_tie_missed{0};

// the exported tfrag images, by their first five quadwords (the image's header): the image, the quadwords the lists write but
// the frame's (the view matrix at +5..+8, the lit colours: one quadword in two from the colours' address)
struct TfragCandidate {
    mrp::TfragImage im;
    std::vector<std::uint8_t> mask;
};
std::unordered_map<std::uint64_t, std::vector<TfragCandidate>> g_tfrags;
std::atomic<std::uint64_t> g_tf_found{0}, g_tf_missed{0}, g_tf_records{0};
std::set<std::uint64_t> g_tf_seen;

std::uint64_t hash_q(const std::uint8_t* p, std::size_t n) {
    std::uint64_t h = 0xcbf29ce484222325ull;
    for (std::size_t i = 0; i < n; ++i) h = (h ^ p[i]) * 0x100000001b3ull;
    return h;
}

void on_tfrag(const mrp::TfragRecord& r) {
    const auto* img = reinterpret_cast<const std::uint8_t*>(r.image);
    const std::uint64_t whole = hash_q(img, sizeof r.image);
    {
        std::lock_guard<std::mutex> lock(g_mu);
        ++g_tf_records;
        if (!g_tf_seen.insert(whole).second) return;  // (an image counted once)
    }
    bool found = false;
    auto it = g_tfrags.find(hash_q(img, 5 * 16));
    if (it != g_tfrags.end())
        for (const TfragCandidate& c : it->second) {
            bool same = true;
            for (std::size_t q = 0; q < c.mask.size() && same; ++q)
                if (c.mask[q] != 0) same = std::memcmp(img + 16 * q, c.im.image.data() + 16 * q, 16) == 0;
            if (same) {
                found = true;
                break;
            }
        }
    if (found) ++g_tf_found;
    else if (++g_tf_missed <= 3) {
        // (study) the most alike of all: its differing quadwords
        const TfragCandidate* best = nullptr;
        std::size_t best_eq = 0, best_n = 0;
        for (const auto& kv : g_tfrags)
            for (const TfragCandidate& c : kv.second) {
                std::size_t eq = 0, n = 0;
                for (std::size_t q = 0; q < c.mask.size(); ++q)
                    if (c.mask[q] != 0) {
                        ++n;
                        eq += std::memcmp(img + 16 * q, c.im.image.data() + 16 * q, 16) == 0 ? 1 : 0;
                    }
                if (eq > best_eq) best = &c, best_eq = eq, best_n = n;
            }
        std::fprintf(stderr, "[mrp-assets] a tfrag image (start %03x base %03x) is none of the exported; the most alike: %zu of %zu quadwords;", r.start, r.base, best_eq, best_n);
        if (best != nullptr) {
            int shown = 0;
            for (std::size_t q = 0; q < best->mask.size() && shown < 12; ++q)
                if (best->mask[q] != 0 && std::memcmp(img + 16 * q, best->im.image.data() + 16 * q, 16) != 0) {
                    const auto* a = reinterpret_cast<const std::uint32_t*>(img + 16 * q);
                    const auto* b = reinterpret_cast<const std::uint32_t*>(best->im.image.data() + 16 * q);
                    std::fprintf(stderr, " q%zx %08x %08x %08x %08x / %08x %08x %08x %08x;", q, a[0], a[1], a[2], a[3], b[0], b[1], b[2], b[3]);
                    ++shown;
                }
        }
        std::fprintf(stderr, "\n");
    }
    const std::uint64_t n = g_tf_found + g_tf_missed;
    if ((n & (n - 1)) == 0 && n >= 16)
        std::fprintf(stderr, "[mrp-assets] %llu distinct tfrag images (of %llu records): %llu exported, %llu not\n", static_cast<unsigned long long>(n),
                     static_cast<unsigned long long>(g_tf_records.load()), static_cast<unsigned long long>(g_tf_found.load()), static_cast<unsigned long long>(g_tf_missed.load()));
}

// a template's key as formats::tie_packet_key makes it (vertices; with `strips`, its plan's strips too)
std::uint64_t template_key(const TieTemplate& t, bool strips) {
    formats::TieClassPacket p;
    for (const TieVertex& v : t.verts) {
        formats::TieClassVertex x;
        std::memcpy(x.pos, v.pos, 16);
        std::memcpy(x.delta, v.delta, 16);
        std::memcpy(x.stq, v.stq, 16);
        x.morph = static_cast<std::uint8_t>(v.morph);
        p.verts.push_back(x);
    }
    if (strips)
        for (const TieStrip& s : t.plan.strips) {
            formats::TieClassStrip st;
            st.vidx.assign(t.plan.vidx.begin() + s.first, t.plan.vidx.begin() + s.first + s.n);
            p.strips.push_back(std::move(st));
        }
    return formats::tie_packet_key(p);
}

void on_tie(const TieTemplate& t) {
    if (t.moby) return;
    const bool full = t.plan.ok && g_ties.count(template_key(t, true)) != 0;
    const bool verts = g_tie_verts.count(template_key(t, false)) != 0;
    if (full) ++g_tie_found;
    else if (verts) {
        if (++g_tie_verts_only <= 3) {
            std::fprintf(stderr, "[mrp-assets] a template found by its vertices only (its plan %s, %zu strips):", t.plan.ok ? "made" : "not made", t.plan.strips.size());
            for (const TieStrip& s : t.plan.strips) {
                std::fprintf(stderr, " [");
                for (std::uint32_t k = s.first; k < s.first + s.n; ++k) std::fprintf(stderr, " %u", t.plan.vidx[k]);
                std::fprintf(stderr, " ]");
            }
            std::fprintf(stderr, "\n  exported:");
            for (const auto& s : g_by_verts[template_key(t, false)].strips) {
                std::fprintf(stderr, " [tag %u:", s.tag);
                for (const auto i : s.vidx) std::fprintf(stderr, " %u", i);
                std::fprintf(stderr, " ]");
            }
            std::fprintf(stderr, "\n");
        }
    }
    else if (++g_tie_missed <= 8) std::fprintf(stderr, "[mrp-assets] a tie template (%zu vertices) is none of the exported packets\n", t.verts.size());
    const std::uint64_t n = g_tie_found + g_tie_verts_only + g_tie_missed;
    if ((n & (n - 1)) == 0 && n >= 8)
        std::fprintf(stderr, "[mrp-assets] %llu tie templates: %llu exported (vertices and strips), %llu by their vertices only, %llu not\n",
                     static_cast<unsigned long long>(n), static_cast<unsigned long long>(g_tie_found.load()), static_cast<unsigned long long>(g_tie_verts_only.load()),
                     static_cast<unsigned long long>(g_tie_missed.load()));
}

std::uint64_t image_hash(int w, int h, const std::uint32_t* px, std::size_t n) {
    std::uint64_t k = 0xcbf29ce484222325ull ^ (static_cast<std::uint64_t>(w) << 32 | static_cast<std::uint32_t>(h));
    for (std::size_t i = 0; i < n; ++i) k = (k ^ px[i]) * 0x100000001b3ull;
    return k;
}

void load(const std::string& dir) {
    std::size_t n = 0;
    for (int l = 0; l <= 26; ++l)
        for (const char* kind : {"tfrag", "moby", "tie", "shrub"}) {
            std::vector<formats::Texture> tex;
            std::string error;
            const auto path = std::filesystem::path(dir) / ("level" + std::to_string(l)) / (std::string("textures_") + kind + ".mrpt");
            if (!formats::read_textures(path.string(), tex, error)) continue;
            for (const formats::Texture& t : tex)
                for (std::size_t m = 0; m < t.mips.size(); ++m) {
                    const int w = t.width >> m, h = t.height >> m;
                    std::vector<std::uint32_t> px(t.mips[m].size());
                    for (std::size_t i = 0; i < px.size(); ++i) px[i] = t.palette[t.mips[m][i]];
                    g_known.insert(image_hash(w, h, px.data(), px.size()));
                    g_sizes.emplace(w, h);
                    ++n;
                }
        }
    std::fprintf(stderr, "[mrp-assets] %zu exported images (%zu distinct) from %s\n", n, g_known.size(), dir.c_str());
    std::size_t np = 0;
    for (int l = 0; l <= 26; ++l) {
        formats::World w;
        std::string error;
        if (!formats::read_world((std::filesystem::path(dir) / ("level" + std::to_string(l)) / "world.mrpw").string(), w, error)) continue;
        auto add = [&](const formats::TieClassPacket& p) {
            g_ties.insert(formats::tie_packet_key(p));
            formats::TieClassPacket v = p;
            v.strips.clear();
            g_tie_verts.insert(formats::tie_packet_key(v));
            g_by_verts.emplace(formats::tie_packet_key(v), p);
            ++np;
        };
        for (const auto& t : w.ties)
            for (const auto& lod : t.lods)
                for (const auto& p : lod) add(p);
        for (const auto& c : w.shrubs)
            for (const auto& p : c.packets) add(p);
        for (const auto& t : w.tfrags)
            for (int lod = 0; lod < 3; ++lod) {
                TfragCandidate c;
                mrp::tfrag_image(t, lod, c.im);
                if (c.im.written.size() < 5) continue;
                c.mask = c.im.written;
                for (std::size_t q = 5; q <= 8 && q < c.mask.size(); ++q) c.mask[q] = 0;
                const auto& l = t.lods[static_cast<std::size_t>(lod)];
                for (std::uint32_t i = 0; i < l.colour_count; ++i)
                    if (l.colour_addr + 2u * i < c.mask.size()) c.mask[l.colour_addr + 2u * i] = 0;
                // the texture prims' quadwords (5 a texture: the game writes their VRAM addresses): where the image holds the data's
                const std::size_t tex = static_cast<std::size_t>(t.header[0x1c] | t.header[0x1d] << 8);
                for (std::size_t k = 0; k < t.textures.size(); ++k)
                    for (std::size_t r = 0; r < 5; ++r) {
                        const std::size_t d = tex + 0x50 * k + 16 * r;
                        if (d + 16 > t.data.size()) continue;
                        for (std::size_t q = 0; q < c.mask.size(); ++q)
                            if (c.mask[q] != 0 && std::memcmp(c.im.image.data() + 16 * q, t.data.data() + d, 16) == 0) c.mask[q] = 0;
                    }
                g_tfrags[hash_q(c.im.image.data(), 5 * 16)].push_back(std::move(c));
            }
    }
    std::fprintf(stderr, "[mrp-assets] %zu exported tie and shrub packets\n", np);
}

void on_decode(std::uint64_t tex0, const gs::TexImage& img) {
    const std::uint32_t psm = (tex0 >> 20) & 0x3f, cpsm = (tex0 >> 51) & 0xf, csm = (tex0 >> 55) & 1;
    if (psm != 0x13 || cpsm != 0 || csm != 0) return;
    const std::uint64_t k = image_hash(img.w, img.h, img.px.data(), img.px.size());
    std::lock_guard<std::mutex> lock(g_mu);
    if (!g_seen.insert(k).second) return;
    if (g_known.count(k) != 0) {
        ++g_found;
    } else if (g_sizes.count({img.w, img.h}) != 0) {
        if (++g_missed <= 12) std::fprintf(stderr, "[mrp-assets] a %dx%d T8 texture (TEX0 %016llx) is none of the exported\n", img.w, img.h, static_cast<unsigned long long>(tex0));
        // (RAC2_MRP_ASSET_MISSES=<dir>: those images as files, for study: w, h, then the RGBA pixels)
        static const char* const misses = std::getenv("RAC2_MRP_ASSET_MISSES");
        if (misses != nullptr && g_missed <= 400) {
            const std::string path = std::string(misses) + "/miss_" + std::to_string(g_missed.load()) + ".bin";
            if (std::FILE* f = std::fopen(path.c_str(), "wb")) {
                const std::uint32_t wh[4] = {static_cast<std::uint32_t>(img.w), static_cast<std::uint32_t>(img.h), static_cast<std::uint32_t>(tex0), static_cast<std::uint32_t>(tex0 >> 32)};
                std::fwrite(wh, 4, 4, f);
                std::fwrite(img.px.data(), 4, img.px.size(), f);
                std::fclose(f);
            }
        }
    } else {
        ++g_other;
    }
    const std::uint64_t t = g_found + g_missed + g_other;
    if ((t & (t - 1)) == 0 && t >= 16)
        std::fprintf(stderr, "[mrp-assets] %llu distinct T8 textures decoded: %llu exported, %llu of an exported size not, %llu of other sizes\n",
                     static_cast<unsigned long long>(t), static_cast<unsigned long long>(g_found.load()), static_cast<unsigned long long>(g_missed.load()),
                     static_cast<unsigned long long>(g_other.load()));
}

}  // namespace

// (rc_gpu's start) the check on, from RAC2_MRP_ASSET_CHECK
void asset_check_start() {
    const char* dir = std::getenv("RAC2_MRP_ASSET_CHECK");
    if (dir == nullptr || *dir == 0) return;
    load(dir);
    gs::set_decode_hook(on_decode);
    g_tie_intern_hook = on_tie;
    g_tfrag_record_hook = on_tfrag;
}

}  // namespace rac2::mrp
