// The MMI instructions' vector forms (runtime/recomp/rc_ops.h) against their scalar forms (mmi_reference.inc), on random
// registers and shift amounts. No game data.
#include <runtime/recomp/rc_ops.h>

#include <cstdio>
#include <random>

namespace ref {
using namespace rac2::rc;
using rac2::u128;
#include "mmi_reference.inc"
}  // namespace ref

namespace {
using rac2::rc::Ctx;
int g_fail = 0;

template <class A, class B>
void same(const char* name, A mine, B scalar, std::mt19937_64& rng) {
    for (int n = 0; n < 20000; ++n) {
        Ctx a{};
        for (auto& r : a.gpr) r = {rng(), rng()};
        // (halves and words at their limits, often)
        if (n % 4 == 0) a.gpr[1] = {0x8000800080008000ull ^ (rng() & 0x0001000100010001ull), 0x7fff7fff80000000ull};
        a.lo = {rng(), rng()};
        a.hi = {rng(), rng()};
        Ctx b = a;
        const int sa = static_cast<int>(rng() % 32);
        mine(a, 3, 1, 2, sa);
        scalar(b, 3, 1, 2, sa);
        if (a.gpr[3].lo != b.gpr[3].lo || a.gpr[3].hi != b.gpr[3].hi || a.lo.lo != b.lo.lo || a.lo.hi != b.lo.hi || a.hi.lo != b.hi.lo || a.hi.hi != b.hi.hi) {
            std::printf("FAIL %s: %016llx%016llx, scalar %016llx%016llx\n", name, static_cast<unsigned long long>(a.gpr[3].hi),
                        static_cast<unsigned long long>(a.gpr[3].lo), static_cast<unsigned long long>(b.gpr[3].hi), static_cast<unsigned long long>(b.gpr[3].lo));
            ++g_fail;
            return;
        }
    }
}
}  // namespace

#define THREE(op) same(#op, [](Ctx& c, int d, int s, int t, int) { rac2::rc::I_##op(c, d, s, t); }, [](Ctx& c, int d, int s, int t, int) { ref::I_##op(c, d, s, t); }, rng)
#define SHIFT(op) same(#op, [](Ctx& c, int d, int, int t, int sa) { rac2::rc::I_##op(c, d, t, sa); }, [](Ctx& c, int d, int, int t, int sa) { ref::I_##op(c, d, t, sa); }, rng)

int main() {
    std::mt19937_64 rng(12345);
    SHIFT(PSLLH); SHIFT(PSRLH); SHIFT(PSRAH); SHIFT(PSLLW); SHIFT(PSRLW); SHIFT(PSRAW);
    THREE(PADDW); THREE(PSUBW); THREE(PCGTW); THREE(PMAXW); THREE(PMINW); THREE(PADDH); THREE(PSUBH); THREE(PCGTH);
    THREE(PMAXH); THREE(PMINH); THREE(PADDB); THREE(PSUBB); THREE(PCEQW); THREE(PEXTLH); THREE(PEXTUH); THREE(PPACH);
    THREE(PEXTLB); THREE(PEXTUB); THREE(PPACB); THREE(PEXCH);
    std::printf(g_fail == 0 ? "mmi tests: ok\n" : "mmi tests: %d failed\n", g_fail);
    return g_fail == 0 ? 0 : 1;
}
