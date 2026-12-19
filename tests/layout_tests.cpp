#include "ui/layout.hpp"

using namespace aevqor::ui;

int main() {
    constexpr int sizes[][2]{{740,460},{900,600},{1090,720},{1280,720},
                             {1920,1080},{2560,1440},{3840,2160}};
    for (Scale scale : {Scale{96}, Scale{120}, Scale{144}, Scale{192}}) {
        for (auto& dimensions : sizes) {
            Layout l{std::max(740, scale.dip(dimensions[0])),
                     std::max(460, scale.dip(dimensions[1]))};
            if (l.graph.w < 520 || l.graph.h < 190 || l.detail.bottom() > l.body.bottom()) return 1;
            if (l.graph.right() > l.detail.x && l.graph.bottom() > l.detail.y) return 2;
            for (int i = 0; i < 4; ++i) {
                auto button = scale.pixels(l.nav(i));
                if (l.hit(button.x, button.y, scale) != i ||
                    l.hit(button.right()-1, button.bottom()-1, scale) != i ||
                    l.hit(button.x, button.bottom(), scale) != -1) return 3;
                if (i && l.visible(i)*l.row_height(i) > l.rows.h) return 4;
                if (l.max_scroll(i, 0) || l.max_scroll(i, 256)+l.visible(i) != 256) return 5;
            }
        }
    }
}
