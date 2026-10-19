// rac2-boot: the recompiled game headless (ADR 1). It loads the boot ELF from the player's ISO into EE RAM as the
// PS2's loader does (its PT_LOAD segments), registers the generated code, and runs the EE kernel for N vsyncs.
//
// usage: rac2-boot <iso> [--frames N] [--trace-syscalls] [--trace-iop]
#include "host/game.h"

#include <formats/iso9660.h>
#include <runtime/recomp/rc_iop.h>
#include <runtime/recomp/rc_kernel.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: rac2-boot <iso> [--frames N] [--trace-syscalls] [--trace-iop]\n");
        return 2;
    }
    int frames = 60;
    for (int i = 2; i < argc; ++i) {
        if (std::strcmp(argv[i], "--frames") == 0 && i + 1 < argc) frames = std::atoi(argv[++i]);
        else if (std::strcmp(argv[i], "--trace-syscalls") == 0) rac2::rc::kernel_trace(true);
        else if (std::strcmp(argv[i], "--trace-iop") == 0) rac2::rc::iop_trace(true);
    }
    rac2::formats::Iso iso;
    if (!iso.open(argv[1])) {
        std::fprintf(stderr, "rac2-boot: %s\n", iso.error().c_str());
        return 1;
    }
    std::string error;
    if (!rac2::host::game_boot(iso, argv[1], error)) {
        std::fprintf(stderr, "rac2-boot: %s\n", error.c_str());
        return 1;
    }
    std::vector<uint32_t> picture;
    int pw = 0, ph = 0;
    for (int f = 0; f < frames; ++f) {
        bool running = true;
        rac2::host::game_vsync(picture, pw, ph, running);
        if (!running) {
            std::printf("rac2-boot: the game exited at vsync %llu\n", static_cast<unsigned long long>(rac2::rc::kernel_vsyncs()));
            return 0;
        }
    }
    std::printf("rac2-boot: %d vsyncs\n", frames);
    return 0;
}
