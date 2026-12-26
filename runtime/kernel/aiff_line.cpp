#include <runtime/kernel/aiff_line.h>
#include <runtime/kernel/disc.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>

namespace rac2 {

namespace {
constexpr uint32_t kSector = 2048, kVagHeader = 0x30, kBlock = 28;  // (samples a block of 16 bytes)

uint32_t be16(const uint8_t* p) { return uint32_t{p[0]} << 8 | p[1]; }
uint32_t be32(const uint8_t* p) { return be16(p) << 16 | be16(p + 2); }
void put32(uint8_t* p, uint32_t v) {
    for (int i = 0; i < 4; ++i) p[i] = static_cast<uint8_t>(v >> (24 - 8 * i));
}

// AIFF's rate, an 80-bit float: a whole number of Hz, or 0
uint32_t aiff_rate(const uint8_t* p) {
    const int exponent = static_cast<int>(be16(p)) - 16383;
    if (exponent < 0 || exponent > 31) return 0;
    return be32(p + 2) >> (31 - exponent);
}

// The SPU2's ADPCM: 16 bytes for 28 samples, each block with the filter and the shift of least error, against what the decoder
// will have in its two samples before
void adpcm_encode(const std::vector<int16_t>& pcm, uint8_t* out) {
    constexpr int kFilters[5][2] = {{0, 0}, {60, 0}, {115, -52}, {98, -55}, {122, -60}};
    int32_t before1 = 0, before2 = 0;
    for (size_t b = 0; b + kBlock <= pcm.size(); b += kBlock, out += 16) {
        int64_t best = -1;
        int32_t best1 = 0, best2 = 0;
        for (int f = 0; f < 5; ++f) {
            const auto predict = [&](int32_t p1, int32_t p2) { return ((p1 * kFilters[f][0]) >> 6) + ((p2 * kFilters[f][1]) >> 6); };
            // (the shift that holds the largest difference, by the samples themselves; the ones beside it are tried too)
            int32_t p1 = before1, p2 = before2, peak = 0;
            for (size_t i = 0; i < kBlock; ++i) {
                peak = std::max(peak, std::abs(pcm[b + i] - predict(p1, p2)));
                p2 = p1;
                p1 = pcm[b + i];
            }
            int fits = 12;
            while (fits > 0 && (7 << (12 - fits)) < peak) --fits;
            for (int shift = std::max(0, fits - 1); shift <= std::min(12, fits + 1); ++shift) {
                uint8_t nibbles[kBlock];
                int64_t error = 0;
                p1 = before1;
                p2 = before2;
                const int32_t step = 4096 >> shift;
                for (size_t i = 0; i < kBlock; ++i) {
                    const int32_t want = pcm[b + i], guess = predict(p1, p2), d = want - guess;
                    const int32_t q = std::clamp((d + (d < 0 ? -step : step) / 2) / step, -8, 7);
                    const int32_t got = std::clamp(q * step + guess, -32768, 32767);
                    error += int64_t{want - got} * (want - got);
                    nibbles[i] = static_cast<uint8_t>(q & 15);
                    p2 = p1;
                    p1 = got;
                }
                if (best >= 0 && error >= best) continue;
                best = error;
                best1 = p1;
                best2 = p2;
                out[0] = static_cast<uint8_t>(f << 4 | shift);
                out[1] = 0;
                for (size_t i = 0; i < kBlock; i += 2) out[2 + i / 2] = static_cast<uint8_t>(nibbles[i] | nibbles[i + 1] << 4);
            }
        }
        before1 = best1;
        before2 = best2;
    }
}

bool (*g_wanted)() = nullptr;
AiffLineRead g_read = nullptr;

// The lines met, by their first sector: each a VAG in whole sectors (empty: an AIFF file that is not converted)
std::mutex g_m;
std::map<uint32_t, std::vector<uint8_t>> g_lines;

bool is_aiff(const uint8_t* p) { return std::memcmp(p, "FORM", 4) == 0 && std::memcmp(p + 8, "AIFF", 4) == 0; }

std::vector<uint8_t> make_line(uint32_t lba, uint32_t form) {
    constexpr uint32_t kLongest = 8 << 20;  // (over a minute and a half)
    if (g_read == nullptr || form > kLongest) return {};
    const uint32_t sectors = (form + 8 + kSector - 1) / kSector;
    std::vector<uint8_t> place(size_t{sectors} * kSector);
    if (!g_read(lba, sectors, place.data())) return {};
    disc_mods_after_read(lba, place.size(), place.data());
    std::vector<uint8_t> vag = aiff_to_vag(place.data(), place.size());
    if (vag.empty()) return {};
    std::fprintf(stderr, "[disc] Joba's announcer: the line at sector 0x%x made from its AIFF file, %zu bytes\n", lba, vag.size());
    vag.resize((vag.size() + kSector - 1) / kSector * kSector);
    return vag;
}
}  // namespace

std::vector<uint8_t> aiff_to_vag(const uint8_t* file, size_t size) {
    if (size < 12 || std::memcmp(file, "FORM", 4) != 0 || std::memcmp(file + 8, "AIFF", 4) != 0) return {};
    const uint64_t end = std::min<uint64_t>(size, uint64_t{8} + be32(file + 4));
    uint32_t frames = 0, rate = 0;
    const uint8_t* samples = nullptr;
    uint64_t held = 0;  // (bytes of samples)
    for (uint64_t at = 12; at + 8 <= end;) {
        const uint8_t* chunk = file + at + 8;
        const uint64_t n = be32(file + at + 4);
        if (at + 8 + n > end) return {};
        if (std::memcmp(file + at, "COMM", 4) == 0) {
            if (n < 18 || be16(chunk) != 1 || be16(chunk + 6) != 16) return {};
            frames = be32(chunk + 2);
            rate = aiff_rate(chunk + 8);
        } else if (std::memcmp(file + at, "SSND", 4) == 0) {
            if (n < 8 || be32(chunk) > n - 8) return {};
            samples = chunk + 8 + be32(chunk);
            held = n - 8 - be32(chunk);
        }
        at += 8 + n + (n & 1);
    }
    if (samples == nullptr || frames == 0 || uint64_t{frames} * 2 > held || rate < 4000 || rate > 48000) return {};

    std::vector<int16_t> pcm((size_t{frames} + kBlock - 1) / kBlock * kBlock);  // (the last block ends in silence)
    for (size_t i = 0; i < frames; ++i) pcm[i] = static_cast<int16_t>(be16(samples + 2 * i));
    std::vector<uint8_t> vag(kVagHeader + pcm.size() / kBlock * 16);
    std::memcpy(vag.data(), "VAGp", 4);
    put32(&vag[0x4], 0x20);
    put32(&vag[0xc], static_cast<uint32_t>(vag.size() - kVagHeader));
    put32(&vag[0x10], rate);
    adpcm_encode(pcm, vag.data() + kVagHeader);
    return vag;
}

void aiff_line_set(bool (*wanted)(), AiffLineRead read) {
    g_wanted = wanted;
    g_read = read;
}

void aiff_line_after_read(uint32_t lba, uint64_t bytes, uint8_t* dst) {
    if (g_wanted == nullptr || !g_wanted()) return;
    const std::scoped_lock lock(g_m);
    for (uint64_t at = 0; at + 12 <= bytes; at += kSector) {
        const uint32_t sector = lba + static_cast<uint32_t>(at / kSector);
        if (is_aiff(dst + at) && g_lines.find(sector) == g_lines.end()) g_lines.emplace(sector, make_line(sector, be32(dst + at + 4)));
    }
    const uint64_t start = uint64_t{lba} * kSector, end = start + bytes;
    for (const auto& [sector, vag] : g_lines) {
        const uint64_t place = uint64_t{sector} * kSector;
        const uint64_t from = std::max(start, place), to = std::min(end, place + vag.size());
        if (from < to) std::memcpy(dst + (from - start), vag.data() + (from - place), to - from);
    }
}

}  // namespace rac2
