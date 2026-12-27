// tools/ps5/title/ps5_triggers.c: the DualSense's adaptive triggers and light bar on the console, by libScePad on the player's pad
// (opened by the part that reads it: ps5_glfw.c, or rac2-native's SDL driver). The effects are rac::rumble::Trigger's: a kind (0
// none, 1 a resistance, 2 a section that gives way, 3 a vibration) and three numbers, 0 to 255. The parameters' layout is the one
// Valve publishes for the same controller (Steamworks' isteamdualsense.h).
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

int sceUserServiceGetInitialUser(int *user);
int sceUserServiceGetForegroundUser(int *user);
int scePadGetHandle(int user, int type, int index);
int scePadSetTriggerEffect(int handle, const void *param);
int scePadSetLightBar(int handle, const void *colour);
int scePadResetLightBar(int handle);

struct Command {  // (its own mode, then 48 bytes that mean what the mode says)
    int32_t mode;
    uint8_t padding[4];
    uint8_t data[48];
};
struct Param {
    uint8_t mask, padding[7];  // (1 L2, 2 R2: the triggers this sets)
    struct Command command[2];  // L2's, R2's
};
_Static_assert(sizeof(struct Param) == 120, "libScePad's size");
enum { kOff, kFeedback, kWeapon, kVibration };

static int pad(void)
{
    int user = -1;
    if (sceUserServiceGetInitialUser(&user) < 0 || user < 0) sceUserServiceGetForegroundUser(&user);
    return scePadGetHandle(user, 0, 0);
}
static uint8_t scaled(int v, int low, int high)  // 0..255 to 0..high, `low` at least
{
    const int x = (v * high + 127) / 255;
    return (uint8_t)(x < low ? low : x > high ? high : x);
}
static void command(struct Command *c, const uint8_t t[4])
{
    switch (t[0]) {
    case 1:  // from a position on, a force
        c->mode = kFeedback;
        c->data[0] = scaled(t[1], 0, 9);
        c->data[1] = scaled(t[2], 1, 8);
        break;
    case 2: {  // stiff from a start to an end, then free
        int start = scaled(t[1], 2, 7), end = scaled(t[2], 3, 8);
        c->mode = kWeapon;
        c->data[0] = (uint8_t)start;
        c->data[1] = (uint8_t)(end > start ? end : start + 1);
        c->data[2] = scaled(t[3], 1, 8);
        break;
    }
    case 3:  // from a position on, a vibration: the position, the strength, the times a second
        c->mode = kVibration;
        c->data[0] = scaled(t[3], 0, 9);
        c->data[1] = scaled(t[2], 1, 8);
        c->data[2] = t[1];
        break;
    default: c->mode = kOff; break;
    }
}

// Each trigger's kind and three numbers; every frame if one likes: sent when they change, and again each second while there is one
// (the console's own menu, or a pad that went away and came back, forgets them)
void rac_ps5_triggers(const uint8_t l2[4], const uint8_t r2[4])
{
    static uint8_t now[8];
    static time_t when;
    static int told;
    uint8_t next[8];
    memcpy(next, l2, 4), memcpy(next + 4, r2, 4);
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    const int same = memcmp(next, now, sizeof now) == 0;
    if (same && ((next[0] == 0 && next[4] == 0) || t.tv_sec == when)) return;
    struct Param p;
    memset(&p, 0, sizeof p);
    p.mask = 3;
    command(&p.command[0], l2);
    command(&p.command[1], r2);
    const int r = scePadSetTriggerEffect(pad(), &p);
    if (!told || (r < 0 && told == 1)) {
        fprintf(stderr, "[ps5] the triggers' first effect: 0x%x\n", (unsigned)r);
        told = r < 0 ? 2 : 1;
    }
    memcpy(now, next, sizeof now);
    when = t.tv_sec;
}

// The light bar's colour, or the console's own again
void rac_ps5_light(int on, int red, int green, int blue)
{
    static int now = -1;
    const int next = on ? red << 16 | green << 8 | blue : -1;
    if (next == now) return;
    now = next;
    const uint8_t colour[4] = {(uint8_t)red, (uint8_t)green, (uint8_t)blue, 0};
    if (on) scePadSetLightBar(pad(), colour);
    else scePadResetLightBar(pad());
}
