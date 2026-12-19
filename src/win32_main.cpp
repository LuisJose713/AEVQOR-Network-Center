#include "ui/canvas.hpp"
#include <windowsx.h>

namespace {
using namespace aevqor::ui;
constexpr UINT updated = WM_APP + 1;

struct Window {
    Canvas canvas;
    Workers workers;
    Snapshot model;
    int page{}, offset{}, wheel{}, hover{-1}, pressed{-1};

    Layout layout(HWND hwnd) const {
        RECT r{};
        GetClientRect(hwnd, &r);
        const auto scale = canvas.scale;
        return {scale.dip(r.right), scale.dip(r.bottom)};
    }
    void scroll(HWND hwnd, int target) {
        offset = std::clamp(target, 0, layout(hwnd).max_scroll(page, model.size(page)));
        InvalidateRect(hwnd, nullptr, FALSE);
    }
    void navigate(HWND hwnd, int next) {
        page = next;
        wheel = 0;
        scroll(hwnd, 0);
    }
    int hit(HWND hwnd, LPARAM point) const {
        int which = layout(hwnd).hit(GET_X_LPARAM(point), GET_Y_LPARAM(point), canvas.scale);
        return which == 4 && page != 0 ? -1 : which;
    }
    void paint(HWND hwnd) {
        PAINTSTRUCT ps{};
        HDC target = BeginPaint(hwnd, &ps);
        RECT r{};
        GetClientRect(hwnd, &r);
        if (target && r.right && r.bottom) {
            canvas.begin(target, r.right, r.bottom);
            render(canvas, layout(hwnd), model, page, offset, hover);
            canvas.finish(target, ps.rcPaint);
        }
        EndPaint(hwnd, &ps);
    }
};

LRESULT CALLBACK window_proc(HWND hwnd, UINT message, WPARAM w, LPARAM l) {
    if (message == WM_NCCREATE) {
        auto* create = reinterpret_cast<CREATESTRUCTW*>(l);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(create->lpCreateParams));
    }
    auto* window = reinterpret_cast<Window*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (!window) return DefWindowProcW(hwnd, message, w, l);
    auto& app = *window;
    switch (message) {
    case WM_CREATE:
        app.canvas.set_dpi(static_cast<int>(GetDpiForWindow(hwnd)));
        try {
            app.workers.start([hwnd] { PostMessageW(hwnd, updated, 0, 0); });
        } catch (...) {
            app.workers.stop();
            MessageBoxW(hwnd, L"No se pudo iniciar el monitoreo.", L"AEVQOR", MB_ICONERROR);
            return -1;
        }
        return 0;
    case updated:
        app.model = app.workers.snapshot();
        app.scroll(hwnd, app.offset);
        return 0;
    case WM_PAINT: app.paint(hwnd); return 0;
    case WM_ERASEBKGND: return 1;
    case WM_SIZE:
        if (w != SIZE_MINIMIZED) app.scroll(hwnd, app.offset);
        return 0;
    case WM_DPICHANGED: {
        app.canvas.set_dpi(LOWORD(w));
        const auto& bounds = *reinterpret_cast<const RECT*>(l);
        SetWindowPos(hwnd, nullptr, bounds.left, bounds.top, bounds.right - bounds.left,
                     bounds.bottom - bounds.top, SWP_NOZORDER | SWP_NOACTIVATE);
        app.scroll(hwnd, app.offset);
        return 0;
    }
    case WM_GETMINMAXINFO: {
        auto& info = *reinterpret_cast<MINMAXINFO*>(l);
        auto scale = app.canvas.scale;
        RECT min{0, 0, scale.px(740), scale.px(460)};
        AdjustWindowRectExForDpi(&min, WS_OVERLAPPEDWINDOW, FALSE, 0, scale.dpi);
        info.ptMinTrackSize = {min.right - min.left, min.bottom - min.top};
        return 0;
    }
    case WM_MOUSEMOVE: {
        int hover = app.hit(hwnd, l);
        if (app.hover != hover) {
            app.hover = hover;
            TRACKMOUSEEVENT event{sizeof(event), TME_LEAVE, hwnd, 0};
            TrackMouseEvent(&event);
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        if (hover >= 0) SetCursor(LoadCursorW(nullptr, IDC_HAND));
        return 0;
    }
    case WM_MOUSELEAVE:
        app.hover = -1;
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    case WM_LBUTTONDOWN:
        app.pressed = app.hit(hwnd, l);
        if (app.pressed >= 0) SetCapture(hwnd);
        return 0;
    case WM_CAPTURECHANGED: app.pressed = -1; return 0;
    case WM_LBUTTONUP: {
        int item = app.hit(hwnd, l);
        bool inside = item >= 0 && app.pressed == item;
        if (GetCapture() == hwnd) ReleaseCapture();
        if (inside) app.navigate(hwnd, item == 4 ? 1 : item);
        return 0;
    }
    case WM_MOUSEWHEEL:
        if (app.page) {
            app.wheel += GET_WHEEL_DELTA_WPARAM(w);
            app.scroll(hwnd, app.offset - app.wheel / WHEEL_DELTA * 3);
            app.wheel %= WHEEL_DELTA;
        }
        return 0;
    case WM_KEYDOWN: {
        const int step = app.layout(hwnd).visible(app.page);
        if (w >= '1' && w <= '4') app.navigate(hwnd, static_cast<int>(w - '1'));
        else if (w == VK_TAB) app.navigate(hwnd, (app.page + (GetKeyState(VK_SHIFT) < 0 ? 3 : 1)) % 4);
        else if (w == VK_UP || w == VK_DOWN) app.scroll(hwnd, app.offset + (w == VK_UP ? -1 : 1));
        else if (w == VK_PRIOR || w == VK_NEXT) app.scroll(hwnd, app.offset + (w == VK_PRIOR ? -step : step));
        else if (w == VK_HOME || w == VK_END) app.scroll(hwnd, w == VK_HOME ? 0 : app.model.size(app.page));
        else break;
        return 0;
    }
    case WM_DESTROY:
        app.workers.stop();
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, message, w, l);
}
} // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int show) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    Window app;
    app.canvas.set_dpi(static_cast<int>(GetDpiForSystem()));
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = window_proc;
    wc.hInstance = instance;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    wc.lpszClassName = L"AEVQORNetworkCenterWindow";
    if (!RegisterClassExW(&wc)) return 1;
    RECT area{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &area, 0);
    int width = std::min<int>(app.canvas.scale.px(1440), area.right - area.left);
    int height = std::min<int>(app.canvas.scale.px(900), area.bottom - area.top);
    HWND hwnd = CreateWindowExW(0, wc.lpszClassName, L"AEVQOR Network Center",
        WS_OVERLAPPEDWINDOW, area.left + (area.right - area.left - width) / 2,
        area.top + (area.bottom - area.top - height) / 2, width, height,
        nullptr, nullptr, instance, &app);
    if (!hwnd) return 1;
    ShowWindow(hwnd, show);
    UpdateWindow(hwnd);
    MSG message{};
    int status;
    while ((status = GetMessageW(&message, nullptr, 0, 0)) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    return status < 0 ? 1 : static_cast<int>(message.wParam);
}
