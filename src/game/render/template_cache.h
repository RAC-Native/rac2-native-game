// What is worked out once for each thing drawn, found again by a key, up to a number of them: past it the half used the longest ago is let
// go, not all, so that what the last frames drew is not made again. `T` tells what it holds outside itself: bytes(). One thread's.
#ifndef RAC2_GAME_RENDER_TEMPLATE_CACHE_H
#define RAC2_GAME_RENDER_TEMPLATE_CACHE_H

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <unordered_map>
#include <utility>
#include <vector>

namespace rac2::game {

template <class Key, class T, class Hash = std::hash<Key>>
class TemplateCache {
public:
    explicit TemplateCache(std::size_t most) : most_(std::max<std::size_t>(most, 2)) {}

    T* find(const Key& k) {
        const auto it = map_.find(k);
        if (it == map_.end()) return nullptr;
        it->second.last = ++uses_;
        return it->second.t.get();
    }
    // `t` under `k`, in place of the one there; those found before may be gone after it
    T& put(const Key& k, std::unique_ptr<T> t) {
        auto it = map_.find(k);
        if (it == map_.end()) {
            if (map_.size() >= most_) drop_half();
            it = map_.try_emplace(k).first;
        }
        Kept& e = it->second;
        bytes_ -= e.bytes;
        e.t = std::move(t);
        e.last = ++uses_;
        e.bytes = sizeof(T) + e.t->bytes();
        bytes_ += e.bytes;
        return *e.t;
    }
    std::size_t size() const { return map_.size(); }
    std::size_t bytes() const { return bytes_; }  // (without the map's own)

private:
    struct Kept {
        std::unique_ptr<T> t;
        std::uint64_t last = 0;  // (uses_ at its last use)
        std::size_t bytes = 0;
    };
    void drop_half() {
        std::vector<std::uint64_t> lasts;
        lasts.reserve(map_.size());
        for (const auto& [k, e] : map_) lasts.push_back(e.last);
        const auto mid = lasts.begin() + static_cast<std::ptrdiff_t>(lasts.size() / 2);
        std::nth_element(lasts.begin(), mid, lasts.end());
        for (auto it = map_.begin(); it != map_.end();) {
            if (it->second.last < *mid) {
                bytes_ -= it->second.bytes;
                it = map_.erase(it);
            } else {
                ++it;
            }
        }
    }
    const std::size_t most_;
    std::uint64_t uses_ = 0;
    std::size_t bytes_ = 0;
    std::unordered_map<Key, Kept, Hash> map_;
};

}  // namespace rac2::game

#endif
