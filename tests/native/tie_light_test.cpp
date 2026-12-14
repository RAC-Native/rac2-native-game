// The ties' table of colours (src/native/tie_light.h): what a frame sends, applied to a copy of the table, keeps the copy equal.
#include "native/tie_light.h"

#include <cstdio>
#include <utility>

using namespace rac2::native;

static int bad = 0;
static void expect(bool ok, const char* what) {
    if (!ok) ++bad, std::printf("not so: %s\n", what);
}

int main() {
    TieColours a;  // two own, three mixes
    a.count = 2;
    a.mixes = {{{0, 0, 0, 0}}, {{0, 0, 1, 1}}, {{511, 511, 511, 511}}};
    TieColours b;
    b.count = 1;
    b.mixes = {{{0, 0, 0, 0}}};
    TieLight l;
    expect(l.add(a) == 0 && l.add(a) == 3 && l.add(b) == 6 && l.table().size() == 7, "the instances' places");
    std::vector<uint32_t> copy = l.table();
    const auto send = [&] {
        TieLight::Changes c = l.take(), moved = std::move(c);
        for (const auto& r : moved.relit)
            for (size_t i = 0; i < r.rgba.size(); ++i) copy[r.first + i] = r.rgba[i];
        expect(copy == l.table(), "the copy is the table");
        return moved.relit.size();
    };
    const uint32_t two[] = {0x80000010, 0x80000020}, one[] = {0x80405060}, special = 0x80112233, other = 0x80112234;
    expect(send() == 0, "nothing lit, nothing sent");
    expect(l.light(0, two, &special) && l.light(1, two, nullptr), "lit the first time");
    expect(send() == 1, "neighbours go together");
    expect(copy[1] == 0x80000018 && copy[2] == special && copy[5] == 0, "the mixes");
    expect(!l.light(0, two, &special) && send() == 0, "the same light sends nothing");
    expect(l.light(0, two, &other) && l.light(2, one, nullptr) && send() == 2, "apart, two pieces");
    expect(l.light(0, two, nullptr) && send() == 1 && copy[2] == 0, "its special colour gone");
    expect(!l.light(0, one, nullptr) && !l.light(9, one, nullptr), "what does not fit is refused");
    std::printf(bad == 0 ? "ok\n" : "FAILED\n");
    return bad != 0;
}
