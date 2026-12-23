// See rc_pad.h.
#include "rc_menu_screen.h"
#include <runtime/kernel/languages.h>
#include <runtime/recomp/rc_pad.h>
#include <runtime/recomp/rc_kernel.h>
#include <runtime/recomp/rc_runtime.h>

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace rac2::rc {

namespace {

PadState g_pad[2];
PadState g_seen[2];  // what the game reads: g_pad, port 0 through the filter (set at each vsync)
PadFilter g_filter = nullptr;
void* g_filter_user = nullptr;
std::atomic<GameHook> g_game_hook{nullptr};
std::atomic<GameHook> g_action_hook{nullptr};

uint32_t arg(const Ctx& c, int i) { return static_cast<uint32_t>(c.gpr[4 + i].lo); }
void ret(Ctx& c, int32_t v) { c.set32(2, v); }
int port_of(uint32_t socket) { return socket < 2 ? static_cast<int>(socket) : -1; }

// 0x128900 CreateSocket(param {?, port, slot, ...}, buf (64-byte aligned)): the socket is the port
void create_socket(Ctx& c) {
    const uint32_t param = arg(c, 0);
    ret(c, param != 0 ? static_cast<int32_t>(rd<uint32_t>(param + 4) & 1) : 0);
}

// 0x128c18 GetState(socket): 1 when a controller is there and ready
void get_state(Ctx& c) {
    const int p = port_of(arg(c, 0));
    ret(c, p >= 0 && g_pad[p].connected ? 1 : 0);
}

// 0x128b28 GetButtonProfile(socket, out): the buttons the controller has (all: 0xffffffff, a DualShock 2), 4 bytes
void get_button_profile(Ctx& c) {
    wr<uint32_t>(arg(c, 1), 0xffffffffu);
    ret(c, 4);
}

// 0x128f50 GetActProfile(socket, out): its motors (bit 0 the small, bit 1 the big)
void get_act_profile(Ctx& c) {
    wr<uint32_t>(arg(c, 1), 3);
    ret(c, 4);
}

// 0x128a50 Read(socket, out): 18 bytes
void read_pad(Ctx& c) {
    languages_frame();  // (a voice language changed: its places in the EE's copies)
    if (GameHook h = g_action_hook.load(std::memory_order_acquire); h != nullptr && arg(c, 0) == 0) h(c);
    if (GameHook h = g_game_hook.load(std::memory_order_acquire); h != nullptr) h(c);
    const int p = port_of(arg(c, 0));
    if (p < 0 || !g_pad[p].connected) {
        ret(c, 0);
        return;
    }
    const PadState& s = g_seen[p];
    const uint32_t out = arg(c, 1);
    const uint16_t raw = static_cast<uint16_t>(~s.buttons);
    uint8_t d[18];
    d[0] = static_cast<uint8_t>(raw >> 8);
    d[1] = static_cast<uint8_t>(raw);
    d[2] = s.rx;
    d[3] = s.ry;
    d[4] = s.lx;
    d[5] = s.ly;
    // the pressures: right left up down triangle circle cross square l1 r1 l2 r2
    const uint16_t order[12] = {kPadRight, kPadLeft, kPadUp, kPadDown, kPadTriangle, kPadCircle, kPadCross, kPadSquare, kPadL1, kPadR1, kPadL2, kPadR2};
    for (int i = 0; i < 12; ++i) d[6 + i] = (s.buttons & order[i]) != 0 ? 0xff : 0;
    for (int i = 0; i < 18; ++i) wr<uint8_t>(out + static_cast<uint32_t>(i), d[i]);
    ret(c, 18);
}

// 0x128fd0 SetAct(socket, 1, motors, bits, data): the motors' levels (the game's call, level code 0x324f4c): `motors` the
// profile's byte (bit 0 the small motor, bit 1 the big), `data` their values packed from bit 0 in that order (the small
// one bit, on / off; the big 8 bits)
PadMotors g_motors[2];
void set_act(Ctx& c) {
    const int p = port_of(arg(c, 0));
    if (p >= 0) {
        const uint8_t which = rd<uint8_t>(arg(c, 2));
        uint32_t d = rd<uint16_t>(static_cast<uint32_t>(c.gpr[8].lo));  // (t0)
        PadMotors m;
        if (which & 1) {
            m.small = (d & 1) != 0;
            d >>= 1;
        }
        if (which & 2) m.big = static_cast<uint8_t>(d);
        static const bool trace = std::getenv("RAC2_ACT_TRACE") != nullptr;  // (testing) the changes
        if (trace && (m.small != g_motors[p].small || m.big != g_motors[p].big))
            std::fprintf(stderr, "[act] vsync %llu port %d: small %d big %u\n", static_cast<unsigned long long>(kernel_vsyncs()), p, m.small ? 1 : 0, m.big);
        g_motors[p] = m;
    }
    ret(c, 1);
}

// --- the script ---------------------------------------------------------------------------------------------------
struct Step {
    uint64_t vsync;
    uint16_t buttons;
    bool next = false, prev = false;
    uint8_t lx = 0x80, ly = 0x80, rx = 0x80, ry = 0x80;  // (lu / ld / ll / lr, ru / rd / rl / rr: a stick pushed fully)
};
std::vector<Step> g_script;
size_t g_next = 0;

uint16_t button_of(const std::string& n) {
    static const struct {
        const char* name;
        uint16_t bit;
    } kNames[] = {{"start", kPadStart}, {"select", kPadSelect}, {"cross", kPadCross}, {"circle", kPadCircle}, {"square", kPadSquare},
                  {"triangle", kPadTriangle}, {"up", kPadUp}, {"down", kPadDown}, {"left", kPadLeft}, {"right", kPadRight},
                  {"l1", kPadL1}, {"l2", kPadL2}, {"r1", kPadR1}, {"r2", kPadR2}, {"l3", kPadL3}, {"r3", kPadR3}};
    for (const auto& k : kNames)
        if (n == k.name) return k.bit;
    std::fprintf(stderr, "[pad] RAC2_PAD_SCRIPT: no button '%s'\n", n.c_str());
    return 0;
}

void parse_script(const char* s) {
    std::string all(s);
    size_t i = 0;
    while (i < all.size()) {
        size_t j = all.find(',', i);
        if (j == std::string::npos) j = all.size();
        const std::string item = all.substr(i, j - i);
        const size_t colon = item.find(':');
        if (colon != std::string::npos) {
            Step st{std::strtoull(item.c_str(), nullptr, 10), 0};
            const std::string names = item.substr(colon + 1);
            size_t k = 0;
            while (k < names.size()) {
                size_t e = names.find('+', k);
                if (e == std::string::npos) e = names.size();
                const std::string n = names.substr(k, e - k);
                if (n == "lu") st.ly = 0x00;
                else if (n == "ld") st.ly = 0xff;
                else if (n == "ll") st.lx = 0x00;
                else if (n == "lr") st.lx = 0xff;
                else if (n == "ru") st.ry = 0x00;
                else if (n == "rd") st.ry = 0xff;
                else if (n == "rl") st.rx = 0x00;
                else if (n == "rr") st.rx = 0xff;
                else if (n == "next") st.next = true;
                else if (n == "prev") st.prev = true;
                else if (n != "-" && !n.empty()) st.buttons |= button_of(n);
                k = e + 1;
            }
            g_script.push_back(st);
        }
        i = j + 1;
    }
}

}  // namespace

void pad_register() {
    register_override("core", 0x00128900u, create_socket);
    register_override("core", 0x00128c18u, get_state);
    register_override("core", 0x00128b28u, get_button_profile);
    register_override("core", 0x00128f50u, get_act_profile);
    register_override("core", 0x00128a50u, read_pad);
    register_override("core", 0x00128fd0u, set_act);
    g_pad[0].connected = true;
    if (const char* s = std::getenv("RAC2_PAD_SCRIPT")) parse_script(s);
}

void pad_set(int port, const PadState& s) {
    if (port < 0 || port >= 2) return;
    const PadState scripted = g_pad[port];
    g_pad[port] = s;
    if (port == 0 && !g_script.empty()) g_pad[0] = scripted;  // (testing: RAC2_PAD_SCRIPT's presses, not the host's)
}

void pad_vsync() {
    const uint64_t vs = kernel_vsyncs();
    while (g_next < g_script.size() && g_script[g_next].vsync <= vs) {
        const Step& st = g_script[g_next];
        g_pad[0].buttons = st.buttons;
        g_pad[0].lx = st.lx;
        g_pad[0].ly = st.ly;
        g_pad[0].rx = st.rx;
        g_pad[0].ry = st.ry;
        g_pad[0].next_weapon = st.next;
        g_pad[0].prev_weapon = st.prev;
        std::fprintf(stderr, "[pad] vsync %llu: buttons %04x\n", static_cast<unsigned long long>(vs), g_pad[0].buttons);
        ++g_next;
    }
    g_seen[0] = rings_pad(g_filter != nullptr ? g_filter(g_pad[0], g_filter_user) : g_pad[0]);
    g_seen[0].buttons = menu_answer_pad(g_seen[0].buttons);
    g_seen[1] = g_pad[1];
}

PadMotors pad_motors(int port) { return port >= 0 && port < 2 ? g_motors[port] : PadMotors{}; }

PadState pad_seen(int port) { return port == 0 || port == 1 ? g_seen[port] : PadState{}; }

void pad_set_action_hook(GameHook hook) { g_action_hook.store(hook, std::memory_order_release); }
void pad_set_game_hook(GameHook hook) { g_game_hook.store(hook, std::memory_order_release); }

void pad_set_filter(PadFilter f, void* user) {
    g_filter_user = user;
    g_filter = f;
}

}  // namespace rac2::rc
