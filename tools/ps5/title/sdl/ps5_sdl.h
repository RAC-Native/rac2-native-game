#pragma once
// tools/ps5/title/sdl/ps5_sdl.h: the console's functions the SDL drivers beside it call (no header of the payload SDK declares
// them), and the pads' part, called by the video driver's event pump. The pad's data by ps5-payload-dev/SDL's declarations
// (John Törnblom, zlib licence).
#include <stdint.h>

int sceUserServiceInitialize(const void *);
int sceUserServiceGetInitialUser(int *user);
int sceUserServiceGetForegroundUser(int *user);

int scePadInit(void);
int scePadOpen(int user, int type, int index, const void *);
int scePadGetHandle(int user, int type, int index);
int scePadReadState(int handle, void *data);
int scePadSetVibrationMode(int handle, int mode);
int scePadSetVibration(int handle, const void *motors);
int scePadClose(int handle);

int sceAudioOutInit(void);
int sceAudioOutOpen(int user, int type, int index, unsigned frames, unsigned rate, unsigned format);
int sceAudioOutOutput(int handle, const void *samples);
int sceAudioOutSetVolume(int handle, int channels, const int *volumes);
int sceAudioOutClose(int handle);

void ps5_pads_poll(void);
void ps5_pads_quit(void);
