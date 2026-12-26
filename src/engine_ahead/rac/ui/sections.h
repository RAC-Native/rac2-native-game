#pragma once
// (the engine's, ahead of the release that brings it: CMakeLists.txt takes this copy only while the engine has none)
// A page in menu canvas units. Game code supplies the item ids, labels and
// links across section edges. Unowned items may still take focus.
#include <rac/ui/pointer.h>

#include <algorithm>
#include <cstdint>
#include <string_view>
#include <vector>

namespace rac::ui {

struct Cell {
    uint32_t item = 0;
    bool focusable = false;
    bool available = false;
};

struct Cursor {
    int section = 0, row = 0, column = 0;
    bool operator==(const Cursor&) const = default;
};

struct Section {
    int id;
    std::string_view title;
    int columns;
    float x, y;  // centre of the first cell
    float dx, dy;
    float scale;
    std::vector<Cell> cells;

    int rows() const { return columns > 0 ? (static_cast<int>(cells.size()) + columns - 1) / columns : 0; }

    Rect box(int row, int column) const {
        return {x + (column - .5f) * dx, y + (row - .5f) * dy, dx, dy};
    }

    const Cell* find(Cursor at) const {
        if (at.section != id || at.column < 0 || at.column >= columns || at.row < 0 || at.row >= rows()) return nullptr;
        const auto i = static_cast<size_t>(at.row * columns + at.column);
        return i < cells.size() ? &cells[i] : nullptr;
    }

    template<class Visit> void each(Visit visit) const {
        for (int r = 0; r < rows(); ++r)
            for (int c = 0; c < columns; ++c) {
                Cursor at{id, r, c};
                if (auto cell = find(at)) visit(at, *cell, box(r, c));
            }
    }

    // One axis at a time. Wrap within the line, skipping structural holes.
    Cursor step(Cursor at, int horizontal, int vertical) const {
        if (!find(at)) return at;
        Cursor next = at;
        for (int i = horizontal ? columns : rows(); i > 0; --i) {
            next.column = (next.column + columns + std::clamp(horizontal, -1, 1)) % columns;
            next.row = (next.row + rows() + std::clamp(vertical, -1, 1)) % rows();
            if (auto cell = find(next); cell && cell->focusable) return next;
        }
        return at;
    }

    // Entry from a different section, preferring the previous column.
    Cursor enter(int row, int preferred, Cursor fallback) const {
        int distance = columns + std::max(preferred, 0);
        for (int c = 0; c < columns; ++c) {
            Cursor at{id, row, c};
            int d = std::max(preferred - c, c - preferred);
            if (auto cell = find(at); cell && cell->focusable && d < distance) {
                distance = d;
                fallback = at;
            }
        }
        return fallback;
    }
};

}  // namespace rac::ui
