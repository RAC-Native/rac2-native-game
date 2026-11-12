// The IOP side of 989snd, on the host: the command server (0x123456) and the bank loader
// (0x123457) the EE library (src/game/lib/snd989) calls by SIF RPC, run on OpenGOAL's 989snd
// reimplementation (third_party/989snd).
//
// Two copies of it run (ADR 0013):
// - the game's IOP: the one the EE talks to. Its replies and its state (a sound still playing, a stream's time left)
// are what the game reads; it advances 1/60 s at each of the game's vsyncs, on the game's thread.
// - the host's mirror: a second 989snd fed with the same commands and bank loads, in the same order, at the same
//   vsyncs, on the host's audio thread. Its output is what is heard. When the game's thread stalls (a load), the mirror
//   goes on alone, as the PS2's IOP, a processor of its own, played the music and the sounds already started while the
//   EE was busy: the game's IOP, and what the game reads, stays on the game's vsyncs. The mirror writes nothing the game
//   reads.
#ifndef RAC2_RUNTIME_IOP_SND989_IOP_H
#define RAC2_RUNTIME_IOP_SND989_IOP_H

#include <cstdint>
#include <string>

namespace rac2 {

void snd989_iop_start();  // the servers registered with the SIF RPC layer
// (RAC2_BEHAV_TRACE: src/host/behav_trace.h) each command of the game's IOP that starts, stops or pauses a sound or a stream (0x11,
// 0x13 .. 0x18, 0x2c .. 0x2f), with its first six words and its reply, as it runs; null: none
void snd989_set_trace_hook(void (*hook)(uint32_t id, const uint32_t* args, int32_t reply));
void snd989_iop_stop();   // every sound stopped and bank unloaded
// The game's IOP's output (stereo, 48 kHz, 16 bit), `frames` frames; silence before the start.
void snd989_iop_render(int16_t* out, int frames);
// The same beside the caller's thread: `out` written by the time of snd989_iop_render_end, the next command, bank load or stop,
// which wait for it (the game's thread at each vsync; the player's state the game reads the same as rendered in place).
void snd989_iop_render_begin(int16_t* out, int frames);
void snd989_iop_render_end();

// Host knobs (debug menu): the output's gain (0 mutes), the command trace (RAC2_SND_TRACE),
// and the voices playing.
extern float g_snd989_gain;
extern bool g_snd989_trace;
int snd989_iop_active_sounds();
int snd989_iop_live_voices();  // (testing) the SPU2 voices sounding

// The host's mirror (see above). Enabled before the first command (snd989_iop_start), when an audio device plays it.
void snd989_mirror_enable();
void snd989_mirror_disable();  // (no device after all: nothing recorded any more, the queue dropped)
bool snd989_mirror_enabled();
// The game's thread, at each vsync after the game's IOP rendered its 800 frames: the commands recorded since the last
// vsync closed by this one. `movie`: the movie's raw samples of these frames (`movie_frames` stereo frames, or none), with
// the gains the game's mix used (movie_hw_audio_add); `game_pcm`: the game's IOP's mix (800 frames), kept only for
// RAC2_IOP_VERIFY.
void snd989_mirror_vsync(const int16_t* movie, int movie_frames, float movie_gl, float movie_gr, const int16_t* game_pcm);
// The audio thread: the vsyncs queued.
int snd989_mirror_queued();
// The audio thread: wait (at most `ms`) for a vsync to be queued; true when one is.
bool snd989_mirror_wait(double ms);
// The audio thread: the commands up to the next queued vsync applied and its 800 frames rendered into `out`; false
// (nothing done) when no vsync is queued.
bool snd989_mirror_next(int16_t* out);
// The audio thread: the game's thread is stalled. The commands it already sent applied, then 800 frames rendered by the
// mirror alone, its streams' reader run after them (the IRX's reader reads on whatever the EE does).
void snd989_mirror_alone(int16_t* out);
// The mirror's counters, printed at exit: vsyncs rendered, frames rendered alone, (RAC2_IOP_VERIFY) vsyncs equal / not
// equal to the game's mix before the first frame alone.
void snd989_mirror_report();
// (testing) the game's IOP's live streams, or the mirror's, as text (snd989_stream_describe)
std::string snd989_streams_describe(bool of_mirror);

}  // namespace rac2

#endif
