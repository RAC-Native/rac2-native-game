// rac2-modcook <mods> <builds> <data root> <engine tools>: each mod's folder under <mods> (the game's mods/) cooked into <builds>/<mod>/
// (assets/generated/mods/<mod>/, where runtime/kernel/mods.cpp reads it) by the engine (rac::mods::cook_all, its docs/mods-menu.md):
//   textures   <mod>/textures/<path>/ (a folder the engine's tools/cook/textures.py exported) -> textures/<path>.mrpt
// Exit code 0 when every step of every mod cooked (or was up to date), 1 when one failed (the others still cooked).
#include <runtime/kernel/mod_steps.h>

#include <cstdio>

int main(int argc, char** argv) {
    if (argc != 5) {
        std::fprintf(stderr, "usage: rac2-modcook <mods> <builds> <data root> <engine tools>\n");
        return 2;
    }
    return rac::mods::cook_all(rac2::mod_steps(), argv[1], argv[2], argv[3], argv[4]) == 0 ? 0 : 1;
}
