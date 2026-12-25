// src/game/render/template_cache.h: what is in use is not made again, what is not goes, the bytes told are those held.
#include "game/render/template_cache.h"

#include <cstdio>

namespace {
int g_live = 0;
struct Thing {
    int v;
    std::size_t own;
    explicit Thing(int x, std::size_t o = 100) : v(x), own(o) { ++g_live; }
    ~Thing() { --g_live; }
    std::size_t bytes() const { return own; }
};
int g_bad = 0;
void check(bool ok, const char* what) {
    std::printf("%s: %s\n", ok ? "ok" : "WRONG", what);
    if (!ok) ++g_bad;
}
}  // namespace

int main() {
    constexpr std::size_t kMost = 1000;
    {
        rac2::game::TemplateCache<int, Thing> c(kMost);
        // a frame draws the same 200 things and 7 new ones, for a long time
        int made = 0;
        std::size_t most = 0;
        for (int frame = 0; frame < 5000; ++frame) {
            for (int i = 0; i < 200; ++i)
                if (c.find(i) == nullptr) c.put(i, std::make_unique<Thing>(i)), ++made;
            for (int i = 0; i < 7; ++i) c.put(1000 + frame * 7 + i, std::make_unique<Thing>(0));
            most = std::max(most, c.size());
        }
        check(made == 200, "what each frame draws is made once");
        check(most <= kMost, "never more than the limit");
        check(static_cast<int>(c.size()) == g_live, "those dropped are freed");
        check(c.bytes() == c.size() * (sizeof(Thing) + 100), "the bytes are those held");
        check(c.find(3) != nullptr && c.find(3)->v == 3, "each under its key");
        const std::size_t n = c.size(), b = c.bytes();
        const Thing& t = c.put(3, std::make_unique<Thing>(33, 50));
        check(t.v == 33 && c.find(3) == &t && c.size() == n && c.bytes() == b - 50, "one put in another's place");
    }
    check(g_live == 0, "nothing left");
    std::puts(g_bad == 0 ? "passed" : "FAILED");
    return g_bad != 0;
}
