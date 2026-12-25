// See kept_settings.h.
#include "host/kept_settings.h"

namespace rac2::host {

namespace rk = rac::kept;
namespace rcl = rac::control;

rk::Values kept_values(const Settings& s) {
    return {{kKeptFades, rk::number(s.fades != 0 ? 0 : 1)},  // (rac1's: 0 fast, 1 the original's)
            {kKeptBuyAll, rk::number(s.vendor_buy_all != 0)},
            {kKeptSkipCutscenes, rk::number(s.skip_cutscenes != 0)},
            {kKeptRings, rk::number(s.quick_rings != 0)}};
}

void kept_apply(const rk::Values& v, Settings& s) {
    s.fades = rk::number_of(v, kKeptFades, 2, s.fades != 0 ? 0 : 1) == 0 ? 1 : 0;
    s.vendor_buy_all = rk::number_of(v, kKeptBuyAll, 2, s.vendor_buy_all);
    s.skip_cutscenes = rk::number_of(v, kKeptSkipCutscenes, 2, s.skip_cutscenes);
    s.quick_rings = rk::number_of(v, kKeptRings, 2, s.quick_rings);
}

rk::Values kept_values(const rcl::Settings& c) {
    rcl::Settings k = c;
    k.vibration = rcl::Settings{}.vibration;
    k.adaptive_triggers = rcl::Settings{}.adaptive_triggers;
    return {{kKeptControl, rk::text(rcl::to_text(k))}};
}

void kept_apply(const rk::Values& v, rcl::Settings& c) {
    const std::string text = rk::text_of(v, kKeptControl);
    if (text.empty()) return;
    rcl::Settings k = rcl::clamped(rcl::from_text(text, c));
    k.vibration = c.vibration;
    k.adaptive_triggers = c.adaptive_triggers;
    c = k;
}

}  // namespace rac2::host
