// See graphics_menu.h.
#include "host/graphics_menu.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace rac2::host {

namespace {

// ---- The options: a row each ----
// A new option: a Settings field (and its key in settings.cpp), then a row here; main.cpp applies it. Values in the
// game's font: ASCII.
const char* const kAa[] = {"Off", "FXAA"};
const char* const kOnOff[] = {"Off", "On"};
const char* const kAspects[] = {"4:3 Original", "16:9", "Fill Screen"};
const char* const kFits[] = {"Black Bars", "Stretch"};
const char* const kHuds[] = {"4:3", "16:9", "21:9", "Fit Screen"};
const char* const kDisplays[] = {"Window", "Fullscreen"};
const char* const kCaps[] = {"30", "60", "120", "144", "240", "Unlimited"};
const char* const kTextures[] = {"Full", "Original (PS2)"};
const char* const kAos[] = {"Off", "MXAO", "MXAO 1/2"};
const char* const kAoIntensities[] = {"25%", "50%", "75%", "100%", "125%"};
const char* const kLodNames[] = {"Original", "Low", "Medium", "High", "Maximum"};
const char* const kRenderers[] = {"GS Replica", "MRP"};
const char* const kGraphicsModes[] = {"Original", "Enhanced"};
const char* const kPresetNames[] = {"Low", "Medium", "High", "Custom"};

int g_renderer_running = -1;  // the renderer of this run (the Renderer row takes effect at the next start)

// the values made from the settings' own lists and the host's displays
std::string monitor_text(int v, const std::vector<std::string>& monitors) {
    if (v < 0 || v >= static_cast<int>(monitors.size())) return "?";
    std::string s = monitors[v];
    if (s.size() > 24) s = s.substr(0, 22) + "..";  // (a long name: the row's room)
    return s;
}
std::string window_text(int v, const std::vector<std::string>&) {
    if (v < 0 || v >= Settings::kSizeCount) return "Auto";
    char b[32];
    std::snprintf(b, sizeof b, "%d x %d", Settings::kSizes[v].w, Settings::kSizes[v].h);
    return b;
}
std::string scale_text(int v, const std::vector<std::string>&) {
    char b[16];  // (the game's font has no '%')
    const int pc = Settings::kRenderScales[std::clamp(v, 0, 6)];
    std::snprintf(b, sizeof b, "x%d.%02d", pc / 100, pc % 100);
    return b;
}
std::string fov_text(int v, const std::vector<std::string>&) {
    char b[16];  // (the game's font has no '%')
    const int pc = Settings::kFovs[std::clamp(v, 0, Settings::kFovCount - 1)];
    std::snprintf(b, sizeof b, "x%d.%02d", pc / 100, pc % 100);
    return b;
}

std::string renderer_text(int v, const std::vector<std::string>&) {
    std::string s = kRenderers[std::clamp(v, 0, 1)];
    if (g_renderer_running >= 0 && v != g_renderer_running) s += " (next start)";  // (the row has no help: rac1's says so)
    return s;
}

struct Option {
    const char* label;
    int Settings::*field;
    int lo, hi;                 // (the monitors: lo .. the host's count - 1)
    const char* const* values;  // values[v - lo]; or:
    std::string (*text)(int v, const std::vector<std::string>& monitors);
};
// Options > Display: the window and the picture (rac1-native's Display page)
const Option kDisplay[] = {
    {"Renderer", &Settings::renderer, 0, 1, nullptr, renderer_text},
    {"Display", &Settings::fullscreen, 0, 1, kDisplays, nullptr},
    {"Monitor", &Settings::monitor, 0, -1, nullptr, monitor_text},
    {"Window Size", &Settings::window_size, -1, Settings::kSizeCount - 1, nullptr, window_text},
    {"V-Sync", &Settings::vsync, 0, 1, kOnOff, nullptr},
    {"Frame Rate Cap", &Settings::fps_cap, 0, 5, kCaps, nullptr},
    {"Render Resolution", &Settings::render_scale, 0, 6, nullptr, scale_text},
    {"Aspect Ratio", &Settings::aspect, 0, 2, kAspects, nullptr},
    {"Fit to Screen", &Settings::fit, 0, 1, kFits, nullptr},
    {"Field of View", &Settings::fov, 0, Settings::kFovCount - 1, nullptr, fov_text},
    {"Anti-aliasing", &Settings::aa, 0, 1, kAa, nullptr},
    {"HUD", &Settings::hud, 0, 3, kHuds, nullptr},
    {"Texture Detail", &Settings::texture_detail, 0, 1, kTextures, nullptr},
    {"Level of Detail", &Settings::lod, 0, Settings::kLodCount - 1, kLodNames, nullptr},
    {"Vibration", &Settings::vibration, 0, 1, kOnOff, nullptr},
};
constexpr int kDisplayCount = static_cast<int>(sizeof kDisplay / sizeof kDisplay[0]);
// Options > Graphics: the switch, the preset (kPresetRow, not a field: Settings::preset), then the additions' rows, shown
// only when Enhanced (rac1-native's Graphics page)
const Option kGraphics[] = {
    {"Graphics", &Settings::graphics, 0, 1, kGraphicsModes, nullptr},
    {"Preset", nullptr, 0, Settings::kPresetCount, kPresetNames, nullptr},
    {"Ambient Occlusion", &Settings::ao, 0, 2, kAos, nullptr},
    {"AO Intensity", &Settings::ao_intensity, 0, 4, kAoIntensities, nullptr},
};
constexpr int kGraphicsCount = static_cast<int>(sizeof kGraphics / sizeof kGraphics[0]);
constexpr int kPresetRow = 1;

int option_hi(const Option& o, const std::vector<std::string>& monitors) {
    return o.field == &Settings::monitor ? o.lo + std::max(static_cast<int>(monitors.size()), 1) - 1 : o.hi;
}

// a page's rows: Graphics's only its switch when Original
int page_rows(const Settings& s, int page) { return page == 0 ? kDisplayCount : s.graphics != 0 ? kGraphicsCount : 1; }
const Option* page_row(int page, int i) {
    if (page == 0) return i >= 0 && i < kDisplayCount ? &kDisplay[i] : nullptr;
    return i >= 0 && i < kGraphicsCount ? &kGraphics[i] : nullptr;
}
int row_value(const Settings& s, const Option& o) { return o.field != nullptr ? s.*o.field : s.preset(); }

// a row stepped (rc::MenuPage::step): true when its value changed
bool step(Settings& s, const std::vector<std::string>& monitors, int page, int i, int dir) {
    const Option* o = i < page_rows(s, page) ? page_row(page, i) : nullptr;
    if (o == nullptr) return false;
    if (page == 1 && i == kPresetRow) {  // (from Custom: Medium's neighbours, or Low round)
        const int p = s.preset(), base = p >= Settings::kPresetCount ? 1 : p;
        const int n = dir == 0 ? (p >= Settings::kPresetCount ? 0 : (p + 1) % Settings::kPresetCount)
                               : std::clamp(base + dir, 0, Settings::kPresetCount - 1);
        if (n == p) return false;
        s.set_preset(n);
        return true;
    }
    int& v = s.*o->field;
    const int hi = option_hi(*o, monitors);
    const int n = dir == 0 ? (v >= hi ? o->lo : v + 1) : std::clamp(v + dir, o->lo, hi);
    const bool changed = n != v;
    v = n;
    return changed;
}

}  // namespace

GraphicsMenu::GraphicsMenu(Settings& settings) : settings_(settings), shown_(settings) {
    g_renderer_running = settings.renderer;  // (RAC2_RENDERER, when set, wins: main.cpp)
    if (const char* r = std::getenv("RAC2_RENDERER")) g_renderer_running = std::strcmp(r, "mrp") == 0 ? 1 : 0;
    pages_[0].entry = "Display";
    pages_[0].help = "Window and picture of the PC version.";
    pages_[1].entry = "Graphics";
    pages_[1].help = "Original, or the PC version's additions.";
    for (int p = 0; p < 2; ++p) {
        pages_[p].rows = page_rows(settings, p);
        pages_[p].row = p == 0 ? &GraphicsMenu::row_fn<0> : &GraphicsMenu::row_fn<1>;
        pages_[p].step = p == 0 ? &GraphicsMenu::step_fn<0> : &GraphicsMenu::step_fn<1>;
        pages_[p].count = p == 0 ? &GraphicsMenu::count_fn<0> : &GraphicsMenu::count_fn<1>;
        pages_[p].user = this;
    }
}

void GraphicsMenu::attach(std::initializer_list<const rc::MenuPage*> more) {
    std::vector<const rc::MenuPage*> pages = {&pages_[0], &pages_[1]};
    pages.insert(pages.end(), more.begin(), more.end());
    rc::menu_set_pages(pages.data(), static_cast<int>(pages.size()));
}

template <int P>
void GraphicsMenu::row_fn(void* self, int i, std::string& name, std::string& value) {
    auto* m = static_cast<GraphicsMenu*>(self);
    std::lock_guard<std::mutex> lock(m->m_);
    const Option* o = i < page_rows(m->shown_, P) ? page_row(P, i) : nullptr;
    if (o == nullptr) {  // (a row past the page's: drawn empty)
        name.clear();
        value.clear();
        return;
    }
    const int v = std::clamp(row_value(m->shown_, *o), o->lo, option_hi(*o, m->monitors_));
    name = o->label;
    value = o->text != nullptr ? o->text(v, m->monitors_) : o->values[v - o->lo];
}

template <int P>
void GraphicsMenu::step_fn(void* self, int i, int dir) {
    auto* m = static_cast<GraphicsMenu*>(self);
    std::lock_guard<std::mutex> lock(m->m_);
    step(m->shown_, m->monitors_, P, i, dir);  // (shown at once; the settings' own at sync)
    m->steps_.push_back({P, i, dir});
}

template <int P>
int GraphicsMenu::count_fn(void* self) {
    auto* m = static_cast<GraphicsMenu*>(self);
    std::lock_guard<std::mutex> lock(m->m_);
    return page_rows(m->shown_, P);
}

bool GraphicsMenu::sync(std::vector<std::string> monitors) {
    std::lock_guard<std::mutex> lock(m_);
    bool changed = false;
    for (const Step& st : steps_) changed |= step(settings_, monitors_, st.page, st.row, st.dir);
    steps_.clear();
    shown_ = settings_;
    monitors_ = std::move(monitors);
    return changed;
}

}  // namespace rac2::host
