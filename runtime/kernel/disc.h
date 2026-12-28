// The disc: the game's CD / DVD reads served from the user's ISO image (the host stands in for
// the IOP's CDVD driver). Sectors are 2048 bytes.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace rac2 {

// The ISO's path: $RAC2_ISO, else the setup's link to the image (assets/iso/rac2-ntsc-u.iso, or
// assets/iso/rac2-pal.iso for the PAL disc), else the path written in disc_path_file() (where the setup
// could not make the link: Windows).
std::string disc_path();
// assets/iso/disc-path.txt: the image's path, one line, written by the setup when it cannot link it.
const char* disc_path_file();
// The disc's boot ELF as its SYSTEM.CNF names it (BOOT2 = cdrom0:\XXXX_NNN.NN): "SCUS_971.99" on the
// NTSC-U disc (SCUS-97199), "SCES_509.16" on the PAL one (SCES-50916); "SCUS_971.99" when the disc cannot be read.
// Read once, through its own handle (the game's reads are not touched).
const std::string& disc_boot_elf();
// The disc is not the NTSC-U build the ports are written against (the PAL disc): the ports' overlay
// addresses go through the region's maps on every level, Veldin's included (src/game/ovl/ovl_reloc.cpp).
bool disc_other_region();
// Opens the ISO (default disc_path()). False if it cannot be read.
bool disc_open(const std::string& path = "");
bool disc_is_open();
// (testing, RAC2_DISC_LOG) says a read on stderr
void disc_log_read(uint32_t lba, uint32_t sectors);
// Reads `sectors` sectors from `lba` to the host buffer `dst`. False past the end of the image.
bool disc_read(uint32_t lba, uint32_t sectors, void* dst);
// The mods' sectors over what a read of the image gave (mods.h sets it; null: nothing is done). 
using DiscSectorsHook = void (*)(uint32_t lba, uint32_t sectors, void* dst);
void disc_set_sectors_hook(DiscSectorsHook hook);
// Reads from the image itself, never through the mods.
bool disc_read_image(uint32_t lba, uint32_t sectors, void* dst);
// The hook called on `bytes` read from sector `lba`, for the reads that do not go through disc_read (rc_iop.cpp); a last sector read in
// part keeps its part. Before languages_after_read, whose table of contents wins.
void disc_mods_after_read(uint32_t lba, uint64_t bytes, uint8_t* dst);
// Reads to EE memory at `ee_dst`.
bool disc_read_ee(uint32_t ee_dst, uint32_t lba, uint32_t sectors);
// (testing) called after each disc_read_ee with its sectors and destination, when set (rc_iop: RAC2_WARP)
extern void (*g_disc_read_ee_hook)(uint32_t lba, uint32_t sectors, uint32_t ee_dst);
// The host asks its OS to read these sectors ahead (into its page cache, in the background): a load about
// to read them (a level's files at the level exit's start). Nothing is read into the game's memory.
void disc_will_need(uint32_t lba, uint32_t sectors);
// Whether `level` (0..18) has a level header in the disc's table of contents (sector 1500).
bool disc_has_level(int level);
// Reads `level`'s sectors straight from the disc into `out`, with the 48-byte level header sector in front
// (data at +0x10/+0x14, gameplay NTSC at +0x18/+0x1c, PAL at +0x20/+0x24, occlusion at +0x28/+0x2c).
bool disc_read_level_wad(int level, std::vector<std::byte>& out);
// Reads only `level`'s data header and overlay executable from the disc into `out`.
bool disc_read_level_overlay(int level, std::vector<std::byte>& out);

}  // namespace rac2
