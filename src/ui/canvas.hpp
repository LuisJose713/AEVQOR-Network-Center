#pragma once

#include "layout.hpp"
#include "model.hpp"

#include <windows.h>
#include <array>

namespace aevqor::ui {

using Color = COLORREF;
constexpr Color background = RGB(12, 17, 24), panel = RGB(18, 26, 36),
    raised = RGB(25, 37, 50), rule = RGB(44, 59, 74), ink = RGB(236, 242, 248),
    dim = RGB(163, 180, 197), aqua = RGB(81, 215, 210), gold = RGB(246, 181, 103),
    good = RGB(107, 208, 159), bad = RGB(255, 145, 132);
enum Face { caption, regular, strong, title, figure, numeric, face_count };

class Canvas {
    HDC buffer_{};
    HBITMAP image_{};
    HGDIOBJ original_{};
    HDC dc_{};
    int width_{}, height_{};
    std::array<HFONT, face_count> fonts_{};
    std::array<HPEN, 2> pens_{};
    void release_buffer();
    void release_style();
public:
    Scale scale;
    Canvas() = default;
    Canvas(const Canvas&) = delete;
    Canvas& operator=(const Canvas&) = delete;
    ~Canvas();
    void set_dpi(int dpi);
    void begin(HDC target, int w, int h);
    void finish(HDC target, RECT dirty);
    void fill(Box b, Color color);
    void line(int x, int y, int x2, int y2, Color color, bool bold = false);
    void label(Box b, const std::wstring& value, Color color = ink,
               Face face = regular, UINT align = DT_LEFT);
};

void render(Canvas& c, const Layout& layout, const Snapshot& model, int page, int scroll, int hover);
} // namespace aevqor::ui
