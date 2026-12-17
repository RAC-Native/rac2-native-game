// (testing, RAC2_MRP_ASSET_CHECK=<dir>) The MRP's exported assets (docs/formats/level-core.md, `rac2-extract export`) against
// the game's: the textures (every T8 or 8H texture with a CT32 CLUT the GS replica decodes is looked for, by content, among the
// exported ones (each mip of each texture of every level, its indices through its palette). The counts on stderr:
// those found, those not -- a texture the levels' data does not hold (the HUD's, the fonts', the effects', the
// frame's) is not, but one of an exported size that is not found is reported); the tie and shrub templates the hand ports
// intern; the tfrag records' images; the mobys' skinning parts and drawn chunks (docs/formats/level-core.md).
#include <runtime/gs/gs_emu.h>

#include <formats/mrp_textures.h>
#include <formats/mrp_world.h>
#include <formats/mrp_mobys.h>
#include <formats/sky.h>
#include <runtime/mrp/moby_mrp.h>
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
std::unordered_set<std::uint64_t> g_armor_tex;      // (the armors')
std::atomic<std::uint64_t> g_armor_found{0};
std::unordered_set<std::uint64_t> g_sky_tex;        // (the skies')
std::atomic<std::uint64_t> g_sky_found{0};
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

// the exported mobys: their packets' vertex data (by length and content), their chunks' index blocks (the VIF list's V4-8
// UNPACK as VU1 memory holds it, by its first three quadwords)
std::unordered_set<std::uint64_t> g_vdata;
std::unordered_map<std::uint64_t, std::vector<std::vector<std::uint32_t>>> g_index_blocks;
std::atomic<std::uint64_t> g_part_found{0}, g_part_missed{0}, g_chunk_found{0}, g_chunk_missed{0};
std::set<std::uint64_t> g_part_seen, g_chunk_seen;

void add_moby_packet(const formats::MobyPacket& p) {
    g_vdata.insert(hash_q(p.vdata.data(), p.vdata.size()) ^ p.vdata.size());
    // the list: its V4-8 UNPACK (0x6e / 0x7e masked), each byte a lane (sign-extended, or not with USN)
    for (std::size_t i = 0; i + 4 <= p.vif.size();) {
        std::uint32_t code;
        std::memcpy(&code, p.vif.data() + i, 4);
        i += 4;
        const std::uint32_t cmd = (code >> 24) & 0x7f;
        if (cmd < 0x60) continue;
        static const std::uint8_t kSize[16] = {4, 2, 1, 0, 8, 4, 2, 0, 12, 6, 3, 0, 16, 8, 4, 2};
        const std::uint32_t num = ((code >> 16) & 0xff) == 0 ? 256 : (code >> 16) & 0xff;
        const std::size_t nb = (kSize[cmd & 0xf] * num + 3) / 4 * 4;
        if ((cmd & 0x6f) == 0x6e && i + nb <= p.vif.size()) {
            const bool usn = ((code >> 14) & 1) != 0;
            std::vector<std::uint32_t> q(num * 4);
            for (std::size_t k = 0; k < num * 4; ++k) {
                const std::uint8_t v = p.vif[i + k];
                q[k] = usn ? v : static_cast<std::uint32_t>(static_cast<std::int32_t>(static_cast<std::int8_t>(v)));
            }
            if (num >= 3) g_index_blocks[hash_q(reinterpret_cast<const std::uint8_t*>(q.data()), 48)].push_back(std::move(q));
        }
        i += nb;
    }
}

void report_mobys() {
    std::fprintf(stderr, "[mrp-assets] mobys: %llu distinct skinning parts (%llu exported, %llu not), %llu distinct chunks (%llu exported index blocks, %llu not)\n",
                 static_cast<unsigned long long>(g_part_found + g_part_missed), static_cast<unsigned long long>(g_part_found.load()),
                 static_cast<unsigned long long>(g_part_missed.load()), static_cast<unsigned long long>(g_chunk_found + g_chunk_missed),
                 static_cast<unsigned long long>(g_chunk_found.load()), static_cast<unsigned long long>(g_chunk_missed.load()));
}

void on_part(const std::uint8_t* vd, std::uint32_t qwc) {
    const std::uint64_t k = hash_q(vd, 16u * qwc) ^ (16u * qwc);
    {
        std::lock_guard<std::mutex> lock(g_mu);
        if (!g_part_seen.insert(k).second) return;
    }
    if (g_vdata.count(k) != 0) ++g_part_found;
    else if (++g_part_missed <= 200) {
        std::uint16_t h[8];
        std::memcpy(h, vd, 16);
        std::fprintf(stderr, "[mrp-assets] a skinning part (%u quadwords; header %u %u %u %u %u %u %u %u) is none of the exported\n", qwc, h[0], h[1], h[2], h[3], h[4], h[5], h[6], h[7]);
        if (const char* dir = std::getenv("RAC2_MRP_ASSET_MISSES")) {
            const std::string path = std::string(dir) + "/part_" + std::to_string(g_part_missed.load()) + ".bin";
            if (std::FILE* f = std::fopen(path.c_str(), "wb")) {
                std::fwrite(vd, 16, qwc, f);
                std::fclose(f);
            }
        }
    }
    const std::uint64_t n = g_part_found + g_part_missed;
    if ((n & (n - 1)) == 0 && n >= 16) report_mobys();
}

void on_chunk(const std::uint8_t* mem, std::uint32_t b) {
    std::uint8_t head[48];
    for (std::uint32_t q = 0; q < 3; ++q) std::memcpy(head + 16 * q, mem + ((b + 657 + q) & 0x3ff) * 16, 16);
    const std::uint64_t k = hash_q(head, 48);
    bool found = false;
    std::uint64_t whole = k;
    auto it = g_index_blocks.find(k);
    if (it != g_index_blocks.end())
        for (const auto& blk : it->second) {
            bool same = true;
            for (std::size_t q = 0; q < blk.size() / 4 && same; ++q)
                same = std::memcmp(mem + ((b + 657 + q) & 0x3ff) * 16, &blk[4 * q], 16) == 0;
            if (same) {
                found = true;
                whole = k ^ blk.size();
                break;
            }
        }
    {
        std::lock_guard<std::mutex> lock(g_mu);
        if (!g_chunk_seen.insert(whole ^ (found ? 1 : 0)).second) return;
    }
    if (found) ++g_chunk_found;
    else ++g_chunk_missed;
    const std::uint64_t n = g_chunk_found + g_chunk_missed;
    if ((n & (n - 1)) == 0 && n >= 16) report_mobys();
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
        for (const char* kind : {"tfrag", "moby", "tie", "shrub", "particle", "effect"}) {
            std::vector<formats::Texture> tex;
            std::string error;
            const auto path = std::filesystem::path(dir) / ("level" + std::to_string(l)) / (std::string("textures_") + kind + ".mrpt");
            if (!formats::read_textures(path.string(), tex, error)) continue;
            for (const formats::Texture& t : tex)
                for (std::size_t m = 0; m < t.mips.size(); ++m) {
                    const int w = t.width >> m, h = t.height >> m;
                    std::vector<std::uint32_t> px(t.mips[m].size());
                    for (std::size_t i = 0; i < px.size(); ++i) px[i] = formats::palette_colour(t, t.mips[m][i]);
                    g_known.insert(image_hash(w, h, px.data(), px.size()));
                    g_sizes.emplace(w, h);
                    ++n;
                }
        }
    std::fprintf(stderr, "[mrp-assets] %zu exported images (%zu distinct) from %s\n", n, g_known.size(), dir.c_str());
    {  // the hero's armors and gadgets
        std::vector<formats::MobyClass> mobys;
        std::string error;
        for (int k = 0; k < 64; ++k)
            if (formats::read_mobys((std::filesystem::path(dir) / "armor" / ("armor" + std::to_string(k) + ".mrpm")).string(), mobys, error))
                for (const auto& m : mobys)
                    for (const auto& p : m.packets) add_moby_packet(p);
        if (formats::read_mobys((std::filesystem::path(dir) / "gadgets" / "gadgets.mrpm").string(), mobys, error))
            for (const auto& m : mobys)
                for (const auto& p : m.packets) add_moby_packet(p);
        for (int k = 0; k < 64; ++k) {  // (the armors' textures, as the level's are)
            std::vector<formats::Texture> tex;
            if (!formats::read_textures((std::filesystem::path(dir) / "armor" / ("textures_armor" + std::to_string(k) + ".mrpt")).string(), tex, error)) continue;
            for (const formats::Texture& t : tex)
                for (std::size_t m = 0; m < t.mips.size(); ++m) {
                    std::vector<std::uint32_t> px(t.mips[m].size());
                    for (std::size_t i = 0; i < px.size(); ++i) px[i] = formats::palette_colour(t, t.mips[m][i]);
                    g_known.insert(image_hash(t.width >> m, t.height >> m, px.data(), px.size()));
                    g_armor_tex.insert(image_hash(t.width >> m, t.height >> m, px.data(), px.size()));
                    g_sizes.emplace(t.width >> m, t.height >> m);
                }
        }
    }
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
        formats::Sky sky;
        if (formats::read_sky((std::filesystem::path(dir) / ("level" + std::to_string(l)) / "sky.mrps").string(), sky, error))
            for (const formats::Texture& t : sky.textures) {
                std::vector<std::uint32_t> px(t.mips[0].size());
                for (std::size_t i = 0; i < px.size(); ++i) px[i] = formats::palette_colour(t, t.mips[0][i]);
                const std::uint64_t h = image_hash(t.width, t.height, px.data(), px.size());
                g_known.insert(h);
                g_sky_tex.insert(h);
                g_sizes.emplace(t.width, t.height);
            }
        std::vector<formats::MobyClass> mobys;
        if (formats::read_mobys((std::filesystem::path(dir) / ("level" + std::to_string(l)) / "mobys.mrpm").string(), mobys, error))
            for (const auto& m : mobys)
                for (const auto& p : m.packets) add_moby_packet(p);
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
    if ((psm != 0x13 && psm != 0x1b) || cpsm != 0 || csm != 0) {  // (T8, or 8H: T8 in the upper byte of 32-bit words)
        static std::set<std::uint32_t> kinds;
        std::lock_guard<std::mutex> lock(g_mu);
        if (kinds.insert(psm | cpsm << 8 | csm << 16).second) std::fprintf(stderr, "[mrp-assets] (decodes of PSM %x CPSM %x CSM %u not checked)\n", psm, cpsm, csm);
        return;
    }
    const std::uint64_t k = image_hash(img.w, img.h, img.px.data(), img.px.size());
    std::lock_guard<std::mutex> lock(g_mu);
    if (!g_seen.insert(k).second) return;
    if (g_known.count(k) != 0) {
        ++g_found;
        if (g_sky_tex.count(k) != 0 && ++g_sky_found <= 8) std::fprintf(stderr, "[mrp-assets] a sky texture decoded (%dx%d)\n", img.w, img.h);
        if (g_armor_tex.count(k) != 0 && ++g_armor_found <= 4) std::fprintf(stderr, "[mrp-assets] an armor texture decoded (%dx%d)\n", img.w, img.h);
    } else if (g_sizes.count({img.w, img.h}) != 0) {
        if (++g_missed <= 12) std::fprintf(stderr, "[mrp-assets] a %dx%d T8 texture (TEX0 %016llx) is none of the exported\n", img.w, img.h, static_cast<unsigned long long>(tex0));
        // (RAC2_MRP_ASSET_MISSES=<dir>: those images as files, for study: w, h, then the RGBA pixels)
        static const char* const misses = std::getenv("RAC2_MRP_ASSET_MISSES");
        if (misses != nullptr && g_missed <= 2000) {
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
    g_moby_part_hook = on_part;
    g_moby_chunk_hook = on_chunk;
}

}  // namespace rac2::mrp
