// The frames' way to the drawing (src/native/world_frames.h): whichever markers arrive, the colours drawn with are the table's.
#include "native/world_frames.h"

#include <cstdio>
#include <string>

using namespace rac2::native;

// `drawn`: by frame, whether its marker arrives
static bool run(const std::string& drawn, const char* what) {
    TieColours one;
    one.count = 1;
    one.mixes = {{{0, 0, 0, 0}}};
    TieLight light;
    for (int i = 0; i < 5; ++i) light.add(one);
    WorldFrames frames;
    std::vector<uint32_t> gpu = light.table();
    const auto send = [&](const TieLight::Changes& c) {
        for (const auto& r : c.relit) std::copy(r.rgba.begin(), r.rgba.end(), gpu.begin() + r.first);
    };
    bool good = true;
    for (uint32_t id = 0; id < drawn.size(); ++id) {
        const uint32_t colour[] = {0x80000000u + id + 1};
        light.light(id % 5, colour, nullptr);
        WorldFrame f;
        f.id = id;
        f.zones = {static_cast<uint8_t>(id)};
        frames.put(std::move(f), light);
        if (drawn[id] != '1') continue;
        const auto p = frames.prepare(id);
        if (!p) return std::printf("%s: frame %u is not there\n", what, id), false;
        for (const auto& c : p->before) send(c);
        send(p->frame.changes);
        good = good && gpu == light.table() && p->frame.view.zones.size() == 1 && p->frame.view.zones[0] == static_cast<uint8_t>(id);
        good = good && !frames.prepare(id);  // (once)
    }
    if (!good) std::printf("%s: the colours are not the table's\n", what);
    return good;
}

int main() {
    bool good = run("111111111", "every frame");
    good = run("1001011", "some dropped") && good;
    good = run("1" + std::string(40, '0') + "101", "a long time without drawing") && good;
    std::printf(good ? "ok\n" : "FAILED\n");
    return !good;
}
