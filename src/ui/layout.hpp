#pragma once

#include <algorithm>
#include <cstddef>

namespace aevqor::ui {

struct Box {
    int x{}, y{}, w{}, h{};
    int right() const { return x + w; }
    int bottom() const { return y + h; }
    bool contains(int px, int py) const {
        return x <= px && px < right() && y <= py && py < bottom();
    }
};

struct Scale {
    int dpi{96};
    int px(int value) const { return (value * dpi + 48) / 96; }
    int dip(int pixels) const { return (pixels * 96 + dpi / 2) / dpi; }
    Box pixels(Box b) const {
        return {px(b.x), px(b.y), px(b.right()) - px(b.x), px(b.bottom()) - px(b.y)};
    }
};

struct Layout {
    int width, height;
    bool compact = width < 1090;
    int side = compact ? 104 : 202;
    int inset = compact ? 18 : 30;
    int left = side + inset;
    int space = width - left - inset;
    bool stacked = space < 900;
    bool narrow = space < 780;
    int top = height < 600 ? 86 : 106;
    Box body{left, top, space, height - top - 46};
    int rail = stacked ? 0 : std::clamp(space / 4, 292, 420);
    int summary_height = stacked ? std::min(144, body.h / 3) : body.h;
    Box graph{left, top, space - (stacked ? 0 : rail + 18),
              body.h - (stacked ? summary_height + 12 : 0)};
    Box detail = stacked ? Box{left, graph.bottom() + 12, space, summary_height}
                         : Box{graph.right() + 18, top, rail, body.h};
    Box rows{left, top + 42, space, body.h - 42};

    Box nav(int page) const {
        int step = compact ? 68 : 52;
        return {10, (compact ? 76 : 110) + page * step, side - 20, step - 6};
    }
    int hit(int x, int y, Scale scale) const {
        for (int i = 0; i < 4; ++i)
            if (scale.pixels(nav(i)).contains(x, y)) return i;
        if (scale.pixels(detail).contains(x, y)) return 4;
        return -1;
    }
    int row_height(int page) const {
        if (page == 1) return narrow ? 154 : 114;
        if (page == 2) return narrow ? 99 : 68;
        return narrow ? 174 : 138;
    }
    int visible(int page) const { return std::max(1, rows.h / row_height(page)); }
    int max_scroll(int page, int count) const {
        return std::max(0, count - visible(page));
    }
};

} // namespace aevqor::ui
