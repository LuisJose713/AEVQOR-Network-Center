#include "ui/canvas.hpp"

#include <iostream>
#include <stdexcept>

using namespace aevqor::ui;

namespace {
struct Surface {
    HDC dc{CreateCompatibleDC(nullptr)};
    HBITMAP image{};
    HGDIOBJ old{};

    Surface(int width, int height) {
        BITMAPINFO info{};
        info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        info.bmiHeader.biWidth = width;
        info.bmiHeader.biHeight = -height;
        info.bmiHeader.biPlanes = 1;
        info.bmiHeader.biBitCount = 32;
        info.bmiHeader.biCompression = BI_RGB;
        void* bits{};
        image = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
        if (dc && image) old = SelectObject(dc, image);
    }
    ~Surface() {
        if (old) SelectObject(dc, old);
        if (image) DeleteObject(image);
        if (dc) DeleteDC(dc);
    }
};

void exercise(const Snapshot& data) {
    Surface target(3840, 2160);
    if (!target.old || target.old == HGDI_ERROR) throw std::runtime_error("CreateDIBSection");
    Canvas canvas;
    constexpr int sizes[][2]{{740,460},{1920,1080},{2560,1440},{3840,2160}};
    int i = 0;
    for (int dpi : {96,120,144,192}) {
        canvas.set_dpi(dpi);
        const auto s = canvas.scale;
        int w = sizes[i][0], h = sizes[i][1];
        ++i;
        const Layout layout{s.dip(w), s.dip(h)};
        for (int page = 0; page < 4; ++page) {
            canvas.begin(target.dc, w, h);
            render(canvas, layout, data, page, layout.max_scroll(page, data.size(page)), -1);
            canvas.finish(target.dc, {0,0,w,h});
            const Box b = layout.nav(page);
            if (GetPixel(target.dc, s.px(b.x+1), s.px(b.y+10)) != aqua)
                throw std::runtime_error("Navigation marker outside its hit area");
            if (GetPixel(target.dc, w-2, h-2) != background)
                throw std::runtime_error("Incomplete back buffer");
        }
    }
}

DWORD gdi_count() {
    GdiFlush();
    return GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS);
}
} // namespace

int main() try {
    exercise(Snapshot{});
    Snapshot data;
    aevqor::network::NetworkMonitor monitor;
    data.adapters = std::make_shared<Adapters>(monitor.enumerate_interfaces());
    History history;
    data.cache_count = update_history(history, monitor.enumerate_lan_devices(), Clock::now());
    data.history = std::make_shared<const History>(std::move(history));
    data.append(monitor.sample(std::chrono::milliseconds{50}), Clock::now());
    exercise(data);
    const DWORD before = gdi_count();
    for (int cycle = 0; cycle < 3; ++cycle) exercise(data);
    const DWORD after = gdi_count();
    std::cout << "GDI before=" << before << ", after=" << after << '\n';
    return after > before ? 1 : 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
