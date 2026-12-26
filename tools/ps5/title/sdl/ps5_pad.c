// tools/ps5/title/sdl/ps5_pad.c: the player's DualSense as an SDL virtual gamepad, read at every pump of the events.
// The touchpad and OPTIONS held for a second end the program (SDL_EVENT_QUIT), as a window's close button does elsewhere.
#include <SDL3/SDL.h>

#include "ps5_sdl.h"

// scePadReadState's data: the offsets used here, in a buffer larger than it
enum { kButtons = 0, kSticks = 4, kTriggers = 8, kConnected = 76, kDataSize = 256 };
enum { kSystemHasIt = (int)0x80000000 };  // (the PS menu is open)

static int g_state = 0;  // 0 not started, 1 the pad open, -1 none can be
static int g_pad = -1;
static SDL_JoystickID g_id = 0;

static void SDLCALL update(void *userdata)
{
    // by SDL's gamepad buttons (south, east, west, north, back, guide, start, the sticks, the shoulders, up, down, left, right)
    static const Uint32 kMasks[15] = { 0x4000, 0x2000, 0x8000, 0x1000, 0x100001, 0, 0x0008, 0x0002, 0x0004, 0x0400, 0x0800, 0x0010, 0x0040, 0x0080, 0x0020 };
    SDL_Joystick *stick = SDL_GetJoystickFromID(g_id);
    if (!stick) {
        return;
    }
    _Alignas(16) Uint8 data[kDataSize] = { 0 };
    Uint32 buttons = 0;
    const bool read = scePadReadState(g_pad, data) >= 0 && data[kConnected] != 0;
    SDL_memcpy(&buttons, data + kButtons, sizeof(buttons));
    const bool ours = read && (buttons & (Uint32)kSystemHasIt) == 0;
    static Uint64 since = 0;
    const Uint32 leave = 0x100008;
    if (!ours || (buttons & leave) != leave) {
        since = 0;
    } else {
        const Uint64 now = SDL_GetTicks();
        if (since == 0) {
            since = now;
        } else if (since != SDL_MAX_UINT64 && now - since >= 1000) {
            SDL_Event quit = { .type = SDL_EVENT_QUIT };
            SDL_PushEvent(&quit);
            since = SDL_MAX_UINT64;  // (once)
        }
        buttons &= ~leave;  // (not the game's)
    }
    for (int i = 0; i < 15; ++i) {
        SDL_SetJoystickVirtualButton(stick, i, ours && (buttons & kMasks[i]) != 0);
    }
    for (int i = 0; i < 4; ++i) {
        SDL_SetJoystickVirtualAxis(stick, i, ours ? (Sint16)(data[kSticks + i] * 257 - 32768) : 0);
    }
    for (int i = 0; i < 2; ++i) {
        SDL_SetJoystickVirtualAxis(stick, 4 + i, ours ? (Sint16)(data[kTriggers + i] * 257 - 32768) : SDL_MIN_SINT16);
    }
}

static bool SDLCALL rumble(void *userdata, Uint16 low, Uint16 high)
{
    const Uint8 motors[2] = { (Uint8)(low >> 8), (Uint8)(high >> 8) };
    return scePadSetVibration(g_pad, motors) >= 0;
}

void ps5_pads_poll(void)
{
    if (g_state != 0) {
        return;
    }
    g_state = -1;
    sceUserServiceInitialize(NULL);
    scePadInit();
    int user = -1;
    if (sceUserServiceGetInitialUser(&user) < 0 || user < 0) {
        sceUserServiceGetForegroundUser(&user);
    }
    g_pad = scePadOpen(user, 0, 0, NULL);
    if (g_pad < 0) {
        g_pad = scePadGetHandle(user, 0, 0);  // (open already)
    }
    SDL_Log("[ps5] user 0x%x, pad 0x%x", (unsigned)user, (unsigned)g_pad);
    if (g_pad < 0) {
        return;
    }
    scePadSetVibrationMode(g_pad, 2);  // (the two motors of older pads, as the game drives them)
    SDL_VirtualJoystickDesc desc;
    SDL_INIT_INTERFACE(&desc);
    desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
    desc.vendor_id = 0x054c;  // (a DualSense: the button pictures)
    desc.product_id = 0x0ce6;
    desc.name = "DualSense Wireless Controller";
    desc.naxes = 6;
    desc.nbuttons = 15;
    desc.axis_mask = (1u << 6) - 1;
    desc.button_mask = (1u << 15) - 1;
    desc.Update = update;
    desc.Rumble = rumble;
    g_id = SDL_AttachVirtualJoystick(&desc);
    if (g_id == 0) {
        SDL_Log("[ps5] no virtual gamepad: %s", SDL_GetError());
        return;
    }
    g_state = 1;
}

void ps5_pads_quit(void)
{
    if (g_pad >= 0) {
        scePadClose(g_pad);
    }
    g_pad = -1;
    g_id = 0;
    g_state = 0;
}
