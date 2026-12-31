// Options > Advanced > Buy All Ammo (docs/graphics.md): an entry of ours in the middle of the vendor's list, where the game opens it, that buys the ammo
// every weapon of the list lacks. The hooks are tools/recomp/fixes.py's `_vendor`; the game's side of it is its own: the host
// buys all but one round, the game's purchase buys that one, and with it come its thanks, its sound and the list made again.
#include <runtime/recomp/rc_game.h>
#include <runtime/recomp/rc_menu_pointer.h>
#include <runtime/recomp/rc_ops.h>
#include <runtime/recomp/rc_runtime.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>

namespace rac2::rc {

namespace {
std::atomic<bool> g_buy_all{false};

// the vendor's state (level 1's 0x22fec0; its place differs in every level, so the hooks hand it over)
constexpr uint32_t kPageKind = 0x50;   // 0: the weapons and their ammo
constexpr uint32_t kCursor = 0x80, kStep = 0x84, kCount = 0x740;
constexpr uint32_t kEntries = 0x140, kEntrySize = 0x18;
constexpr int32_t kMostEntries = (kCount - kEntries) / kEntrySize;
// an entry: the item, 1 for its ammo, the model, a text, a price of its own (weapons only), the upgraded weapon
constexpr uint32_t kAmmo = 4, kPrice = 0x10;
constexpr uint32_t kMark = 0x004c4c41;  // ours: an ammo entry with a price of its own ("ALL"), which the game never makes
constexpr int32_t kPurchase = 4;        // the step that buys
// the items' table (level 1's 0x2637a0): a row for each item's present version
constexpr uint32_t kRow = 0xe0, kRoundPrice = 0x88, kMostRounds = 0x8e;
// the same in every level
constexpr uint32_t kVersion = 0x00139568, kRounds = 0x00139688, kBolts = 0x001a79f8, kLanguage = 0x001a7bb4, kPad = 0x00138344;
constexpr uint32_t kCross = 0x40;

// (the game's thread)
uint32_t g_items = 0;
uint32_t g_before = ~0u;   // the pad a frame before
bool g_purchase = false;   // the game's purchase is under way for our entry

int32_t get(uint32_t a) { return static_cast<int32_t>(rd<uint32_t>(a)); }
void put(uint32_t a, int32_t v) { wr<uint32_t>(a, static_cast<uint32_t>(v)); }
uint32_t entry(uint32_t st, int32_t i) { return st + kEntries + static_cast<uint32_t>(i) * kEntrySize; }
uint32_t row(uint32_t w) { return g_items + rd<uint8_t>(kVersion + w) * kRow; }
int32_t price(uint32_t w) { return rd<uint16_t>(row(w) + kRoundPrice); }
int32_t missing(uint32_t w) {
    return std::max(0, static_cast<int32_t>(rd<uint16_t>(row(w) + kMostRounds)) - get(kRounds + w * 4));
}
bool ours(uint32_t e) { return get(e + kAmmo) == 1 && rd<uint32_t>(e + kPrice) == kMark; }
bool ammo(uint32_t e) { return get(e + kAmmo) == 1 && rd<uint32_t>(e + kPrice) != kMark && rd<uint32_t>(e) < 0x38; }
bool on_ours(uint32_t st) {
    const int32_t i = get(st + kCursor);
    return g_items != 0 && get(st + kPageKind) == 0 && i >= 0 && i < get(st + kCount) && i < kMostEntries && ours(entry(st, i));
}
int64_t total(uint32_t st) {
    int64_t sum = 0;
    for (int32_t i = 0; i < get(st + kCount); ++i)
        if (const uint32_t e = entry(st, i); ammo(e)) sum += static_cast<int64_t>(missing(rd<uint32_t>(e))) * price(rd<uint32_t>(e));
    return sum;
}
void text(uint32_t a, const char* s) {
    do wr<uint8_t>(a++, static_cast<uint8_t>(*s));
    while (*s++ != 0);
}
bool trace() {
    static const bool on = std::getenv("RAC2_VENDOR_TRACE") != nullptr;
    return on;
}
uint32_t g_state = 0;
}  // namespace

void set_vendor_buy_all(bool on) { g_buy_all.store(on, std::memory_order_relaxed); }

// the list's making: a0 the items' table
void vendor_items_in(Ctx& c) { g_items = W(c, 4); }

// the list made (s8 the state): our entry where the game puts the cursor as the vendor opens (the middle), when one of
// the others is ammo. Its item is the one not full whose round
// is the cheapest (else the first): the game shows that weapon for it, and its purchase buys the last round of it
void vendor_list_in(Ctx& c) {
    const uint32_t st = g_state = W(c, 30);
    g_before = ~0u;
    const int32_t n = get(st + kCount);
    if (!g_buy_all.load(std::memory_order_relaxed) || g_items == 0 || n <= 0 || n >= kMostEntries) return;
    int32_t pick = -1;
    for (int32_t i = 0; i < n; ++i) {
        if (!ammo(entry(st, i))) continue;
        const uint32_t w = rd<uint32_t>(entry(st, i));
        if (pick >= 0) {
            const uint32_t p = rd<uint32_t>(entry(st, pick));
            if (missing(w) == 0 || (missing(p) > 0 && price(p) <= price(w))) continue;
        }
        pick = i;
    }
    if (pick < 0) return;
    uint32_t e[kEntrySize / 4];
    for (uint32_t k = 0; k < kEntrySize / 4; ++k) e[k] = rd<uint32_t>(entry(st, pick) + k * 4);
    e[kPrice / 4] = kMark;
    const int32_t at = (n + 1) / 2;
    for (int32_t i = n; i > at; --i)
        for (uint32_t k = 0; k < kEntrySize; k += 4) wr<uint32_t>(entry(st, i) + k, rd<uint32_t>(entry(st, i - 1) + k));
    for (uint32_t k = 0; k < kEntrySize / 4; ++k) wr<uint32_t>(entry(st, at) + k * 4, e[k]);
    put(st + kCount, n + 1);
    if (trace()) std::fprintf(stderr, "[vendor] %d entries and ours: item %u, all for %lld of %d bolts\n", n, e[0], static_cast<long long>(total(st)), get(kBolts));
}

// the list's keys (s0 the state), before its test of the step: Cross on our entry. With nothing to buy or no bolts for a round
// the game refuses as for any ammo
void vendor_keys_in(Ctx& c) {
    const uint32_t st = W(c, 16);
    vendor_pointer(st);
    const uint32_t now = rd<uint32_t>(kPad), before = g_before;
    g_before = now;
    if (get(st + kStep) != 0 || !(now & kCross) || (before & kCross) || !on_ours(st)) return;
    const uint32_t last = rd<uint32_t>(entry(st, get(st + kCursor)));
    const int32_t keep = price(last);
    int32_t bolts = get(kBolts) - keep;
    if (keep <= 0 || missing(last) == 0 || bolts < 0) return;
    for (int32_t i = 0; i < get(st + kCount); ++i) {
        if (!ammo(entry(st, i))) continue;
        const uint32_t w = rd<uint32_t>(entry(st, i));
        const int32_t p = price(w), want = missing(w) - (w == last ? 1 : 0);
        const int32_t rounds = p > 0 ? std::min(want, bolts / p) : 0;
        if (rounds <= 0) continue;
        bolts -= rounds * p;
        put(kRounds + w * 4, get(kRounds + w * 4) + rounds);
        if (trace()) std::fprintf(stderr, "[vendor] item %u: %d rounds at %d\n", w, rounds, p);
    }
    put(kBolts, bolts + keep);
    put(st + kStep, kPurchase);
    g_purchase = true;
}

// orig: (host) the armour shop's opening (L19 0x3787b4), v0 the shop's memory: its mobys' cleared, 0x1000 to 0x2400 (the game clears what
// follows). On Grelbin it draws two more than it makes, and they were what the last frame's packets had left there: a class's address
// among them, and the game closed (#139). RAC2_ARMOR_SHOP_CLEAR=0 (testing): as the original.
void armor_shop_clear(Ctx& c) {
    static const bool on = std::getenv("RAC2_ARMOR_SHOP_CLEAR") == nullptr || std::atoi(std::getenv("RAC2_ARMOR_SHOP_CLEAR")) != 0;
    if (!on) return;
    for (uint32_t at = W(c, 2) + 0x1000, end = at + 0x1400; at < end; at += 8) wr<uint64_t>(at, 0);
}

// the purchase's steps (a0 its answer's word, the quantity 0x18 after it): ours is a yes, for one round
void vendor_buy_in(Ctx& c) {
    if (!g_purchase) return;
    g_purchase = false;
    if (get(g_state + kStep) != kPurchase) return;
    put(W(c, 4), 1);
    put(W(c, 4) + 0x18, 1);
}

// the entry's name, just written at sp, and its price, there too
void vendor_name_in(Ctx& c) {
    if (!on_ours(W(c, 22))) return;
    static const char* const kNames[6] = {"All Ammo", "All Ammo", "Toutes les munitions", "Alle Munition", "Toda la municion", "Tutte le munizioni"};
    const uint8_t lang = rd<uint8_t>(kLanguage);
    text(W(c, 29), kNames[lang < 6 ? lang : 0]);
}
void vendor_price_in(Ctx& c) {
    const uint32_t st = W(c, 22);
    if (!on_ours(st)) return;
    const long long v = total(st);
    char s[32];
    if (v >= 1000000) std::snprintf(s, sizeof s, "%lld,%03lld,%03lld", v / 1000000, v / 1000 % 1000, v % 1000);
    else if (v >= 1000) std::snprintf(s, sizeof s, "%lld,%03lld", v / 1000, v % 1000);
    else std::snprintf(s, sizeof s, "%lld", v);
    text(W(c, 29), s);
}

}  // namespace rac2::rc
