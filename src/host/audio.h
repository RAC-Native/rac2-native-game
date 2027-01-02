#pragma once

#include <rac_game/prof.h>
#include <rac/audio/vsync_mix.h>
#include <rac/ps2/snd989_iop.h>
#include <SDL3/SDL.h>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <thread>

namespace rac2::host {

// The game's sound (ADR 0013): the IOP's mirror played on the default device, 48 kHz, from a thread of its own.
// It takes the game's vsyncs as they come (800 frames each) and, when the game's thread stalls (a load) and the device
// is about to run dry, lets the mirror play alone. The game slowed (Options > Display > Game Speed: fewer vsyncs a second than
// the device plays) the mirror plays alone between them by design, kept 2 vsyncs ahead instead of 1 (at 1 the device ran dry
// about once a second at x0.50: a click). RAC2_NO_AUDIO=1: no device (the mirror stays off); RAC2_VOLUME=<0..1>:
// the output's gain.
// The Speakers and Audio Mix rows (docs/graphics.md "Sound"): the mirror renders beside its stereo s16 the voices on 6 or 8
// speakers and / or in float (the engine's Synth::Tick), and the device gets that form; the float mix through the engine's
// limiter. A change opens the device again (a moment of silence). The game's own IOP is never asked for either.
class Audio {
public:
    // Before the game starts (the mirror records from the first command).
    bool open(int channels, bool hp) {
        if (std::getenv("RAC2_NO_AUDIO") != nullptr) return false;
        if (const char* d = std::getenv("RAC2_MIRROR_DUMP")) dump_ = std::fopen(d, "wb");  // (testing) what the device gets, raw, in its form
        device_open(channels, hp);
        snd989_mirror_enable();
        playing_ = true;
        start();
        return true;
    }
    // SDL can announce several devices in one poll. Retry once, on the window thread.
    void playback_added() { retry_at_ = 0; }
    // Also cover backends that start without an audio subsystem or miss the event.
    void set(int channels, bool hp) {
        if (!playing_) return;
        if (channels == asked_ && hp == hp_) {
            if (stream_ || SDL_GetTicks() < retry_at_) return;
            if (!device_there()) {  // (still none: the sound's thread is not stopped for it)
                retry_at_ = SDL_GetTicks() + 2000;
                return;
            }
        }
        stop();
        const bool silent = !stream_;
        if (stream_) SDL_DestroyAudioStream(stream_);
        stream_ = nullptr;
        if (device_open(channels, hp) && silent) {
            // Commands queued during the open still belong to the silent interval.
            // Render them on the worker, without playing any of those samples.
            discard_ = snd989_mirror_queued();
            started_ = false;
        }
        start();
    }
    // (the window's thread) the game paced slower than its 59.94 vsyncs a second (GameThread::pace_speed below 1)
    void set_slowed(bool on) { slowed_.store(on, std::memory_order_relaxed); }
    ~Audio() {
        stop();
        if (playing_) {
            snd989_mirror_report();
            snd989_mirror_disable();
        }
        if (stream_ != nullptr) SDL_DestroyAudioStream(stream_);
        if (dump_ != nullptr) std::fclose(dump_);
    }

private:
    static bool device_there() {
        if (!SDL_WasInit(SDL_INIT_AUDIO) && !SDL_InitSubSystem(SDL_INIT_AUDIO)) return false;
        int n = 0;
        SDL_free(SDL_GetAudioPlaybackDevices(&n));
        return n > 0;
    }
    // SDL's orders for 6 and 8 channels are the engine's (WAVE's: FL FR FC LFE, then the surrounds; BL BR SL SR). A device with
    // fewer channels gets the game's stereo, not SDL's mix down of the speakers.
    bool device_open(int channels, bool hp) {
        asked_ = channels;
        hp_ = hp;
        ch_ = channels;
        retry_at_ = SDL_GetTicks() + 2000;
        if (!SDL_WasInit(SDL_INIT_AUDIO) && !SDL_InitSubSystem(SDL_INIT_AUDIO)) return false;
        SDL_AudioSpec have{};
        if (channels > 2 && SDL_GetAudioDeviceFormat(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &have, nullptr) && have.channels < channels) {
            std::fprintf(stderr, "[audio] the device has %d channels, not %d: stereo\n", have.channels, channels);
            ch_ = 2;
        }
        const SDL_AudioSpec spec{hp ? SDL_AUDIO_F32 : SDL_AUDIO_S16, ch_, 48000};
        stream_ = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, nullptr, nullptr);
        if (stream_ == nullptr) {
            if (!reported_) std::fprintf(stderr, "rac2-native: no audio device (%s): retrying\n", SDL_GetError());
            reported_ = true;
            return false;
        }
        reported_ = false;
        mix_.set(ch_, hp);
        vsync_bytes_ = static_cast<int>(mix_.bytes());
        if (const char* v = std::getenv("RAC2_VOLUME")) SDL_SetAudioStreamGain(stream_, std::strtof(v, nullptr));  // (the device's gain)
        if (ch_ > 2 || hp) std::fprintf(stderr, "[audio] %d channels, %s\n", ch_, hp ? "the high-precision mix" : "the original mix");
        return true;
    }
    void start() {
        stop_ = false;
        if (stream_ != nullptr) SDL_ResumeAudioStreamDevice(stream_);
        thread_ = std::thread([this] { run(); });
    }
    void stop() {
        stop_ = true;
        if (thread_.joinable()) thread_.join();
    }
    void run() {
        prof::thread_name("sound");
        auto next = [&] { return mix_.next(snd989_mirror_next); };
        while (!stop_) {
            if (discard_ > 0) {
                if (next()) --discard_;
                else discard_ = 0;
                continue;
            }
            if (stream_ == nullptr) {
                if (!next()) snd989_mirror_wait(8.0);
                continue;
            }
            const int queued = SDL_GetAudioStreamQueued(stream_);
            if (queued >= 3 * vsync_bytes_) {  // ~50 ms ahead: enough
                SDL_Delay(2);
                continue;
            }
            if (next()) {
                started_ = true;
            } else if (snd989_mirror_wait(queued >= vsync_bytes_ ? 8.0 : 2.0)) {
                continue;
            } else if (started_ && SDL_GetAudioStreamQueued(stream_) < (slowed_.load(std::memory_order_relaxed) ? 2 : 1) * vsync_bytes_) {
                mix_.alone(snd989_mirror_alone);  // the game's thread stalled: the IOP goes on
                ++st_alone_;
            } else {
                continue;
            }
            RAC_PROF_ZONE(kAudioMix);
            if (started_ && queued == 0) ++st_empty_;
            // the game ahead of the device (a host faster than 59.94 Hz): the extra vsyncs' commands applied, their
            // frames dropped, so the delay stays short
            while (snd989_mirror_queued() > 6) next(), ++st_dropped_;
            if (stats_ && ++st_n_ == 600) {  // (RAC2_AUDIO_STATS=1) every 10 s
                std::fprintf(stderr, "[audio] 600 vsyncs played: %d alone, %d dropped, %d with the device empty\n", st_alone_, st_dropped_, st_empty_);
                st_n_ = st_alone_ = st_dropped_ = st_empty_ = 0;
            }
            // (a movie's sound: in the mirror's vsync already, the engine's group iop)
            const void* const out = mix_.device();
            SDL_PutAudioStreamData(stream_, out, vsync_bytes_);
            if (dump_ != nullptr) std::fwrite(out, static_cast<std::size_t>(vsync_bytes_), 1, dump_);
        }
    }
    SDL_AudioStream* stream_ = nullptr;
    std::thread thread_;
    std::atomic<bool> stop_{false}, slowed_{false};
    int asked_ = 2, ch_ = 2, vsync_bytes_ = 0;  // (the channels asked for, and the device's; changed with the thread stopped)
    bool hp_ = false;
    bool playing_ = false;  // the mirror records, even with no device
    bool reported_ = false;
    Uint64 retry_at_ = 0;
    int discard_ = 0;
    bool started_ = false;  // (nothing played alone before the game's first vsync)
    ::rac::audio::VsyncMix mix_;  // (one vsync in the device's form, limited)
    std::FILE* dump_ = nullptr;
    const bool stats_ = std::getenv("RAC2_AUDIO_STATS") != nullptr;
    int st_n_ = 0, st_alone_ = 0, st_dropped_ = 0, st_empty_ = 0;
};

}  // namespace rac2::host
