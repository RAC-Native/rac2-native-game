// What the engine's EE memory (rac/ps2/ee_memory.cpp) asks of the game.
#include <string>

namespace rac2 {

std::string disc_boot_elf_path();
bool bridge_guard_init();

// A boot ELF on the host's disk to start the RAM with: none, the boot reads it from the player's disc (src/host/boot_main.cpp).
std::string disc_boot_elf_path() { return {}; }
// RAC1's checker of its ports' accesses: RAC2 has none.
bool bridge_guard_init() { return false; }

}  // namespace rac2
