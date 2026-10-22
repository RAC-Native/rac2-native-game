# Hand ports and the oracle

A hand port is one of the game's functions rewritten by hand in C++ (`src/game/`). It runs in place of the function
the recompiler generated, and it is proved by the oracle: on the game's own calls, the original function runs on the
EE interpreter from the same state, and the port must leave the same memory and the same registers for the caller.

## Writing a port

1. Pick the function: its image (`core` for the resident code, `front`, `level01` ... `level26`) and address. The
   generated C++ (`build/gen/<image>/fn_*.cpp`, `f_<address>`) has its MIPS as comments.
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
4. Run the recompiler again (`python3 tools/recomp/recomp.py <iso> build/gen`) and build.
5. Prove it, on levels that call it:

   ```sh
   RAC2_ORACLE=rand RAC2_WARP=22 RAC2_NO_AUDIO=1 build/rac2-boot <iso> --frames 4000
   ```

   `[oracle] rand (core 0x001163b0): 1000/1000 cases match`. A case that differs is printed with its arguments, the
   registers that differ, and the first memory words that differ (the original's value and the port's).

The port is done when the oracle shows no differences on the levels that call it.

VU0 macro code (`lqc2`, `vmul`, `vrsqrt`, ...) is ported with `src/game/vu0_math.h`: VU0's operands and results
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
or the IOP (DMA, syscalls, SIF) cannot be checked yet. VU0 micro programs on the interpreter use its own micro memory.
A difference written by another thread in the meantime (the GS, the IOP) would show up as a false one.
