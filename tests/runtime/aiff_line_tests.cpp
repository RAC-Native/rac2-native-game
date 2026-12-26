// The lines that are AIFF files on the disc (runtime/kernel/aiff_line.h), on a made-up sound: no game data. What comes out is decoded
// as the SPU2 decodes it and compared with what went in.
#include <runtime/kernel/aiff_line.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <utility>
#include <vector>

using namespace rac2;

namespace {
constexpr uint32_t kSector = 2048;
int failed = 0;
void check(bool ok, const char* what) {
    if (!ok) {
        std::fprintf(stderr, "FAIL %s\n", what);
        ++failed;
    }
}
void put(std::vector<uint8_t>& b, uint32_t v, int bytes) {
    for (int i = bytes - 1; i >= 0; --i) b.push_back(static_cast<uint8_t>(v >> (8 * i)));
}
void put(std::vector<uint8_t>& b, const char* id) { b.insert(b.end(), id, id + 4); }
uint32_t be32(const uint8_t* p) { return uint32_t{p[0]} << 24 | uint32_t{p[1]} << 16 | uint32_t{p[2]} << 8 | p[3]; }

std::vector<uint8_t> aiff(const std::vector<int16_t>& pcm, uint32_t channels = 1, uint32_t bits = 16) {
    std::vector<uint8_t> b;
    put(b, "AIFF");
    put(b, "NAME");  // (a chunk of odd size: a byte of padding after it)
    put(b, 3, 4);
    put(b, 0x61626300, 4);
    put(b, "COMM");
    put(b, 18, 4);
    put(b, channels, 2);
    put(b, static_cast<uint32_t>(pcm.size()), 4);
    put(b, bits, 2);
    put(b, 0x400eac44, 4);  // 44100 as an 80-bit float
    put(b, 0, 4);
    put(b, 0, 2);
    put(b, "SSND");
    put(b, static_cast<uint32_t>(8 + 2 * pcm.size()), 4);
    put(b, 0, 4);
    put(b, 0, 4);
    for (const int16_t s : pcm) put(b, static_cast<uint16_t>(s), 2);
    std::vector<uint8_t> file;
    put(file, "FORM");
    put(file, static_cast<uint32_t>(b.size()), 4);
    file.insert(file.end(), b.begin(), b.end());
    return file;
}

// (the decoder of the engine's 989snd, src/rac/sound/989snd voice.cpp)
std::vector<int16_t> decode(const uint8_t* p, size_t bytes) {
    constexpr int kFilters[5][2] = {{0, 0}, {60, 0}, {115, -52}, {98, -55}, {122, -60}};
    std::vector<int16_t> out;
    int32_t h1 = 0, h2 = 0;
    for (size_t at = 0; at + 16 <= bytes; at += 16) {
        const int shift = p[at] & 15, filter = p[at] >> 4;
        check(shift <= 12 && filter <= 4 && p[at + 1] == 0, "a block's header");
        for (size_t i = 0; i < 28; ++i) {
            const int nibble = p[at + 2 + i / 2] >> (4 * (i & 1)) & 15;
            int32_t s = static_cast<int16_t>(nibble << 12) >> shift;
            s += (h1 * kFilters[filter][0]) >> 6;
            s += (h2 * kFilters[filter][1]) >> 6;
            s = std::clamp(s, -32768, 32767);
            h2 = h1;
            h1 = s;
            out.push_back(static_cast<int16_t>(s));
        }
    }
    return out;
}

// the disc: two files at their places, 0xee around them
constexpr uint32_t kFirst = 0x17c000, kSecond = 0x17cfd1;
std::vector<uint8_t> g_file, g_other;
bool g_on = false;
int g_reads = 0;
bool image(uint32_t lba, uint32_t sectors, void* dst) {
    ++g_reads;
    auto* d = static_cast<uint8_t*>(dst);
    for (uint64_t i = 0; i < uint64_t{sectors} * kSector; ++i) {
        d[i] = 0xee;
        for (const auto& [place, file] : {std::pair{kSecond, &g_file}, std::pair{kFirst, &g_other}}) {
            const int64_t at = (int64_t{lba} - place) * kSector + static_cast<int64_t>(i);
            if (at >= 0 && at < static_cast<int64_t>(file->size())) d[i] = (*file)[static_cast<size_t>(at)];
        }
    }
    return true;
}
std::vector<uint8_t> read(uint32_t lba, uint32_t sectors) {
    std::vector<uint8_t> b(size_t{sectors} * kSector);
    image(lba, sectors, b.data());
    --g_reads;
    aiff_line_after_read(lba, b.size(), b.data());
    return b;
}
}  // namespace

int main() {
    // as long as the disc's: a voice-like sweep, silence, full scale, noise
    std::vector<int16_t> pcm(183529);
    uint32_t noise = 1;
    for (size_t i = 0; i < pcm.size(); ++i) {
        const double t = static_cast<double>(i) / 44100.0;
        double v = 9000 * std::sin(6.283185307 * (120 + 90 * t) * t) + 4000 * std::sin(6.283185307 * 900 * t) + 900 * std::sin(6.283185307 * 5200 * t);
        if (i >= 40000 && i < 50000) v = 0;
        if (i >= 60000 && i < 61000) v = i / 50 % 2 ? 32767 : -32768;
        noise = noise * 1664525 + 1013904223;
        if (i >= 70000 && i < 80000) v += static_cast<int32_t>(noise >> 16 & 0x7ff) - 1024;
        pcm[i] = static_cast<int16_t>(std::clamp(v, -32768.0, 32767.0));
    }
    g_file = aiff(pcm);
    const std::vector<uint8_t> vag = aiff_to_vag(g_file.data(), g_file.size());
    const size_t blocks = (pcm.size() + 27) / 28;
    check(vag.size() == 0x30 + 16 * blocks, "the VAG's length");
    if (vag.size() < 0x30) return 1;
    check(std::memcmp(vag.data(), "VAGp", 4) == 0 && be32(&vag[0xc]) == 16 * blocks && be32(&vag[0x10]) == 44100, "the VAG's header");
    const std::vector<int16_t> out = decode(vag.data() + 0x30, vag.size() - 0x30);
    double signal = 0, error = 0;
    bool silent = true;
    for (size_t i = 0; i < pcm.size(); ++i) {
        if (i >= 60000 && i < 61100) continue;  // (the square wave: no ADPCM follows it closely)
        signal += pcm[i] * 1.0 * pcm[i];
        error += (out[i] - pcm[i]) * 1.0 * (out[i] - pcm[i]);
        if (i >= 40100 && i < 50000 && std::abs(out[i]) > 2) silent = false;
    }
    const double snr = 10 * std::log10(signal / error);
    std::printf("%zu samples, %zu bytes, the sound %.1f dB over the error\n", pcm.size(), vag.size(), snr);
    check(snr > 30, "the sound is not the one that went in");
    check(silent, "the silence is not silent");

    // not a file to convert
    check(aiff_to_vag(vag.data(), vag.size()).empty(), "a VAG was converted");
    check(aiff_to_vag(nullptr, 0).empty() && aiff_to_vag(g_file.data(), 40).empty(), "a file cut short was converted");
    for (const auto& other : {aiff(pcm, 2), aiff(pcm, 1, 8)}) check(aiff_to_vag(other.data(), other.size()).empty(), "two channels or 8 bits");
    std::vector<uint8_t> cut = g_file;
    cut.resize(cut.size() - 1000);
    check(aiff_to_vag(cut.data(), cut.size()).empty(), "samples past the end");

    // the reads of the disc
    g_other = aiff(std::vector<int16_t>(pcm.begin(), pcm.begin() + 30001));
    const std::vector<uint8_t> vag2 = aiff_to_vag(g_other.data(), g_other.size());
    const auto plain = [](uint32_t lba, uint32_t n) {
        std::vector<uint8_t> b(size_t{n} * kSector);
        image(lba, n, b.data());
        --g_reads;
        return b;
    };
    check(read(kSecond, 1) == plain(kSecond, 1), "changed before the start");
    aiff_line_set([] { return g_on; }, image);
    check(read(kSecond, 4) == plain(kSecond, 4) && g_reads == 0, "off: the disc's bytes changed, or the line was made");
    g_on = true;
    check(read(kSecond - 3, 3) == plain(kSecond - 3, 3) && read(kSecond + 180, 2) == plain(kSecond + 180, 2) &&
              g_reads == 0,
          "the places beside it changed");
    // a sector at a time, as the stream reads it; and one read across the place's start
    std::vector<uint8_t> got;
    for (uint32_t s = 0; s < 60; ++s) {
        const auto one = read(kSecond + s, 1);
        got.insert(got.end(), one.begin(), one.end());
    }
    check(got.size() >= vag.size() && std::memcmp(got.data(), vag.data(), vag.size()) == 0, "the line read a sector at a time");
    const auto across = read(kSecond - 1, 3);
    check(across[kSector - 1] == 0xee && std::memcmp(&across[kSector], vag.data(), 2 * kSector) == 0, "a read across the start");
    check(g_reads == 1, "the line was made more than once");
    const auto other = read(kFirst, static_cast<uint32_t>((vag2.size() + kSector - 1) / kSector));
    check(g_reads == 2 && std::memcmp(other.data(), vag2.data(), vag2.size()) == 0, "the other line, read whole");
    check(read(kSecond, 1) != plain(kSecond, 1) && read(kFirst + 1, 1) != plain(kFirst + 1, 1) && g_reads == 2, "the two lines, again");
    // one that is not converted (8 bits): as on the disc, and not tried at every read
    g_other = aiff(pcm, 1, 8);
    g_other.insert(g_other.begin(), 100 * kSector, 0xee);
    check(read(kFirst + 100, 2) == plain(kFirst + 100, 2) && read(kFirst + 100, 2) == plain(kFirst + 100, 2) && g_reads == 3, "8 bits: changed, or read again");
    g_on = false;
    check(read(kSecond, 1) == plain(kSecond, 1), "off again: the disc's bytes changed");
    if (!failed) std::puts("AIFF line tests passed");
    return failed != 0;
}
