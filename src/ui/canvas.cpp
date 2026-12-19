#include "canvas.hpp"

namespace aevqor::ui {
Canvas::~Canvas() {
    release_buffer();
    release_style();
}

void Canvas::release_buffer() {
    if (buffer_ && original_) SelectObject(buffer_, original_);
    if (image_) DeleteObject(image_);
    if (buffer_) DeleteDC(buffer_);
    buffer_ = nullptr;
    original_ = nullptr;
    image_ = nullptr;
}

void Canvas::release_style() {
    for (auto font : fonts_) if (font) DeleteObject(font);
    for (auto pen : pens_) if (pen) DeleteObject(pen);
}

void Canvas::set_dpi(int dpi) {
    if (dpi == scale.dpi && fonts_[regular]) return;
    scale.dpi = dpi > 0 ? dpi : 96;
    release_style();
    const int sizes[]{13, 15, 16, 26, 34, 15};
    for (int i = 0; i < face_count; ++i) {
        const bool emphasis = i == strong || i == title || i == figure;
        fonts_[i] = CreateFontW(-scale.px(sizes[i]), 0, 0, 0, emphasis ? FW_SEMIBOLD : FW_NORMAL,
            FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
            CLEARTYPE_QUALITY, DEFAULT_PITCH, i == numeric ? L"Consolas" : L"Segoe UI");
    }
    pens_[0] = CreatePen(PS_SOLID, scale.px(2), aqua);
    pens_[1] = CreatePen(PS_SOLID, scale.px(2), gold);
}

void Canvas::begin(HDC target, int w, int h) {
    if (!buffer_ || w != width_ || h != height_) {
        release_buffer();
        width_ = w;
        height_ = h;
        buffer_ = CreateCompatibleDC(target);
        image_ = CreateCompatibleBitmap(target, w, h);
        if (buffer_ && image_) original_ = SelectObject(buffer_, image_);
        if (!original_ || original_ == HGDI_ERROR) release_buffer();
    }
    dc_ = buffer_ ? buffer_ : target;
    SetBkMode(dc_, TRANSPARENT);
    fill({0, 0, scale.dip(w) + 1, scale.dip(h) + 1}, background);
}

void Canvas::finish(HDC target, RECT dirty) {
    if (buffer_) BitBlt(target, dirty.left, dirty.top, dirty.right - dirty.left,
        dirty.bottom - dirty.top, buffer_, dirty.left, dirty.top, SRCCOPY);
}

void Canvas::fill(Box b, Color color) {
    if (b.w <= 0 || b.h <= 0) return;
    const auto p = scale.pixels(b);
    RECT r{p.x, p.y, p.right(), p.bottom()};
    SetDCBrushColor(dc_, color);
    FillRect(dc_, &r, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
}

void Canvas::line(int x, int y, int x2, int y2, Color color, bool bold) {
    const auto pen = bold && (color == aqua || color == gold) ? pens_[color == gold] : nullptr;
    auto old = SelectObject(dc_, pen ? pen : GetStockObject(DC_PEN));
    if (!pen) SetDCPenColor(dc_, color);
    MoveToEx(dc_, scale.px(x), scale.px(y), nullptr);
    LineTo(dc_, scale.px(x2), scale.px(y2));
    SelectObject(dc_, old);
}

void Canvas::label(Box b, const std::wstring& value, Color color, Face face, UINT align) {
    if (b.w <= 0 || b.h <= 0 || value.empty()) return;
    const auto p = scale.pixels(b);
    RECT r{p.x, p.y, p.right(), p.bottom()};
    auto old = SelectObject(dc_, fonts_[face] ? fonts_[face] : GetStockObject(DEFAULT_GUI_FONT));
    SetTextColor(dc_, color);
    DrawTextW(dc_, value.c_str(), -1, &r, align | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX);
    SelectObject(dc_, old);
}
} // namespace aevqor::ui
