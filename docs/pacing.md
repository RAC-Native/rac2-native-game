# Pacing: the game's vsyncs and the window's frames

Two clocks meet in the window: the game's vsyncs (60.00 a second, on the game's thread: `GameThread`, src/host/game.cpp)
and the window's frames (the main thread's loop, src/host/main.cpp), which show the latest picture the GS threads
published. rac1-native runs both on one thread (its HostPacer: the work, then the present on a precise slot); rac2-native
runs the game, the VU1 stage, the GS replica and the drawing on threads of their own (docs/profiler.md), so the pictures
come from a pipeline and the window has to meet them.

## The game's vsyncs

- **Its own clock** (`GameThread::run`): a vsync every 1/60.00 s (as in rac1-native, while T1 still counts 9609.6 ticks a
  vsync so gameplay speed per vsync is unchanged), slept to 0.5 ms before its slot, then yielded
  to. Late by more than half a vsync, the slots start again from now: no catching up, the game slows as the console's
  does. The game's speed is its vsyncs: it never reads the COP0 Count, and its timer counts the vsyncs (below), so a
  slow host slows the game and never speeds it up.
- **On the display's refresh** (`DisplayPace`, src/host/display_pace.h): with V-Sync on, when the display's refresh (SDL's display
  mode) is 60.00 Hz times 1, 2, 3 or 4 (60, 120, 180, 240 Hz, within 0.6 %) and the window keeps up with it (its frames
  a refresh apart, measured: the median of 32, or their mean where the waits return unevenly, then a slow average), each vsync starts at a tick of the window every
  k refreshes, just after it took the picture to show. Each picture then stays the same number of refreshes (on the
  game's clock the two drift: at 120 Hz a quarter of the pictures stayed one refresh and a quarter three). The multiple
  is the display's, not the frames': a window that could only show every 2nd refresh of a 240 Hz display measured
  120 Hz and was taken for one. A window that does not keep up is not locked; it then shows the game's pictures as they
  come (below), and runs free for 48 frames to measure the refresh again after 2, 4, 8 and 16 s, then every 30. 75, 144,
  165 Hz: never locked. (Before, only every 30 s and by the median alone: V-Sync turned off and on in the menu could leave
  the game on its own clock. On a 60 Hz laptop it did, with the window's frames 10 to 23 ms apart.) After a lock lost within
  half a minute the next try comes 16 s later, then twice as long each time, up to 4 minutes: on a busy host at 240 Hz the
  window's frames pass for even ones now and then, and the game went on and off the display's refresh every few seconds.
- **Slower (Options > Display > Game Speed)**: in play at x0.90 .. x0.50, a vsync every 1 / (60 x the speed) s on the
  game's own clock, never on the display's refresh; the menus, the loads, the movies and the cutscenes at full speed
  (docs/graphics.md, "Game Speed").
- **Never faster**: in either way a vsync starts no sooner than 97 % of a vsync after the one before (a tick held while
  a vsync ran starts the next at once, but no burst of window frames, no wrong refresh, can speed the game up).

## The game's own clock: the EE timers

The world moves by the time the game measures, not by its vsyncs. The game runs the EE's timer 1 on BUSCLK / 256
(T1_MODE 0x82, 576 kHz: 9609.6 counts a vsync) and reads it 3 times a vsync (`RAC2_TIMER_STATS=1`):
- the main loop (0x26ede8) sets T1_COUNT to 0 at a frame's start (adding what it counted to a 64-bit sum at 0x1a7200)
  and reads it at the frame's end, after the vsync's wait: its ticks / 9600 (/ 11520 in PAL) are the frames the
  frame took, a float the world steps by;
- the VBLANK handler (0x1339b0) counts the vsyncs (0x1a7208) and keeps the game's clock, the sum plus T1_COUNT.

rac2-native's timers counted the host's time (`rc_hw.cpp`). In the window a frame's step followed the host's vsync
to vsync time - a vsync started late or a heavy GS frame: a longer step, then a shorter one - so the game's speed
swayed while the pictures came evenly; when the host could not keep up the steps grew past the vsyncs it lost, and
the game ran fast. Headless (150 .. 400 vsyncs a second) each vsync stepped a third of a frame. The timers now count
the kernel's time, which moves only at the vsyncs, VBLANK's end and the alarms (`kernel_time`, half lines: 525 a
vsync): a vsync is 9609.6 counts, as on an NTSC PS2, whatever the host does. Inside a vsync no time passes; each read
moves the count on by one (up to 256, and never back), so a loop waiting for it to move still ends, and a frame's
work reads close to 0 (an unloaded console). rac1-native's T1 (`runtime/ee/ee_timer.cpp` there, 0x2580 a vsync) does
the same; rac2's copy of that file is not used. `RAC2_TIMER_HOST=1`: the host's clock, as before;
`RAC2_TIMER_LOG=<file>`: a line at each timer restart (the vsync, the host's ms, the timer, the count it was last read
at - for T1 the frame's step x 9609.6).

The game's step a vsync (T1 at the frame's end / 9609.6), level 1, the scripted run, vsyncs 200 .. 2700:

| run | before (the host's clock) | after (the kernel's time) |
|---|---|---|
| headless (`rac2-boot`) | mean 0.326, sd 0.100, 0.01 .. 1.51 | mean 1.000, sd 0.035 |
| the window, V-Sync off, cap 60 | mean 1.006, sd 0.175, 0.19 .. 3.08 | mean 1.000, sd 0.032 |
| the window, the drawing 30 / 5 ms a vsync | mean 1.631, sd 0.785, 0.28 .. 3.11 | mean 1.000, sd 0.032 |

After, the steps are the same in every run (the few off 1.0, 0.18 and 2.0, are the game's own: a load's frames).
Headless runs now step the world a frame a vsync: what a scripted run shows at a given vsync changed (level 22's
pictures are still the same from run to run up to vsync 3000, not after: another cause than the timers).

## The window's frames

- **V-Sync off** (any cap above 30, Unlimited too), **the 30 FPS cap**, and **V-Sync on with the game not locked**: each
  frame waits for the game's next picture (`GameThread::wait_picture`; every 2nd at the cap of 30) and shows it. A GPU
  picture counts at the next vsync's start, when the game thread finds the GS threads done with it: on the game's
  clock, so at full speed the pictures come evenly (the drawing's own end varies with its work: shown as they were
  published, they came 9.8 .. 23.6 ms apart). The picture is taken as soon as it counts, before the frame's own waits
  (taken after them, it was at times the next one, published meanwhile: shown early, the one after shown twice).
  Before, the window's frames ran on a timer of their own (FrameCap at the cap, none at Unlimited): two clocks of
  about 60 Hz, which beat - a picture shown twice and the next never, each time the two passed in phase, often under
  load - and Unlimited showed the same picture hundreds of times a second.
- **V-Sync on, no cap, the game locked** (or the refresh being measured): the display paces the frames (FIFO).
- **A host that cannot keep up** (`PictureSlot`, main.cpp): the pictures come as the GS threads finish them, unevenly -
  the game's 30 frames a second are a heavy vsync (a frame drawn) and a light one (the same frame shown again). Each
  picture is then held until the average interval since the previous one was shown (at most that long after it came),
  so a slower game is shown at an even rate, up to one interval later. At full speed nothing is held.
- No picture for 100 ms (a load): the frame anyway (the UI goes on). The game held by the debug tools: the cap.

`RAC2_WINDOW_PACE=0`: the cap's timer, as before (comparisons); `RAC2_WINDOW_SMOOTH=0`: the pictures shown as they come,
not evened out; `RAC2_DISPLAY_PACE=0`: the game's own clock always.

## From the pad to the screen

With V-Sync on the window presents a frame a refresh, and nothing but the swapchain held it back: its queue was always full.
The frame took the picture to show and read the input first, then waited in `begin_frame()` for an image of the queue. So at
60 Hz the picture and the input were a refresh old when the frame went out and the game's vsync began, and the frame then
waited two more refreshes behind the others. All of it is counted in refreshes: 4 ms each at 240 Hz, 16.7 at 60. The same
program answers much later on a 60 Hz display.

Now, with V-Sync on, the frame waits first (`Renderer::wait_frame`) and takes the picture and reads the input after:

- **Vulkan**: for the present before to be shown (`VK_KHR_present_wait`, where the driver has it), then for the next image.
  Without the extension only for the image: the picture and the input are new, the queue is as long as before.
- **Direct3D 12**: for the swapchain's waitable object, a semaphore of 3 places. A lower limit holds places back
  (src/render/queue_places.h): lowering `SetMaximumFrameLatency` takes none away. Before, `Present` itself waited, with
  the queue's lock held: the game's drawing could not submit meanwhile.
- **Metal**: not changed.

How many frames may be in the queue is `FrameQueue`'s (src/host/frame_queue.h): one of the game's vsyncs, so 1 at 60 Hz, 2 at
120, 4 at 240 (no limit, in practice). When frames are often late with that (a busy GPU; a compositor that says a frame was
shown too late for the next one to be in time) one more is allowed, and the lower limit is tried again after a minute. V-Sync
off: not changed, the frame waits for the game's picture and nothing else.

From a press to the first picture that has it, median. The renderer, `DisplayPace` and `FrameQueue` are the real ones; the game
is a stand-in (its vsync reads the pad at its start, its picture is out 6 ms later) and the display is simulated, a FIFO of 3
images. The game itself adds its own frames to each number, the same before and after:

| display | before | after |
|---|---|---|
| 60 Hz | 90 ms | 41 ms |
| 60 Hz, a compositor that adds a refresh | 107 ms | 58 ms |
| 60 Hz, a driver without `VK_KHR_present_wait` | 90 ms | 58 ms |
| 120 Hz | 50 ms | 32 ms |
| 240 Hz | 32 ms | 24 ms |

The queue stays full on the game's own clock too. The frames that measure the refresh fill it, and two clocks of 60 Hz empty it
by a frame in minutes, or never. How long the present itself takes says nothing of it: on Vulkan the frame waits as it
takes the next image, not in the present.

`RAC2_FRAME_QUEUE=0`: as before (comparisons); `=<n>`: always n frames.

`RAC2_LATENCY=1` measures it in the game, every 10 s (Vulkan with `VK_KHR_present_wait`; Direct3D 12 by DXGI's frame
statistics, src/render/present_statistics.h: the refresh that showed each present; where it cannot, a line says why): from
the input read to the picture made with it shown, and from that picture's present to it shown. The second is the queue: one refresh or less with nothing
waiting, two or more when it is full. In the simulation above at 60 Hz: 82 and 33 ms before, 33 and 17 after (on the
game's own clock 76 to 81 and 33 before, 46 to 49 and 12 to 16 after). Not in it: the press waiting for the frame that reads
it (half a frame on average), the game's own frames after the one that read the pad, the pad's way to the host, and what the
display or a compositor adds after the driver says the picture is shown.

On a Windows laptop (2026-12-26: a 60 Hz panel driven by the Intel GPU, the game on the RTX 3050 Ti, Vulkan, in a window, level 1),
medians: from the input read to its picture shown 133 ms before and 50 after, from the present 83 (five refreshes: the driver
and the compositor hold more than the swapchain's images) and 16. 60 presents a second in both. After the load the limit was 2
for the first half minute (67 ms), then 1.

Direct3D 12 on the same laptop (2026-12-27, the same card), medians: from the input read to its picture shown 99 ms before and 50
after, from the present 49 and 16, at the same 60 presents a second; the same in full screen and back, and in a smaller window.
(With the limit lowered by `SetMaximumFrameLatency` it was 83 and 49: the queue stayed at 3.) At about 4000x2500 pixels the frames
were often late with 1 in the queue and the limit went to 2 by itself: 66 and 33 ms. A change of the window's size puts it back
to 1 at once, and it is raised again only if the frames are still late. The Intel GPU's Vulkan driver has no
`VK_KHR_present_wait`: no limit to the queue there, and no measure.

Linux, a 240 Hz display (2026-12-27: Radeon 890M, XWayland, level 1, a busy host, Vulkan), medians: from the input read to its
picture shown 53 to 58 ms, 53 to 56 with `RAC2_FRAME_QUEUE=0`, 53 to 61 with V-Sync off; 3 to 6 from the present. Nothing gained
and nothing lost: the pictures come 60 times a second and hardly wait. The game's 59.99 vsyncs a second and 0 to 3 late ones
in 600 are as before.

## Measuring it

- **The `[display]` line** (stderr, always): from 2 s to 22 s after the start and after each change of V-Sync or the
  cap - the presents a second, the time between them (median, 5th and 95th percentile), how long the present took, the
  game's pictures shown again and never shown (at the cap of 30 every 2nd is meant to be skipped), the game's vsyncs a
  second and whether they are on the display's refresh.
  Then how long the frame waited before it read the input, and the limit of the queue.
- `RAC2_LATENCY=1`: from the input read to its picture shown (above).
- `RAC2_PACE_STATS=1`: every 600 vsyncs, how many started on the refresh, late, restarted.
- **The profiler** (docs/profiler.md): the window's "Wait: next picture, frame-rate cap"; the drawing's
  "Wait: queue (the window's present)", the time the drawing's submit waited for the queue it shares with the window
  (a present that waits for the display holds it).
- `RAC2_TEST_DRAW_MS=<ms>[,<ms>...]` (testing): the drawing's thread busy that long at each vsync, the list in turn - a
  host that cannot keep up (`30,5`: a heavy vsync and a light one).

## The numbers (2026-10-26, AMD Ryzen AI 9 HX 470 / Radeon 890M, RADV)

Level 1 (Oozla), the scripted run (`tools/test/pad_scripted_run.txt`), `RAC2_RENDERER=mrp` unless said. The window
under XWayland (the session's Wayland socket refused the test runs), 3440 x 1440 (the MRP's frame 3413 x 1440, the
user's 5120 x 1440 screen in Fill Screen at the 21:9 limit); the display was asleep, so the compositor did not compose
and V-Sync on could not be measured on screen (FIFO there: one present a second; the game held 59.9 vsyncs a second on
its own clock, before and after). The `[display]` line, 20 s:

| case | before | after |
|---|---|---|
| V-Sync off, cap 60 | 60.0 presents/s, 16.52 .. 16.83 ms apart; 4 pictures shown twice, 2 never | 60.0, 16.38 .. 17.02 ms; 0, 0 |
| V-Sync off, Unlimited (the replica) | 377 .. 633 frames/s, the same picture | 59.9, 16.53 .. 16.86 ms; 0, 0 |
| V-Sync off, cap 30 | 30.0, 33.21 .. 33.48 ms | 30.0, 33.19 .. 33.58 ms (every 2nd picture) |
| cap 60, the process on 2 cores | 60.0; 25 shown twice, 23 never | 59.9, 16.53 .. 16.87 ms; 0, 0 |
| cap 60, on 1 core | 60.0; 48 shown twice, 46 never | 59.9, 16.03 .. 17.27 ms; 0, 0 |
| cap 60, drawing 30 / 5 ms a vsync (52 vsyncs/s) | 60.0; 493 shown twice, 335 never | 51.4, 18.3 .. 22.5 ms; 0, 14 (as they come: 4.8 .. 33.5 ms) |
| cap 60, drawing 25 ms a vsync (37.8 vsyncs/s) | 59.9; 474 shown twice | 37.8, 25.0 .. 27.6 ms; 0, 0 |

The game's vsyncs: 59.9 .. 59.94 a second in every case at full speed, before and after. `DisplayPace` on a synthetic
window (FIFO at a given refresh, its frames late at times; the class itself, 5 s each): 60, 120, 239.9 Hz keeping up:
locked, 60.00 / 60.00 / 59.98 ticks a second; 239.9 Hz missing 3 % or half of the refreshes: locked, 59.98 / 58.98;
239.9 Hz showing every 2nd refresh: not locked (before: taken for 120 Hz, locked at 2); 144 Hz: never.

**Where the time goes.** Headless (`rac2-boot`, unpaced: as fast as the slowest stage), level 1, vsyncs 1000 .. 2000:

| | vsyncs/s | GS replica (CPU) a vsync | game code | the GPU a vsync |
|---|---|---|---|---|
| the replica, 1x | 202 | 4.96 ms (99 % busy) | 0.51 ms | 0.81 ms |
| the replica, 3x (the window's at 1440 lines) | 361 | 2.77 ms (99 %) | 0.44 ms | 2.44 ms |
| the MRP, 3413 x 1440 | 299 | 3.35 ms (99 %) | 0.48 ms | 2.41 ms |

The bottleneck is the GS replica's thread (GIF data into primitives, the textures decoded), 3 .. 5 ms a vsync on
average, 10 .. 37 ms at its worst; the GPU 0.8 .. 2.5 ms a vsync at the window's resolution, the window's own thread
0.6 ms a frame and its GPU work (the picture, the UI) 0.15 .. 0.5 ms. The window is not slower than headless: headless
runs unpaced, at 1 / the GS replica's time; the window is paced to 59.94 and has about 3x that in hand here (its
threads waited 15 ms of each 16.7).

After d8c233e / f4a80a0 (`mrp/frame`): the window (V-Sync off, cap 60, 3440 x 1440) 59.9 vsyncs a second with either
renderer, presents 16.48 .. 16.89 ms apart, no picture shown twice or never, the GPU the busiest at 10 .. 11 %; headless
with the window's wide view (`RAC2_ASPECT=2.37`), vsyncs 1000 .. 2000: the MRP at 3413 x 1440 404 a second, the
replica at 3x 356 (the GS replica 99 % busy in both).

**The 25.8 vsyncs a second the user saw** (5120 x 1440 full screen, native Wayland, the display on, the profiler's
bars long for the drawing, the GS replica and the GPU) did not show here at the same picture size: 60 vsyncs a second
with the GPU 14 % busy. Left to tell apart on that machine: (1) the present waiting for the compositor while it holds
the queue the drawing submits to (Mesa's Wayland WSI can wait in `vkQueuePresentKHR`): the drawing's "Wait: queue (the
window's present)" stage shows it; (2) the compositor composing 5120 x 1440 at 240 Hz on the same iGPU (the GPU's
bar; the kernel's figure counts this process only); (3) a heavier scene than the scripted run's (rain: the GS replica's
worst). The `[display]` line and `RAC2_PROFILER_DUMP=600` from such a run say which.
