// Feed the real Audio worker and VsyncMix, with no physical audio backend.
#include <SDL3/SDL.h>
#include <rac/ps2/snd989_iop.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <thread>

namespace rac2::host {
using namespace std::chrono_literals;
static std::atomic<int> workers{}, queued{}, played{};
static int opens, enables;
static bool available;
static void check(bool ok) {
    if (!ok) std::abort();
}
static void wait_for(const std::atomic<int>& count, int want) {
    for (int i = 0; i < 2000 && count != want; ++i) std::this_thread::sleep_for(1ms);
    check(count == want);
}

void snd989_mirror_enable() { ++enables; }
void snd989_mirror_report() {}
void snd989_mirror_disable() {}
int snd989_mirror_queued() { return queued; }
bool snd989_mirror_wait(double) {
    std::this_thread::sleep_for(1ms);
    return true;
}
bool snd989_mirror_next(int16_t*, int16_t*, int ch, float*, float* wide) {
    struct Worker {
        Worker() { check(++workers == 1); }
        ~Worker() { --workers; }
    };
    thread_local Worker worker;
    if (!queued) return false;
    if (wide) {
        check(ch == 6);
        std::fill_n(wide, 800 * ch, queued > 1 ? -200.f : 200.f);
    }
    --queued;
    return true;
}
void snd989_mirror_alone(int16_t*, int16_t*, int, float*, float*) { std::abort(); }

static SDL_AudioStream* open_stream(SDL_AudioDeviceID, const SDL_AudioSpec* spec, void*, void*) {
    check(workers == 0);
    ++opens;
    if (!available) return nullptr;
    check(spec->channels == 6 && spec->format == SDL_AUDIO_F32);
    queued = 4;  // sound produced while the backend opens
    return reinterpret_cast<SDL_AudioStream*>(&opens);
}
static bool put_stream(SDL_AudioStream*, const void* data, int bytes) {
    check(bytes == 800 * 6 * sizeof(float));
    const auto* samples = static_cast<const float*>(data);
    check(std::all_of(samples, samples + 800 * 6, [](float f) { return f > 0; }));
    ++played;
    return true;
}
}  // namespace rac2::host

#define SDL_WasInit(flags) (flags)
#define SDL_GetAudioDeviceFormat(...) false
#define SDL_GetAudioPlaybackDevices(n) (*(n) = available, nullptr)
#define SDL_OpenAudioDeviceStream open_stream
#define SDL_PutAudioStreamData put_stream
#define SDL_ResumeAudioStreamDevice(...) ((void)0)
#define SDL_SetAudioStreamGain(...) ((void)0)
#define SDL_DestroyAudioStream(...) ((void)0)
#define SDL_GetAudioStreamQueued(...) 0
#include <host/audio.h>

int main() {
    using namespace rac2::host;
    SDL_setenv_unsafe("RAC2_NO_AUDIO", "1", 1);
    {
        Audio audio;
        check(!audio.open(2, false));
        audio.playback_added();
        audio.set(6, true);
        check(!opens && !enables);
    }
    SDL_unsetenv_unsafe("RAC2_NO_AUDIO");
    {
        Audio audio;
        queued = 16;
        check(audio.open(6, true));
        wait_for(queued, 0);
        audio.set(6, true);
        check(opens == 1 && played == 0);
        audio.playback_added();  // (a device gone again before the retry: nothing opened)
        audio.set(6, true);
        check(opens == 1 && workers == 1);
        available = true;
        audio.playback_added();
        audio.set(6, true);
        wait_for(queued, 0);
        check(played == 0);
        queued = 1;
        wait_for(played, 1);
        audio.playback_added();
        audio.set(6, true);
        check(enables == 1 && opens == 2 && workers == 1);
    }
    check(workers == 0);
    std::puts("hotplug, fresh 5.1 PCM, one worker and opt-out passed");
}
