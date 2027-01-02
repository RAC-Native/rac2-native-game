// See graphics_menu.h.
#include "host/graphics_menu.h"
#include "native/world_adapter.h"
#include <runtime/recomp/rc_menu_screen.h>
#include <runtime/recomp/rc_font.h>
#include <runtime/recomp/rc_icons.h>

#include <runtime/kernel/corrected_texts.h>
#include <runtime/kernel/languages.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>

namespace rac2::host {

namespace {

// ---- The options: a row each ----
// A new option: a Settings field (and its key in settings.cpp), then a row here; main.cpp applies it. Values in the
// game's font: ASCII.
const char* const kAa[] = {"Off", "FXAA"};
const char* const kOnOff[] = {"Off", "On"};
const char* const kVibrations[] = {"Off", "Low", "High"};
const char* const kAspects[] = {"4:3 Original", "16:9", "Fill Screen"};
const char* const kFits[] = {"Black Bars", "Stretch"};
const char* const kHuds[] = {"4:3", "16:9", "21:9", "32:9", "Fit Screen"};
const char* const kDisplays[] = {"Window", "Fullscreen"};
#ifdef __linux__
const char* const kVideoDriverNames[] = {"Automatic", "Wayland", "X11"};
#endif
const char* const kCaps[] = {"30", "60", "120", "144", "240", "Unlimited"};
const char* const kTextures[] = {"Full", "Original (PS2)"};
const char* const kAos[] = {"Off", "MXAO", "MXAO 1/2", "HBAO"};
const char* const kAoIntensities[] = {"x0.25", "x0.50", "x0.75", "x1.00", "x1.25"};  // (the game's font has no '%')
const char* const kSteps[] = {"Off", "Low", "Medium", "High"};
const char* const kLodNames[] = {"Original", "Low", "Medium", "High", "Maximum"};
const char* const kGraphicsModes[] = {"Original", "Enhanced"};
const char* const kPresetNames[] = {"Low", "Medium", "High", "Custom"};

using Lists = GraphicsMenu::Lists;

// the values made from the settings' own lists, the host's displays and the GPUs
std::string monitor_text(int v, const Lists& l) {
    if (v < 0 || v >= static_cast<int>(l.monitors.size())) return "?";
    std::string s = l.monitors[v];
    if (s.size() > 24) s = s.substr(0, 22) + "..";  // (a long name: the row's room)
    return s;
}
std::string window_text(int v, const Lists&) {
    if (v < 0 || v >= Settings::kSizeCount) return "Auto";
    char b[32];
    std::snprintf(b, sizeof b, "%d x %d", Settings::kSizes[v].w, Settings::kSizes[v].h);
    return b;
}
std::string scale_text(int v, const Lists&) {
    char b[16];  // (the game's font has no '%')
    const int pc = Settings::kRenderScales[std::clamp(v, 0, 6)];
    std::snprintf(b, sizeof b, "x%d.%02d", pc / 100, pc % 100);
    return b;
}
std::string fov_text(int v, const Lists&) {
    char b[16];  // (the game's font has no '%')
    const int pc = Settings::kFovs[std::clamp(v, 0, Settings::kFovCount - 1)];
    std::snprintf(b, sizeof b, "x%d.%02d", pc / 100, pc % 100);
    return b;
}

std::string speed_text(int v, const Lists&) {
    char b[16];  // (the game's font has no '%')
    const int pc = Settings::kGameSpeeds[std::clamp(v, 0, Settings::kGameSpeedCount - 1)];
    std::snprintf(b, sizeof b, "x%d.%02d", pc / 100, pc % 100);
    return b;
}

std::string gpu_text(int v, const Lists& l) {
    if (v <= 0 || v >= static_cast<int>(l.gpus.size())) return "Automatic";
    std::string s = l.gpus[v].label;
    if (s.size() > 24) s = s.substr(0, 22) + "..";
    return s;
}

#if RAC2_HAVE_D3D12
std::string api_text(int v, const Lists& l) {
    static const char* const kApis[] = {"Vulkan", "DirectX 12"};
    std::string s = kApis[v != 0 ? 1 : 0];
    if (v == l.api_start && l.api_running != l.api_start) s += std::string(" (") + kApis[l.api_running != 0 ? 1 : 0] + ")";
    return s;
}
#endif

const char* const kTextNames[] = {"English", "French", "German", "Spanish", "Italian"};
const char* const kVoiceNames[] = {"Same as Text", "English", "French", "German", "Spanish", "Italian", "Japanese"};

#if RAC2_HAS_NATIVE_DRAW
const char* const kWorlds[] = {"Classic", "Native"};
#endif
const char* const kMixes[] = {"Original", "High Precision"};
const char* const kSpeakers[] = {"Stereo", "5.1", "7.1"};

const char* const kHelpDisplay = "Window and picture of the PC version.";
const char* const kHelpGpu = "The renderer, GPU or video driver changes at the next start.";

struct Option {
    const char* label;
    int Settings::*field;
    int lo, hi;                 // (the monitors, the GPUs: lo .. the host's count - 1)
    const char* const* values;  // values[v - lo]; or:
    std::string (*text)(int v, const Lists& lists);
};
// Options > Display: the window and the picture (rac1-native's Display page). Its Renderer row is the graphics API
// (Windows, a build with Direct3D 12); the frame is always the MRP's: the GS replica is ours, from the debug tools' Rendering tab (R3)
// or RAC2_RENDERER=replica
const Option kDisplay[] = {
    {"HD Menus", &Settings::hd_menus, 0, 1, kOnOff, nullptr},
    {"HD Fonts", &Settings::hd_fonts, 0, 1, kOnOff, nullptr},
    {"HD Icons", &Settings::hd_icons, 0, 1, kOnOff, nullptr},
    {"Display", &Settings::fullscreen, 0, 1, kDisplays, nullptr},
    {"Monitor", &Settings::monitor, 0, -1, nullptr, monitor_text},
    {"Window Size", &Settings::window_size, -1, Settings::kSizeCount - 1, nullptr, window_text},
    {"V-Sync", &Settings::vsync, 0, 1, kOnOff, nullptr},
    {"Frame Rate Cap", &Settings::fps_cap, 0, 5, kCaps, nullptr},
    {"Render Resolution", &Settings::render_scale, 0, 6, nullptr, scale_text},
    {"Aspect Ratio", &Settings::aspect, 0, 2, kAspects, nullptr},
    {"Fit to Screen", &Settings::fit, 0, 1, kFits, nullptr},
    {"HUD", &Settings::hud, 0, 4, kHuds, nullptr},
    {"Field of View", &Settings::fov, 0, Settings::kFovCount - 1, nullptr, fov_text},
    {"Level of Detail", &Settings::lod, 0, Settings::kLodCount - 1, kLodNames, nullptr},
    {"Texture Detail", &Settings::texture_detail, 0, 1, kTextures, nullptr},
#if RAC2_HAS_NATIVE_DRAW
    {"World Renderer", &Settings::world_renderer, 0, 1, kWorlds, nullptr},
#endif
    {"Anti-aliasing", &Settings::aa, 0, 1, kAa, nullptr},
    {"Vibration", &Settings::vibration, 0, 2, kVibrations, nullptr},
    {"Game Speed", &Settings::game_speed, 0, Settings::kGameSpeedCount - 1, nullptr, speed_text},
#if RAC2_HAVE_D3D12
    {"Renderer", &Settings::graphics_api, 0, 1, nullptr, api_text},
#endif
    {"GPU", &Settings::gpu, 0, -1, nullptr, gpu_text},
#ifdef __linux__
    {"Video Driver", &Settings::video_driver, 0, 2, kVideoDriverNames, nullptr},
#endif
};
constexpr int kDisplayCount = static_cast<int>(sizeof kDisplay / sizeof kDisplay[0]);
// Options > Graphics: the switch, the preset (kPresetRow, not a field: Settings::preset), then the additions' rows, shown
// only when Enhanced (rac1-native's Graphics page)
const Option kGraphics[] = {
    {"Graphics", &Settings::graphics, 0, 1, kGraphicsModes, nullptr},
    {"Preset", nullptr, 0, Settings::kPresetCount, kPresetNames, nullptr},
    {"Ambient Occlusion", &Settings::ao, 0, 3, kAos, nullptr},
    {"AO Intensity", &Settings::ao_intensity, 0, 4, kAoIntensities, nullptr},
    {"Dynamic Shadows", &Settings::sun_shadows, 0, 3, kSteps, nullptr},
    {"Sun Rays", &Settings::sun_rays, 0, 3, kSteps, nullptr},
#if RAC2_MATERIALS
    {"Surface Detail", &Settings::surface_detail, 0, 1, kOnOff, nullptr},
    {"Placed Lights", &Settings::placed_lights, 0, 1, kOnOff, nullptr},
#endif
};
constexpr int kGraphicsCount = static_cast<int>(sizeof kGraphics / sizeof kGraphics[0]);
constexpr int kPresetRow = 1;
#if RAC2_MATERIALS
constexpr int kMarkedRows = 2;  // (the last: Surface Detail, Placed Lights)
#else
constexpr int kMarkedRows = 0;
#endif
// Audio and Language: the mix and the speakers (rac1-native's Sound page; main.cpp Audio), then the texts' (from the next load: a level's texts are chosen as it loads) and the voices' (the European
// disc's French .. Italian, the Japanese disc's Japanese: offered only with that disc, languages.h)
const Option kLanguage[] = {
    {"Audio Mix", &Settings::audio_mix, 0, 1, kMixes, nullptr},
    {"Speakers", &Settings::audio_speakers, 0, 2, kSpeakers, nullptr},
    {"Text", &Settings::text_language, 0, Settings::kTextLanguageCount - 1, kTextNames, nullptr},
    {"Voice", &Settings::voice_language, 0, Settings::kVoiceLanguageCount - 1, kVoiceNames, nullptr},
    {"Corrected Texts", &Settings::corrected_texts, 0, 1, kOnOff, nullptr},  // (the last: only with the European disc)
};
int language_count() { return static_cast<int>(std::size(kLanguage)) - (corrected_texts_available() ? 0 : 1); }
// Gameplay: how the game plays (rac1-native's Advanced page)
const char* const kSkips[] = {"Original", "Always"};
const char* const kIntros[] = {"Original", "Skip"};
const char* const kFades[] = {"Original", "Fast"};
const char* const kRings[] = {"1", "3"};
const char* const kTaps[] = {"Off", "2", "3"};
const Option kAdvanced[] = {
    {"Skip Cutscenes", &Settings::skip_cutscenes, 0, 1, kSkips, nullptr},
    {"Intro Movies", &Settings::skip_intro, 0, 1, kIntros, nullptr},
    {"Fades", &Settings::fades, 0, 1, kFades, nullptr},
    {"Buy All Ammo", &Settings::vendor_buy_all, 0, 1, kOnOff, nullptr},
    {"Quick Select Rings", &Settings::quick_rings, 0, 1, kRings, nullptr},
    {"Tap Triangle", &Settings::quick_tap, 0, 2, kTaps, nullptr},
    {"Fireboots", &Settings::fireboots, 0, 1, kOnOff, nullptr},
    {"LaserMines", &Settings::laser_mines, 0, 1, kOnOff, nullptr},
    {"Pause on Focus Loss", &Settings::focus_pause, 0, 1, kOnOff, nullptr},
    {"Fix: Museum Exit", &Settings::bugfix_museum_exit, 0, 1, kOnOff, nullptr},
    {"Fix: Sinking Objects", &Settings::bugfix_sinking, 0, 1, kOnOff, nullptr},
    {"Fix: Outfit Message", &Settings::bugfix_outfit_message, 0, 1, kOnOff, nullptr},
    {"Fix: Camera Shots", &Settings::bugfix_camera_shots, 0, 1, kOnOff, nullptr},
    {"Fix: Aranos Wrench", &Settings::bugfix_aranos_wrench, 0, 1, kOnOff, nullptr},
    {"Fix: Silent Lines", &Settings::bugfix_silent_lines, 0, 1, kOnOff, nullptr},
};
constexpr int kAdvancedCount = static_cast<int>(sizeof kAdvanced / sizeof kAdvanced[0]);
// (a row after them, not selected: the voice changes at once, the text as a level or a save loads)
constexpr const char* kLanguageNote = "Note";  // (drawn "Note: <value>")
constexpr const char* kLanguageNoteText = "Text changes when a level or save loads";
bool voice_offered(int v) { return v == 0 || voice_available(Settings::kVoiceLanguages[v]); }
// a value a row steps to: the voices with their disc, the HUD's widths narrower than the picture; the others all
bool offered(const Lists& l, const Option& o, int v) {
    if (o.field == &Settings::voice_language) return voice_offered(v);
    if (o.field == &Settings::hud) return l.aspect <= 0.0f || Settings::hud_supported(v, l.aspect);
    return true;
}

int option_hi(const Option& o, const Lists& l) {
    if (o.field == &Settings::monitor) return o.lo + std::max(static_cast<int>(l.monitors.size()), 1) - 1;
    if (o.field == &Settings::gpu) return o.lo + std::max(static_cast<int>(l.gpus.size()), 1) - 1;
    return o.hi;
}

// a page's rows: Graphics's only its switch when Original, and without its last two while no level is marked (docs/materials.md)
int page_rows(const Settings& s, const Lists& l, int page) {
    if (page == 0) return kDisplayCount;
    if (page == 2) return language_count() + 1;
    if (page == 3) return kAdvancedCount;
    return s.graphics == 0 ? 1 : l.marked ? kGraphicsCount : kGraphicsCount - kMarkedRows;
}
const Option* page_row(int page, int i) {
    if (page == 0) return i >= 0 && i < kDisplayCount ? &kDisplay[i] : nullptr;
    if (page == 2) return i >= 0 && i < language_count() ? &kLanguage[i] : nullptr;
    if (page == 3) return i >= 0 && i < kAdvancedCount ? &kAdvanced[i] : nullptr;
    return i >= 0 && i < kGraphicsCount ? &kGraphics[i] : nullptr;
}
int row_value(const Settings& s, const Option& o) { return o.field != nullptr ? s.*o.field : s.preset(); }

const char* unavailable(const Option& o, const Settings& s, const Lists& lists) {
    if (o.field != &Settings::surface_detail && o.field != &Settings::placed_lights) return nullptr;
    if (s.materials_available(lists.api_running)) return nullptr;
    return lists.api_running != 0 || s.world_renderer != 0 ? "Needs Vulkan" : "Needs Native";
}

// a row stepped (rc::MenuPage::step): true when its value changed
bool step(Settings& s, const Lists& lists, int page, int i, int dir) {
    const Option* o = i < page_rows(s, lists, page) ? page_row(page, i) : nullptr;
    if (o == nullptr || unavailable(*o, s, lists)) return false;
    if (page == 1 && i == kPresetRow) {  // (from Custom: Medium's neighbours, or Low round)
        const int p = s.preset(), base = p >= Settings::kPresetCount ? 1 : p;
        const int n = dir == 0 ? (p >= Settings::kPresetCount ? 0 : (p + 1) % Settings::kPresetCount)
                               : std::clamp(base + dir, 0, Settings::kPresetCount - 1);
        if (n == p) return false;
        s.set_preset(n);
        return true;
    }
    int& v = s.*o->field;
    const int hi = option_hi(*o, lists);
    int n = dir == 0 ? (v >= hi ? o->lo : v + 1) : std::clamp(v + dir, o->lo, hi);
    // (past the values not offered; none left that way: as it was)
    while (!offered(lists, *o, n)) {
        const int m = dir == 0 ? (n >= hi ? o->lo : n + 1) : std::clamp(n + dir, o->lo, hi);
        if (m == n) {
            n = v;
            break;
        }
        n = m;
    }
    const bool changed = n != v;
    v = n;
    if (changed && o->field == &Settings::gpu) {  // (the device kept by its name and UUID; Automatic: both empty)
        const bool dev = n > 0 && n < static_cast<int>(lists.gpus.size());
        s.gpu_name = dev ? lists.gpus[n].name : std::string();
        s.gpu_uuid = dev ? lists.gpus[n].uuid : std::string();
    }
    return changed;
}

}  // namespace

GraphicsMenu::GraphicsMenu(Settings& settings) : settings_(settings), shown_(settings) {
    lists_.video_driver_start = settings.video_driver;
    lists_.api_start = lists_.api_running = settings.graphics_api;
    pages_[0].entry = "Display";
    for (int i = 0; i < kDisplayCount; ++i) {
        if (kDisplay[i].field == &Settings::vibration) pages_[0].vibration_row = i;
        if (kDisplay[i].field == &Settings::game_speed) pages_[0].game_speed_row = i;
    }
    pages_[0].step_vibration = [](void* self, int i, int dir, bool enabled) {
        auto& menu = *static_cast<GraphicsMenu*>(self);
        std::lock_guard<std::mutex> lock(menu.m_);
        // The game's Off switch overrides a stored host strength. Right
        // from there always starts at Low, even on a save made on console.
        if (!enabled && dir < 0) return false;
        const int delta = enabled ? dir : 1 - menu.shown_.vibration;
        if (delta && step(menu.shown_, menu.lists_, 0, i, delta)) menu.steps_.push_back({0, i, delta});
        return menu.shown_.vibration != 0;
    };
    pages_[0].help = kHelpDisplay;
    pages_[1].entry = "Graphics";
    pages_[1].help = "Original, or the PC version's additions.";
    pages_[2].entry = "Language";
    pages_[2].help = "Text and voice languages.";
    pages_[2].notes = 1;
    pages_[0].row = &GraphicsMenu::row_fn<0>;
    pages_[0].step = &GraphicsMenu::step_fn<0>;
    pages_[0].count = &GraphicsMenu::count_fn<0>;
    pages_[1].row = &GraphicsMenu::row_fn<1>;
    pages_[1].enabled = [](void* self, int i) {
        auto* m = static_cast<GraphicsMenu*>(self);
        std::lock_guard<std::mutex> lock(m->m_);
        const Option* o = page_row(1, i);
        return o && !unavailable(*o, m->shown_, m->lists_);
    };
    pages_[1].step = &GraphicsMenu::step_fn<1>;
    pages_[1].count = &GraphicsMenu::count_fn<1>;
    pages_[2].row = &GraphicsMenu::row_fn<2>;
    pages_[2].step = &GraphicsMenu::step_fn<2>;
    pages_[2].count = &GraphicsMenu::count_fn<2>;
    pages_[3].entry = "Advanced";
    pages_[3].help = "Changes to how the game plays.";
    pages_[3].row = &GraphicsMenu::row_fn<3>;
    pages_[3].step = &GraphicsMenu::step_fn<3>;
    pages_[3].count = &GraphicsMenu::count_fn<3>;
    for (int p = 0; p < 4; ++p) {
        pages_[p].rows = page_rows(settings, lists_, p);
        pages_[p].user = this;
    }
}

void GraphicsMenu::attach(std::initializer_list<const rc::MenuPage*> more, const rc::MenuPage* last) {
    std::vector<const rc::MenuPage*> pages = {&pages_[0], &pages_[1]};
    pages.insert(pages.end(), more.begin(), more.end());
    pages.push_back(&pages_[2]);  // (Language)
    pages.push_back(&pages_[3]);  // (Advanced)
    if (last != nullptr) pages.push_back(last);
    rc::menu_presentation(shown_.hd_menus);
    rc::set_hd_fonts(shown_.hd_fonts);
    rc::set_hd_icons(shown_.hd_icons);
    rc::menu_set_pages(pages.data(), static_cast<int>(pages.size()));
}

template <int P>
void GraphicsMenu::row_fn(void* self, int i, std::string& name, std::string& value) {
    auto* m = static_cast<GraphicsMenu*>(self);
    std::lock_guard<std::mutex> lock(m->m_);
    const Option* o = i < page_rows(m->shown_, m->lists_, P) ? page_row(P, i) : nullptr;
    if (o == nullptr) {  // (a row past the page's: drawn empty; Language's note)
        const bool note = P == 2 && i == language_count();
        name = note ? kLanguageNote : "";
        value = note ? kLanguageNoteText : "";
        return;
    }
    const int v = std::clamp(row_value(m->shown_, *o), o->lo, option_hi(*o, m->lists_));
    name = o->label;
    if (const char* reason = unavailable(*o, m->shown_, m->lists_)) {
        value = reason;
        return;
    }
    // (the GPU is taken at the start only: a value other than the one the game started with says so)
    if (o->field == &Settings::gpu && v != m->lists_.gpu_start) name = "GPU (next start)";
    if (o->field == &Settings::graphics_api && v != m->lists_.api_start) name = "Renderer (next start)";
    if (o->field == &Settings::video_driver && v != m->lists_.video_driver_start) name = "Video Driver (next start)";
    // (the texts are a level's, chosen as it loads: a language other than the loaded one's says so)
    if (o->field == &Settings::text_language && Settings::kTextLanguages[v] != text_language_loaded()) name = "Text (next load)";
    value = o->text != nullptr ? o->text(v, m->lists_) : o->values[v - o->lo];
}

template <int P>
void GraphicsMenu::step_fn(void* self, int i, int dir) {
    // cross (dir 0) changes nothing: only left and right step a row, so a cross pressed to "enter" a page or a row does
    // not flip Graphics to Enhanced or raise the Level of Detail unseen (RAC2_MENU_CROSS_STEPS=1: as before)
    static const bool cross_steps = std::getenv("RAC2_MENU_CROSS_STEPS") != nullptr && std::getenv("RAC2_MENU_CROSS_STEPS")[0] == '1';
    if (dir == 0 && !cross_steps) return;
    auto* m = static_cast<GraphicsMenu*>(self);
    std::lock_guard<std::mutex> lock(m->m_);
    step(m->shown_, m->lists_, P, i, dir);  // (shown at once; the settings' own at sync)
    // (the Display entry's help, read as the page is left: a GPU other than the one the game started with says when it applies)
    if (P == 0)
        m->pages_[0].help = m->shown_.gpu != m->lists_.gpu_start || m->shown_.video_driver != m->lists_.video_driver_start ||
                                    m->shown_.graphics_api != m->lists_.api_start
                                ? kHelpGpu
                                : kHelpDisplay;
    m->steps_.push_back({P, i, dir});
}

template <int P>
int GraphicsMenu::count_fn(void* self) {
    auto* m = static_cast<GraphicsMenu*>(self);
    std::lock_guard<std::mutex> lock(m->m_);
    if (P == 1) {  // (the files again at most once a second: a mod switched on, or marks saved with the debug tools)
        const auto now = std::chrono::steady_clock::now();
        if (m->marked_at_ == decltype(now){} || now - m->marked_at_ > std::chrono::seconds(1)) {
            m->marked_at_ = now;
            m->lists_.marked = native::materials_marked();
        }
    }
    return page_rows(m->shown_, m->lists_, P);
}

bool GraphicsMenu::sync(std::vector<std::string> monitors, float picture_aspect) {
    std::lock_guard<std::mutex> lock(m_);
    lists_.aspect = picture_aspect;
    bool changed = false;
    for (const Step& st : steps_) changed |= step(settings_, lists_, st.page, st.row, st.dir);
    steps_.clear();
    shown_ = settings_;
    rc::menu_presentation(shown_.hd_menus);
    rc::set_hd_fonts(shown_.hd_fonts);
    rc::set_hd_icons(shown_.hd_icons);
    lists_.monitors = std::move(monitors);
    return changed;
}

void GraphicsMenu::set_running_api(int api) {
    std::lock_guard<std::mutex> lock(m_);
    lists_.api_running = api;
}

void GraphicsMenu::set_gpus(const std::vector<render::GpuDevice>& devices) {
    std::lock_guard<std::mutex> lock(m_);
    std::vector<GpuValue>& g = lists_.gpus;
    g.assign(1, GpuValue{"Automatic", {}, {}});
    for (const render::GpuDevice& d : devices)
        if (d.usable) g.push_back({render::gpu_short_name(d.name), d.name, d.uuid});
    // two devices of one name: told apart by their place
    for (size_t i = 1; i < g.size(); ++i) {
        int same = 0;
        for (size_t j = 1; j < g.size(); ++j) same += g[j].name == g[i].name;
        if (same > 1) {
            int k = 1;
            for (size_t j = 1; j < i; ++j) k += g[j].name == g[i].name;
            g[i].label += " " + std::to_string(k);
        }
    }
    // the saved choice among them: the UUID first, then the name; one not connected (or that cannot run the renderer) stays a
    // value of its own, so the row shows it and the file keeps it until the player picks another
    int at = 0;
    if (!settings_.gpu_name.empty() || !settings_.gpu_uuid.empty()) {
        for (size_t i = 1; i < g.size() && at == 0; ++i)
            if (!settings_.gpu_uuid.empty() && g[i].uuid == settings_.gpu_uuid) at = static_cast<int>(i);
        for (size_t i = 1; i < g.size() && at == 0; ++i)
            if (!settings_.gpu_name.empty() && g[i].name == settings_.gpu_name) at = static_cast<int>(i);
        if (at == 0) {
            const std::string shown = settings_.gpu_name.empty() ? settings_.gpu_uuid : render::gpu_short_name(settings_.gpu_name);
            g.push_back({shown + " (missing)", settings_.gpu_name, settings_.gpu_uuid});
            at = static_cast<int>(g.size()) - 1;
        }
    }
    settings_.gpu = shown_.gpu = lists_.gpu_start = at;
}

}  // namespace rac2::host
