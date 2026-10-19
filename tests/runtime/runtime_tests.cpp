// Host checks of the hardware layer on this machine: the game frame's coroutine (ADR 0012) and the EE's
// float rounding (ADR 0011), which the platform layer must carry into the coroutine. No game data.
#include <runtime/ee/ee_thread.h>
#include <runtime/ee/ps2_fpu.h>

#include <cstdio>
#include <cstring>

namespace {
int g_fail = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++g_fail; } } while (0)

std::uint32_t bits(float f) { std::uint32_t u; std::memcpy(&u, &f, 4); return u; }

// volatile: computed at run time, under the thread's rounding mode
volatile float g_a = 1.0f, g_b = 3.0f, g_tenth = 0.1f;

float vendor_open() {  // the Vendor's opening: 0.1 added while below 1 (docs: decisions 11)
    float v = 0.0f;
    while (v < 1.0f) v += g_tenth;
    return v;
}
}  // namespace

int main() {
    // round to nearest first: 0.1 x 11 stops at 1.0000001
    const float nearest = vendor_open();
    rac2::ps2fpu::enter_ee_rounding();
    const float chop = vendor_open();
    CHECK(bits(chop) == bits(1.0999998f));
    CHECK(bits(nearest) != bits(chop));
    // a denormal result is zero (FTZ)
    volatile float tiny = 1e-38f;
    volatile float half = tiny * 0.01f;
    CHECK(half == 0.0f);
    // the divide rounds to nearest (DIV.S): 1/3 = 0x3eaaaaab, truncated 0x3eaaaaaa
    CHECK(bits(g_a / g_b) == 0x3eaaaaaau);
    CHECK(bits(rac2::ps2fpu::div_nearest(static_cast<float>(g_a), static_cast<float>(g_b))) == 0x3eaaaaabu);

    // the coroutine: a loop that waits for vsyncs runs one host frame per wait, with the EE's rounding
    int frames = 0;
    float inside = 0.0f;
    auto game = [&] {
        for (int i = 0; i < 3; ++i) {
            ++frames;
            rac2::ee_thread_vsync(rac2::EeVsyncFrame::Kicked);
        }
        inside = vendor_open();
    };
    int host_frames = 0;
    bool done = false;
    while (!done && host_frames < 10) {
        done = rac2::ee_thread_run(game);
        ++host_frames;
        CHECK(frames == (done ? 3 : host_frames));
    }
    CHECK(done && host_frames == 4);
    CHECK(bits(inside) == bits(1.0999998f));
    // run again (a new start of the coroutine)
    frames = 0;
    host_frames = 0;
    done = false;
    while (!done && host_frames < 10) { done = rac2::ee_thread_run(game); ++host_frames; }
    CHECK(done && host_frames == 4 && frames == 3);

    std::printf(g_fail == 0 ? "runtime_tests: all passed\n" : "runtime_tests: %d failed\n", g_fail);
    return g_fail == 0 ? 0 : 1;
}
