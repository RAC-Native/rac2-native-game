// tools/ps5/title/sdl/ps5_audio.c: SDL's audio driver for a PS5 title (SDL_AUDIO_DRIVER_PRIVATE): AudioOut's main port, 48 kHz
// 16-bit stereo; its output call waits for the port, which paces SDL's audio thread.
#include "SDL_internal.h"

#include "audio/SDL_sysaudio.h"

#include "ps5_sdl.h"

enum { kFrames = 512, kStereo16 = 1, kFront = 3, kFull = 0x8000 };

struct SDL_PrivateAudioData
{
    int port;
    Uint8 *samples;
};

static bool open_device(SDL_AudioDevice *device)
{
    device->hidden = (struct SDL_PrivateAudioData *)SDL_calloc(1, sizeof(*device->hidden));
    if (!device->hidden) {
        return false;
    }
    device->spec.format = SDL_AUDIO_S16LE;
    device->spec.channels = 2;
    device->spec.freq = 48000;
    device->sample_frames = kFrames;
    SDL_UpdatedAudioDeviceFormat(device);
    device->hidden->port = sceAudioOutOpen(0xff, 0, 0, kFrames, 48000, kStereo16);
    if (device->hidden->port < 0) {
        return SDL_SetError("sceAudioOutOpen: 0x%08x", (unsigned)device->hidden->port);
    }
    int volumes[8];
    for (int i = 0; i < 8; ++i) {
        volumes[i] = kFull;
    }
    sceAudioOutSetVolume(device->hidden->port, kFront, volumes);
    device->hidden->samples = (Uint8 *)SDL_aligned_alloc(64, device->buffer_size);
    if (!device->hidden->samples) {
        return false;
    }
    SDL_memset(device->hidden->samples, 0, device->buffer_size);
    return true;
}

static Uint8 *get_buffer(SDL_AudioDevice *device, int *size)
{
    return device->hidden->samples;
}

static bool play(SDL_AudioDevice *device, const Uint8 *samples, int size)
{
    return sceAudioOutOutput(device->hidden->port, samples) >= 0;
}

static void close_device(SDL_AudioDevice *device)
{
    if (device->hidden) {
        if (device->hidden->port >= 0) {
            sceAudioOutOutput(device->hidden->port, NULL);  // (what is queued played)
            sceAudioOutClose(device->hidden->port);
        }
        SDL_aligned_free(device->hidden->samples);
        SDL_free(device->hidden);
        device->hidden = NULL;
    }
}

static bool init(SDL_AudioDriverImpl *impl)
{
    sceAudioOutInit();  // (an error when it was initialised before: the port's opening tells)
    impl->OpenDevice = open_device;
    impl->GetDeviceBuf = get_buffer;
    impl->PlayDevice = play;
    impl->CloseDevice = close_device;
    impl->OnlyHasDefaultPlaybackDevice = true;
    return true;
}

AudioBootStrap PRIVATEAUDIO_bootstrap = { "ps5", "PS5 AudioOut", init, false, false };
