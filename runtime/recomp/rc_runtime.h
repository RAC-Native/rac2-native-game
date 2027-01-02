// The run-time side of the recompiled code (ADR 1): the EE context, memory access, the dispatch of calls by
// address across the resident code and the loaded overlay, and the services the generated code calls
// (syscalls, COP0, COP2 / VU0).
#ifndef RAC2_RUNTIME_RECOMP_RC_RUNTIME_H
#define RAC2_RUNTIME_RECOMP_RC_RUNTIME_H

#include <runtime/vu/vu0.h>
#include <runtime/ee/ee_interpreter.h>  // EeCpu
#include <runtime/kernel/ee_memory.h>

#include <cstdint>
#include <string>
#include <cstring>
#include <vector>

#define RC_INLINE [[gnu::always_inline]] inline
#if defined(__clang__)
#define RC_TAIL [[clang::musttail]]
#else
#define RC_TAIL
#endif

namespace rac2::rc {

using Ctx = EeCpu;
using Fn = void (*)(Ctx&);

// --- memory: RAM (the low 32 MB) and the scratchpad inline, everything else (mirrors, registers) in rc_runtime.cpp ---------
template <typename T> T rd_slow(uint32_t a);
template <typename T> void wr_slow(uint32_t a, T v);
u128 rd128_slow(uint32_t a);
void wr128_slow(uint32_t a, const u128& v);

template <typename T> RC_INLINE T rd(uint32_t a) {
    if (a < 0x02000000u) {
        T v;
        std::memcpy(&v, ee_detail::g_ram + a, sizeof(T));
        return v;
    }
    if (a - SPR_BASE < SPR_SIZE) {  // the scratchpad
        T v;
        std::memcpy(&v, ee_detail::g_spr + (a - SPR_BASE), sizeof(T));
        return v;
    }
    return rd_slow<T>(a);
}
template <typename T> RC_INLINE void wr(uint32_t a, T v) {
    if (a < 0x02000000u) {
        std::memcpy(ee_detail::g_ram + a, &v, sizeof(T));
        return;
    }
    if (a - SPR_BASE < SPR_SIZE) {
        std::memcpy(ee_detail::g_spr + (a - SPR_BASE), &v, sizeof(T));
        return;
    }
    wr_slow<T>(a, v);
}
RC_INLINE u128 rd128(uint32_t a) {
    if (a < 0x02000000u) {
        u128 v;
        std::memcpy(&v, ee_detail::g_ram + a, 16);
        return v;
    }
    if (a - SPR_BASE < SPR_SIZE) {
        u128 v;
        std::memcpy(&v, ee_detail::g_spr + (a - SPR_BASE), 16);
        return v;
    }
    return rd128_slow(a);
}
RC_INLINE void wr128(uint32_t a, const u128& v) {
    if (a < 0x02000000u) {
        std::memcpy(ee_detail::g_ram + a, &v, 16);
        return;
    }
    if (a - SPR_BASE < SPR_SIZE) {
        std::memcpy(ee_detail::g_spr + (a - SPR_BASE), &v, 16);
        return;
    }
    wr128_slow(a, v);
}

// Hardware registers (0x1000_0000 .. 0x1200_ffff, physical): the hardware layer installs these.
struct Hw {
    uint32_t (*read32)(uint32_t phys) = nullptr;
    void (*write32)(uint32_t phys, uint32_t v) = nullptr;
    void (*write128)(uint32_t phys, const u128& v) = nullptr;  // (FIFOs: VIF0 / VIF1 / GIF / IPU)
    u128 (*read128)(uint32_t phys) = nullptr;
};
extern Hw g_hw;

// --- calls by address -------------------------------------------------------------------------------------------
// The function at `addr` in the resident code or the loaded overlay (the overlay is identified again when the
// code there changed: rc::overlay_changed). An address with no function is fatal (it names the address and the
// caller: a function the discovery missed goes into tools/recomp/seeds).
Fn lookup(uint32_t addr);
RC_INLINE void call(Ctx& c, uint32_t addr) { lookup(addr)(c); }
// The overlay region was written (FlushCache after the loader's copy): the next lookup there identifies it again.
void overlay_changed();
// The name of the overlay identified last ("front", "level00" ... "level26"); nullptr before the first.
const char* overlay_name();

// An image of generated code: its functions (sorted by address), its code range and the hash of that range's bytes.
struct FnEntry {
    uint32_t addr;
    Fn fn;
};
struct ImageDesc {
    const char* name;
    uint32_t text_lo, text_hi;  // own code
    uint64_t text_hash;         // fnv1a64 of the bytes
    const FnEntry* fns;
    uint32_t nfns;
};
void register_image(const ImageDesc* d);
// Called with an overlay's name when it is found in memory, before any of its code runs: the levels' code folded into one body a
// function (the engine's docs/codegen.md) takes that level's numbers there (img_fold::fold_select). Null: none.
void set_image_select(void (*select)(const char* image));
// A hand port (src/game, `// orig:`) in place of the generated function at addr in the named image ("core",
// "front", "level01", ...); it wins over the generated one in the dispatch.
void register_override(const char* image, uint32_t addr, Fn fn);
// The generated function at addr in the named image (an override's way to the original), or null.
Fn generated(const char* image, uint32_t addr);
// (the generated images' registration, tools/recomp/overrides.txt `same`) the function at addr in image has the same
// code as the one at ref_addr in ref_image: a port of that one replaces it too
void register_same(const char* ref_image, uint32_t ref_addr, const char* image, uint32_t addr);
struct Site {
    const char* image;
    uint32_t addr;
};
// The copies of the function at addr in image registered with register_same (none: it has no `same` line).
std::vector<Site> same_sites(const char* image, uint32_t addr);

// --- services -----------------------------------------------------------------------------------------------------
void syscall(Ctx& c, uint32_t pc);           // the number is in v1 (the libkernel stubs)
void brk(Ctx& c, uint32_t pc, uint32_t code);
[[noreturn]] void bad(Ctx& c, uint32_t pc, uint32_t insn, const char* why);
uint32_t mfc0(int reg);
// The EE's clock (Count, the timers) in ns: the host's; (testing) RAC2_VCLOCK=1 a virtual one, the vsyncs' 1/60 s plus
// 1 us at each read, so that two headless runs of the same input are the same run (their EE memory compared byte for byte)
uint64_t clock_ns();
void mtc0(int reg, uint32_t v);
void cop2(Ctx& c, uint32_t insn);            // a COP2 macro operation or transfer (VU0)
// VU0's registers for a macro operation the recompiler wrote inline: a running micro program goes to its end first (as rc::cop2)
inline VUState& vu0_sync() {
    vu0::Vu0& v = vu0::global();
    if (v.run.running()) vu0::drain();
    return v.st;
}
// VU0's registers for a QMFC2 / QMTC2 the recompiler wrote inline: with the interlock bit a running program ends first
inline VUState& vu0_xfer(bool interlock) {
    vu0::Vu0& v = vu0::global();
    if (interlock && v.run.running()) vu0::drain();
    return v.st;
}
void vcallms(Ctx& c, uint32_t start);        // VCALLMS imm (start in instructions)
void vcallmsr(Ctx& c);                       // VCALLMSR: CMSAR0
void lqc2(int vf, const u128& v);
// (tools/recomp/fixes.py hooks, rc_game.cpp) the camera's projection: its horizontal view widened for the host's picture
void wide_view_in(Ctx& c);
// (the MRP, tools/recomp/fixes.py _moby_skin; rc_mrp.cpp) the moby skinning's loop: a record's pose done, its skinning done
void moby_pose(Ctx& c);
void moby_skinned(Ctx& c);
void shadow_probe(Ctx& c);  // (testing, RAC2_SHADOW_PROBE) level01's skinning at its shadow mesh phase
// (the function it is in; the two its side scale +0xb8 is derived through, from +0xb0)
void wide_view_out(Ctx& c, uint32_t projection, uint32_t side_a, uint32_t side_b);
void wide_view_end(Ctx& c);  // (its return)
// (fixes.py _render_window) the frame's drawing starts, ends: the widened projection only in between
void view_window_open(Ctx& c);
void view_window_close(Ctx& c);
// (fixes.py _moby_side) the moby pass's side test, on the path that draws a moby: again with the 4:3 scales; after it
void fade_in(Ctx& c);         // (fixes.py _fades) the screen's fades without their frames, when set (rc_game.h set_fast_fades)
void vendor_items_in(Ctx& c);  // (fixes.py _vendor, rc_vendor.cpp) Buy All Ammo, the vendor's entry
void vendor_list_in(Ctx& c);
void vendor_keys_in(Ctx& c);
void vendor_buy_in(Ctx& c);
void vendor_name_in(Ctx& c);
void vendor_price_in(Ctx& c);
void fix_museum_shortcut(Ctx& c);  // (fixes.py _bug_fixes, rc_bug_fixes.cpp) Options > Gameplay, the original's own bugs
void fix_museum_arrival(uint32_t moby);
void fix_museum_exit(Ctx& c);
void fix_museum_unlock(Ctx& c);
void fix_sinking(Ctx& c, uint32_t offset_at);
void fix_outfit_message(Ctx& c);
void fix_camera_shot(Ctx& c, uint32_t set_state);
void fix_aranos_wrench(Ctx& c);
void armor_shop_clear(Ctx& c);  // (fixes.py _armor_shop, rc_vendor.cpp)
void rings_fill_out(Ctx& c);  // (fixes.py _rings, rc_rings.cpp) the quick select's three rings
bool rings_commit_in(Ctx& c);
void rings_update_in(Ctx& c, uint32_t sound_fn);
void rings_draw_in(Ctx& c, uint32_t text_fn);
uint32_t rings_item(Ctx& c, uint32_t w);
void rings_place_in(Ctx& c);
void rings_add_in(Ctx& c);
void rings_new_game();
void rings_let_go();
void rings_page_in(Ctx& c, uint32_t sound_fn);
void rings_save_copy(Ctx& c);
struct WeaponBindings {
    uint32_t page, weapons, gadgets, sound, text, objects, held, base_item, bar;
    uint32_t fn(uint32_t reference) const { return page + reference - 0x4384d0; }
    bool valid() const;
};
bool quick_input(Ctx&, WeaponBindings);
bool quick_grid(Ctx&, bool, WeaponBindings);
void quick_owned(Ctx&);
void quick_cursor(Ctx&, bool);
void weapons_input(Ctx&, WeaponBindings);
void weapons_selected(Ctx&);
void weapons_owned(Ctx&, bool);
void weapons_ammo(Ctx&);
bool weapons_grid(Ctx&, WeaponBindings);
uint32_t menu_string(const std::string& text);  // (rc_menu.cpp) a text of the host's for a page of the game's: its place
void skip_scenes_in(Ctx& c);  // (fixes.py _skip_scenes) Start may end any scene or movie, when set (rc_game.h set_skip_scenes)
void moby_side_in(Ctx& c);
void moby_side_out(Ctx& c);
void wide_hud_scale(Ctx& c);
// (fixes.py _wide_hud) the HUD's model draw starts, returns: the 2D packets' cursor, the 3D's (at gp + gp_cursor)
void hud_model_in(Ctx& c, uint32_t cursor, uint32_t gp_cursor);
void hud_model_out(Ctx& c, uint32_t cursor, uint32_t gp_cursor);
// (fixes.py _hud_sides, rc_game.cpp) the HUD's slot and widget draws: the 2D packet cursor's word before and after one
void hud_slot_in(Ctx& c, uint32_t cursor);
void hud_slot_out(Ctx& c, uint32_t cursor);
void hud_widget_in(Ctx& c, uint32_t cursor);
void hud_widget_out(Ctx& c, uint32_t cursor);
void hud_element_in(Ctx& c, uint32_t cursor, uint32_t side);
void hud_element_out(Ctx& c, uint32_t cursor);
void hud_lock_in(Ctx& c, uint32_t cursor);   // (fixes.py _lock_box)
void hud_lock_out(Ctx& c, uint32_t cursor);
// (fixes.py _d2_rect, rc_2d.cpp) the textured rectangle's 2D call starts, returns: its primitive made from its arguments, handed to
// the MRP in its packet's place (runtime/mrp/d2_native.h)
void d2_rect_in(Ctx& c, uint32_t cursor);
void d2_rect_out(Ctx& c, uint32_t cursor);
// (fixes.py _options_menu, rc_menu.cpp) Options > Graphics: the text lookup (true: answered, v0 set), the list widget's
// set-lists and update, the Camera widget's update and draw (true: our page's, done)
void text_read(Ctx& c, int to);  // (fixes.py _corrected_texts) a hint's string read from the table, its entry at v0, into register `to`
bool menu_text(Ctx& c);
void menu_lists(Ctx& c, uint32_t help_tables, uint32_t icon_tables);
void menu_list_update(Ctx& c);
bool menu_page_update(Ctx& c, uint32_t self, uint32_t state, uint32_t snd);
bool menu_page_draw(Ctx& c, uint32_t self, uint32_t state);
// (fixes.py _options_menu) the game's own 16:9 hidden: the Camera page's last row's draw (its text emptied), the display
// list (16:9, Progressive Scan, Vibration, Subtitles) as it is set (the first two dropped)
void menu_wide_row(Ctx& c);
void menu_row(Ctx& c, int k);
void menu_title_update(Ctx& c);  // (the title's Options list: the window over our pages)
// the title's Options list set; the menu's state, the function it is in (its page's handler), the Camera page
void menu_display_list(Ctx& c, uint32_t state = 0, uint32_t enter = 0, uint32_t camera = 0);  // (none: code generated before them, our pages left out)
void menu_display_icon(Ctx& c);  // (its icon loop: the last row left drawn with the last row's model)
// (fixes.py _menu_pointer, rc_menu_pointer.cpp) the mouse in the menus, at the start of the menu's frame: its state, where the
// menu object's pointer is, its sound, its widgets' updates
void menu_pointer(Ctx& c, uint32_t state, uint32_t object, uint32_t snd, const uint32_t* updates, const uint32_t* tables = nullptr);
void menu_row_in(Ctx& c);   // (the ship's map's list: an entry about to be drawn, then drawn)
void menu_row_out(Ctx& c);
void trace_call(Ctx& c, uint32_t addr);  // (testing, fixes.py RAC2_RECOMP_TRACE)
u128 sqc2(int vf);

}  // namespace rac2::rc

#endif
