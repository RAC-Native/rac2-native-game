# Hand ports and the oracle

A hand port is one of the game's functions rewritten by hand in C++ (`src/game/`). It runs in place of the function
the recompiler generated, and it is proved by the oracle: on the game's own calls, the original function runs on the
EE interpreter from the same state, and the port must leave the same memory and the same registers for the caller.

## Writing a port

1. Pick the function: its image (`core` for the resident code, `front`, `level01` ... `level26`) and address. The
   generated C++ (`build/gen/<image>/fn_*.cpp`, `f_<address>`) has its MIPS as comments;
   the levels' in the setup's `build/gen` have none, as what they share is written once (`build/gen/fold`): to read a level,
   translate into a folder apart (`python3 tools/recomp/recomp.py <iso> <folder> level01`).
2. Write it in `src/game/` with `// orig: 0xADDR` above it (`front:0xADDR` for the front end, `L<n>:0xADDR` for level
   n's overlay). It keeps the original's control flow and its state
   at the same EE addresses (`rc::rd` / `rc::wr`). It sets what the caller reads back: `$v0` (`c.set32(2, ...)`) or
   `$f0`. It leaves `$s0`..`$s7`, `$gp`, `$sp`, `$fp` and `$ra` as it found them. It does not keep the original's
   stack frame.
3. Declare it in `src/game/ports.h`, register it in `src/game/ports.cpp` (`rc::register_port`, with a name for the
   oracle and what it returns), and add it to `tools/recomp/overrides.txt`, so that the generated code's direct calls
   reach it through the dispatch.

   The engine's code is linked again into every level's overlay and the front end, each at its own addresses. A
   function there is listed as `same <image> <address>` (one level's address): the recompiler finds every copy of its
   code, word for word, in the other images (`same as level22 0x002f3d60: 28 images`), and the port replaces them
   all. A copy whose code differs (a call or a global at another address) is not found, so for now this covers
   functions that only reach their arguments: math, list and string helpers.
4. Run the setup (`./setup.sh`: it translates the code again, as `overrides.txt` changed, and builds).
5. Prove it, on levels that call it:

   ```sh
   RAC2_ORACLE=rand RAC2_WARP=22 RAC2_NO_AUDIO=1 build/rac2-boot <iso> --frames 4000
   ```

   `[oracle] rand (core 0x001163b0): 1000/1000 cases match`. A case that differs is printed with its arguments, the
   registers that differ, and the first memory words that differ (the original's value and the port's).

The port is done when the oracle shows no differences on the levels that call it.

VU0 macro code (`lqc2`, `vmul`, `vrsqrt`, ...) is ported with `src/game/math/vu0_math.h`: VU0's operands and results
clamped as the generated code does, so the port matches bit for bit. The VU0 registers the original leaves behind
are not compared: the port says, in its comment, that no caller reads them (a check of the callers in the generated
code).

## How the oracle checks a call

`runtime/recomp/rc_oracle.cpp`. With `RAC2_ORACLE` naming a port, the dispatch reaches it through a trampoline that
checks one call in `RAC2_ORACLE_EVERY` (97 by default), up to `RAC2_ORACLE_CASES` cases (1000):

1. The original function runs on the EE interpreter (`runtime/ee/ee_interpreter`) from a copy of the generated code's
   registers and VU0 state, on the game's memory. The interpreter logs every write with the bytes it replaced.
2. The memory it left (RAM and scratchpad) is kept, then its writes are undone.
3. The port runs on the game's state, and the game goes on from what the port left.
4. Compared: `$v0` or `$f0`, the registers a callee keeps, and all of RAM and the scratchpad, except 64 KB below the
   caller's `$sp` (the original's own stack frame).

`RAC2_ORACLE=all` checks every port. The functions a checked port calls run as they are (generated, or ported and
unchecked).

Limits, for now: the interpreter runs the original's callees too, so a function that reaches the hardware, the kernel
or the IOP (DMA, syscalls, SIF) cannot be checked by it: a function that starts DMA is checked by the port
checker (below). VU0 micro programs on the interpreter use its own micro memory.
A difference written by another thread in the meantime (the GS, the IOP) would show up as a false one.

## Ports that start DMA: the port checker

`runtime/recomp/rc_port_check.cpp`. The oracle cannot run a function that starts DMA on the interpreter; the port
checker runs both functions natively instead, one after the other from the same state, on the game's own calls. The
render path's ports (`render_frame`, the passes, the moby loop: docs/port-render-inventory.md) are proved with it.

```sh
RAC2_PORT_CHECK=dma_send,vif0_send RAC2_WARP=1 RAC2_NO_AUDIO=1 build/rac2-boot <iso> --frames 5000
```

```
[port-check] dma_send (core 0x00127220, 1 image): 200/200 calls match; DMA transfers compared: VIF1 200 (200 end interrupts held to the replay); the port's results kept
[port-check] vif0_send (level01 0x003712d8, 1 image): 200/200 calls match; DMA transfers compared: VIF0 200; the port's results kept
```

A port is checked by its name in `src/game/ports.cpp` (`rc::register_port`, as for the oracle): nothing else to add.
A function whose copies differ in their globals (no `same` line) is registered with `rc::register_port_copies` and
the images' table's addresses (`src/game/image_table.h` `register_copies`, docs/image-table.md): checked the same way.

The switches:

| | |
|---|---|
| `RAC2_PORT_CHECK=<name>[,<name>...]` or `all` | the ports checked (their names in `src/game/ports.cpp`; a port named here is not the oracle's) |
| `RAC2_PORT_CHECK_EVERY=<n>` | one call in n checked (default 1) |
| `RAC2_PORT_CHECK_VSYNCS=<a>-<b>` | only the calls in vsyncs a..b (default all) |
| `RAC2_PORT_CHECK_CASES=<n>` | the calls checked per port (default 200); then the port just runs |
| `RAC2_PORT_CHECK_KEEP=original` | the game goes on from the original's results (default: the port's) |
| `RAC2_PORT_CHECK_SHOW=<n>` | the differing calls printed per port (default 3) |
| `RAC2_PORT_CHECK_VU=1` | VU0's registers compared too at the call's end: vf0 .. vf31 and ACC (every lane), vi, Q / I / R / P, the MAC / status / clip flags (without it only VU0's data and micro memory) |

A checked call:

1. **The state before** is kept: EE RAM and the scratchpad (a 32 MB copy), VU0 (registers, data and micro memory, a
   running micro program) with VIF0's registers, and the hardware registers `rc_hw` keeps (the DMAC's, the timers', the
   GS's privileged ones).
2. **The generated function** runs with the DMA captured (`rc_hw.h` `hw_capture`): each transfer it starts is kept as the
   DMAC walks it (channel, CHCR / MADR / QWC / TADR as started, then each tag's VIF codes and each data block with its
   address and its tag's). VIF1's and GIF's data are not handed to their sinks (the GS replica, the VU1 stage); VIF0's
   (VU0: the code waits for it, `vif0_send`) and the scratchpad's (memory copies the code reads back) run as always.
   The transfers' end interrupts are held. The registers, the memory pages it changed, the hardware registers and VU0
   are kept, then the state before is put back.
3. **The port** runs from that state, captured the same way.
4. **Compared**: `$v0` / `$f0` (as registered), `$s0`..`$s7`, `$gp`, `$sp`, `$fp`, `$ra` (the original's as it returned:
   hand-written assembly may leave another than the caller's, the tie stages' subroutines); RAM and the scratchpad (not the
   64 KB below the caller's `$sp`, the original's frame, as the oracle); the transfers, in order: each one's channel and
   registers, its pieces, their bytes (the first difference: the transfer, the piece, the address, both words); the
   hardware registers; VU0's data and micro memory (not its registers, as the oracle).
5. **The kept run** (the port's, or the original's with `RAC2_PORT_CHECK_KEEP=original`: its memory, registers and VU0 put
   back) has its VIF1 / GIF transfers handed on to the sinks, in order, from memory where it still holds their bytes, and
   its held interrupts raised (`hw_replay`).

A differing call is printed as the oracle's are: the call (its number among the port's calls), the image and address,
the vsync, the caller and the arguments, then each difference with both values:

```
[port-check] dma_send_broken: call 1 (core 0x00127220, vsync 8, ra 002fc378, a0 10009000 a1 00354000 a2 00000730 a3 00008001) differs:
  DMA transfer 0 (VIF1, tadr 00354000), piece 0 (tag codes at 00354008, tag 00354000): [0035400c]: original 50000006, port 50010006
[port-check] vif0_send_broken: call 1 (level01 0x003712d8, vsync 3943, ra 002f6418, a0 00100ae0 a1 800c1006 a2 000c0000 a3 000003c0) differs:
  DMA transfer 0: original VIF0 chcr 00000145 madr 00100ae0 qwc 0 tadr 00100ae0 (2 pieces), port VIF0 chcr 00000105 madr 00100ae0 qwc 0 tadr 00100ae0 (1 pieces)
  [hw 10008000]: original 70000045, port 70000005
  VU0 micro memory differs
```

A memory difference reads `[001b2cc8]: original ..., port ...` (up to 8 words, then a count), a register one `v0: original
..., port ...`. Only the first DMA difference is printed: the transfers after it mostly follow from it.

**The checker's own proof** (`src/game/ovl/dma_send.cpp`, three small ports that start DMA, and copies of them broken on
purpose; level 1, `RAC2_VCLOCK=1`):

- The real ports match on every call: `dma_send` (libdma's chain send, the frame's VIF1 chain) 4332 / 4332, `vif0_send`
  1061 / 1061, `gif_send` 1 / 1; the EE's RAM at vsync 4400 is the same, byte for byte, as a run without the checker.
- `RAC2_PORT_CHECK_SELFTEST=1` puts the broken copies the switches name in place of the real ones: `dma_send_broken` (a VIF
  code in the chain's first tag changed while the DMA walks the chain, then put back: the memory each leaves is the same,
  only the transfer differs), `gif_send_broken` (the same with a byte of the GIF packet), `vif0_send_broken` (the chain
  sent without TTE). Every call of each is caught. With `RAC2_PORT_CHECK_KEEP=original` and every call checked
  (`RAC2_PORT_CHECK_CASES=1000000`: a broken port left to run unchecked breaks the game), the RAM at vsync 4400 is again
  the same as a run without the checker: the state put back and the transfers replayed are exact.
- `rand_broken` (no DMA: rand's result off by one when its low byte is 0), with `EVERY=1` and 5000 cases: the oracle and
  the checker find the same 20 calls (64, 320, ...) with the same values; the real `rand` matches 5000 / 5000 in both.

```sh
RAC2_PORT_CHECK_SELFTEST=1 RAC2_PORT_CHECK=dma_send_broken,vif0_send_broken RAC2_PORT_CHECK_KEEP=original \
  RAC2_PORT_CHECK_CASES=1000000 RAC2_WARP=1 RAC2_NO_AUDIO=1 build/rac2-boot <iso> --frames 4500
```

Limits:

- A call that lets another thread run (a semaphore wait, the kernel's spin wait) cannot be put back: when the original's
  does, the call is the original's, counted as not checked; when only the port's does, it is a difference.
- The held interrupts change the timing: a DMA end handler runs after the call, not inside it. A function that waits
  for its own VIF1 / GIF transfer's effect (a GS FINISH, a readback) would wait for ever: those are not captured yet.
- Host hooks inside the call (`tools/recomp/fixes.py`'s: the widened view, the HUD's sides, the MRP's moby records) run in
  both runs; one that adds up (the moby skinning's records) sees the call twice. IOP calls (`sceSifCallRpc`) run twice.
- The COP0 count (`mfc0 $9`) moves on at each read (the host's clock, or `RAC2_VCLOCK=1`'s): a function that reads it
  sees other values in the port's run.
- Each checked call copies and compares 32 MB (a few ms): fine for a frame's functions; for a function called
  thousands of times a frame, sample it (`RAC2_PORT_CHECK_EVERY`). The time it takes moves the GS threads against the
  game's: a frame dumped (`RAC2_DUMP_FRAMES`) just after checked calls can differ by a few pixels from a run without
  them, as it does with any port checked (`rand` too); the EE's memory does not.
