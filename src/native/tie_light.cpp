#include "native/tie_light.h"

#include <algorithm>

namespace rac2::native {

void TieLight::clear() { *this = {}; }

uint32_t TieLight::add(const TieColours& colours) {
    Instance in{&colours, static_cast<uint32_t>(table_.size()), static_cast<uint32_t>(own_.size())};
    own_.resize(own_.size() + colours.count);
    table_.resize(table_.size() + colours.mixes.size());
    instances_.push_back(in);
    return in.first;
}

bool TieLight::light(uint32_t instance, std::span<const uint32_t> own, const uint32_t* special) {
    if (instance >= instances_.size()) return false;
    Instance& in = instances_[instance];
    if (own.size() != in.colours->count) return false;
    const auto kept = own_.begin() + in.own;
    const bool has = special != nullptr;
    if (in.lit && has == in.has_special && (!has || *special == in.special) && std::equal(own.begin(), own.end(), kept)) return false;
    std::copy(own.begin(), own.end(), kept);
    in.lit = true, in.has_special = has, in.special = has ? *special : 0;
    uint32_t* to = table_.data() + in.first;
    for (const TieMix& m : in.colours->mixes) *to++ = mixed(m, own, special);
    if (!in.changed) changed_.push_back(instance);
    in.changed = true;
    return true;
}

TieLight::Changes TieLight::take() {
    Changes c;
    std::sort(changed_.begin(), changed_.end());  // (neighbours in the table go as one)
    size_t total = 0;
    for (const uint32_t i : changed_) total += instances_[i].colours->mixes.size();
    c.rgba.resize(total);
    size_t at = 0;
    for (const uint32_t i : changed_) {
        Instance& in = instances_[i];
        const size_t n = in.colours->mixes.size();
        std::copy_n(table_.data() + in.first, n, c.rgba.data() + at);
        if (!c.relit.empty() && c.relit.back().first + c.relit.back().rgba.size() == in.first)
            c.relit.back().rgba = {c.relit.back().rgba.data(), c.relit.back().rgba.size() + n};
        else if (n != 0) c.relit.push_back({in.first, {c.rgba.data() + at, n}});
        at += n;
        in.changed = false;
    }
    changed_.clear();
    return c;
}

}  // namespace rac2::native
