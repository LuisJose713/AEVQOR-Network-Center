#include "aevqor/network_monitor.hpp"
#include "aevqor/network_diagnostics.hpp"

#include <windows.h>
#include <windowsx.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace {
constexpr COLORREF bg = RGB(10, 14, 22);
constexpr COLORREF panel = RGB(17, 24, 36);
constexpr COLORREF panel2 = RGB(21, 30, 44);
constexpr COLORREF line = RGB(39, 51, 69);
constexpr COLORREF muted = RGB(133, 149, 171);
constexpr COLORREF white = RGB(235, 242, 250);
constexpr COLORREF cyan = RGB(58, 205, 226);
constexpr COLORREF green = RGB(77, 214, 151);
constexpr COLORREF blue = RGB(89, 145, 255);
constexpr UINT_PTR refresh_timer = 1;
constexpr UINT devices_updated_message = WM_APP + 1;
constexpr UINT diagnostics_updated_message = WM_APP + 2;

struct LanHistoryEntry {
    aevqor::network::LanDeviceSnapshot device;
    std::chrono::system_clock::time_point first_seen;
    std::chrono::system_clock::time_point last_seen;
    std::uint64_t observations{};
    bool in_current_cache{};
};

struct AppState {
    std::mutex mutex;
    std::vector<aevqor::network::ThroughputSample> samples;
    std::vector<aevqor::network::InterfaceSnapshot> interfaces;
    std::vector<aevqor::network::LanDeviceSnapshot> devices;
    std::vector<LanHistoryEntry> lan_history;
    std::vector<aevqor::network::InterfaceDiagnostics> diagnostics;
    bool diagnostics_ready{};
    bool diagnostics_error{};
    bool devices_error{};
    std::wstring devices_error_text;
    std::array<double, 48> download{};
    std::array<double, 48> upload{};
    std::size_t cursor{};
    bool has_sample{};
    bool monitoring_error{};
    std::wstring error;
    int page{};
    int scroll_offset{};
    HFONT regular{};
    HFONT medium{};
    HFONT heading{};
    HFONT small{};
    std::unique_ptr<aevqor::network::MonitorSession> session;
    std::jthread devices_worker;
    std::jthread diagnostics_worker;
} state;

std::wstring widen(const std::string& value) {
    if (value.empty()) return L"—";
    const int count = MultiByteToWideChar(CP_UTF8, 0, value.c_str(), -1, nullptr, 0);
    if (count <= 1) return L"—";
    std::wstring result(static_cast<std::size_t>(count), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, value.c_str(), -1, result.data(), count);
    result.resize(static_cast<std::size_t>(count - 1));
    return result;
}

void fill(HDC dc, const RECT& r, COLORREF color, int radius = 12) {
    HBRUSH brush = CreateSolidBrush(color);
    HPEN pen = CreatePen(PS_SOLID, 1, color);
    auto oldBrush = SelectObject(dc, brush);
    auto oldPen = SelectObject(dc, pen);
    RoundRect(dc, r.left, r.top, r.right, r.bottom, radius, radius);
    SelectObject(dc, oldBrush);
    SelectObject(dc, oldPen);
    DeleteObject(brush);
    DeleteObject(pen);
}

void text(HDC dc, int x, int y, const std::wstring& value, COLORREF color,
          HFONT font, UINT format = DT_LEFT | DT_VCENTER | DT_SINGLELINE) {
    SetTextColor(dc, color);
    SetBkMode(dc, TRANSPARENT);
    auto old = SelectObject(dc, font);
    RECT r{x, y, 2400, y + 34};
    DrawTextW(dc, value.c_str(), -1, &r, format);
    SelectObject(dc, old);
}

void line_rect(HDC dc, int x1, int y1, int x2, int y2, COLORREF color) {
    HPEN pen = CreatePen(PS_SOLID, 1, color);
    auto old = SelectObject(dc, pen);
    MoveToEx(dc, x1, y1, nullptr);
    LineTo(dc, x2, y2);
    SelectObject(dc, old);
    DeleteObject(pen);
}

void metric_card(HDC dc, RECT r, const wchar_t* label, const std::wstring& value,
                 const wchar_t* unit, COLORREF accent, const wchar_t* footnote) {
    fill(dc, r, panel);
    text(dc, r.left + 20, r.top + 16, label, muted, state.small);
    text(dc, r.left + 20, r.top + 48, value, white, state.heading);
    SIZE size{};
    GetTextExtentPoint32W(dc, value.c_str(), static_cast<int>(value.size()), &size);
    text(dc, r.left + 26 + size.cx, r.top + 55, unit, muted, state.regular);
    RECT stripe{r.left + 20, r.bottom - 22, r.left + 42, r.bottom - 18};
    fill(dc, stripe, accent, 4);
    text(dc, r.left + 52, r.bottom - 29, footnote, muted, state.small);
}

void draw_chart(HDC dc, RECT r) {
    fill(dc, r, panel);
    text(dc, r.left + 20, r.top + 17, L"Ancho de banda", white, state.medium);
    text(dc, r.left + 20, r.top + 48, L"Tráfico en tiempo real  ·  últimas 48 muestras", muted, state.small);
    const int left = r.left + 22, right = r.right - 22;
    const int chartHeight = r.bottom - r.top;
    const int top = r.top + (std::min)(92, (std::max)(54, chartHeight / 3));
    const int bottom = (std::max)(top + 8, static_cast<int>(r.bottom) - 28);
    for (int i = 0; i < 4; ++i) {
        const int y = top + (bottom - top) * i / 3;
        line_rect(dc, left, y, right, y, line);
    }
    std::array<double, 48> down{}, up{};
    std::size_t cursor = 0;
    {
        std::lock_guard lock(state.mutex);
        down = state.download;
        up = state.upload;
        cursor = state.cursor;
    }
    double maxValue = 1.0;
    for (double v : down) maxValue = (std::max)(maxValue, v);
    for (double v : up) maxValue = (std::max)(maxValue, v);
    maxValue = (std::max)(maxValue * 1.15, 5.0);
    auto plot = [&](const std::array<double, 48>& values, COLORREF color) {
        HPEN pen = CreatePen(PS_SOLID, 2, color);
        auto old = SelectObject(dc, pen);
        for (int i = 0; i < 48; ++i) {
            const int index = (static_cast<int>(cursor) + i) % 48;
            const int x = left + (right - left) * i / 47;
            const int y = bottom - static_cast<int>((bottom - top) * values[index] / maxValue);
            if (i == 0) MoveToEx(dc, x, y, nullptr); else LineTo(dc, x, y);
        }
        SelectObject(dc, old);
        DeleteObject(pen);
    };
    plot(down, cyan);
    plot(up, blue);
    RECT legend1{left, r.bottom - 21, left + 10, r.bottom - 13};
    RECT legend2{left + 122, r.bottom - 21, left + 132, r.bottom - 13};
    fill(dc, legend1, cyan, 3); fill(dc, legend2, blue, 3);
    text(dc, left + 16, r.bottom - 29, L"Descarga", muted, state.small);
    text(dc, left + 138, r.bottom - 29, L"Subida", muted, state.small);
}

void draw_sidebar(HDC dc, int height) {
    RECT side{0, 0, 236, height};
    fill(dc, side, RGB(13, 19, 29), 0);
    text(dc, 24, 24, L"AEVQOR", white, state.heading);
    text(dc, 25, 58, L"CENTRO DE RED", cyan, state.small);
    line_rect(dc, 20, 103, 216, 103, line);
    text(dc, 24, 126, L"ÁREAS DE TRABAJO", muted, state.small);
    const wchar_t* labels[] = {L"Resumen", L"Interfaces", L"Dispositivos LAN", L"Diagnóstico"};
    const wchar_t* glyphs[] = {L"◫", L"▦", L"⌘", L"⌁"};
    for (int i = 0; i < 4; ++i) {
        RECT item{12, 160 + i * 52, 224, 204 + i * 52};
        if (state.page == i) fill(dc, item, RGB(27, 47, 65), 9);
        text(dc, 28, 165 + i * 52, glyphs[i], state.page == i ? cyan : muted, state.medium);
        text(dc, 60, 165 + i * 52, labels[i], state.page == i ? white : muted, state.medium);
        if (state.page == i) {
            RECT marker{12, 170 + i * 52, 15, 194 + i * 52};
            fill(dc, marker, cyan, 2);
        }
    }
    RECT status{18, height - 92, 218, height - 28};
    fill(dc, status, panel);
    RECT dot{34, height - 67, 42, height - 59};
    fill(dc, dot, green, 4);
    text(dc, 52, height - 76, L"MONITOREO LOCAL", muted, state.small);
    text(dc, 34, height - 49, L"Windows · Nativo", white, state.small);
}

void paint(HWND hwnd) {
    PAINTSTRUCT ps{};
    HDC target = BeginPaint(hwnd, &ps);
    RECT client{}; GetClientRect(hwnd, &client);
    const int width = client.right, height = client.bottom;
    HDC dc = CreateCompatibleDC(target);
    HBITMAP bitmap = CreateCompatibleBitmap(target, width, height);
    auto oldBitmap = SelectObject(dc, bitmap);
    HBRUSH background = CreateSolidBrush(bg);
    FillRect(dc, &client, background);
    DeleteObject(background);

    draw_sidebar(dc, height);
    const int x = 270, contentWidth = (std::max)(320, width - x - 34);
    const wchar_t* page_title = state.page == 0 ? L"Resumen de red" :
        (state.page == 1 ? L"Interfaces de red" :
         (state.page == 2 ? L"Dispositivos de red local" : L"Diagnóstico de conectividad"));
    const wchar_t* page_subtitle = state.page == 0 ? L"El estado de tu conexión, de un vistazo." :
        (state.page == 1 ? L"Adaptadores físicos y virtuales detectados por Windows." :
         (state.page == 2 ? L"Dispositivos registrados en la caché de vecinos de Windows." :
          L"Pruebas ICMP por adaptador: gateway local y alcance IPv4 externo."));
    text(dc, x, 24, page_title, white, state.heading);
    text(dc, x, 61, page_subtitle, muted, state.regular);
    text(dc, width - 190, 28, L"EN VIVO  ●", green, state.small);

    std::vector<aevqor::network::ThroughputSample> samples;
    bool hasSample = false, failed = false;
    std::wstring error;
    {
        std::lock_guard lock(state.mutex);
        samples = state.samples; hasSample = state.has_sample;
        failed = state.monitoring_error; error = state.error;
    }

    if (state.page == 0) {
        double down = 0, up = 0;
        for (const auto& s : samples) {
            down += s.download_megabits_per_second();
            up += s.upload_megabits_per_second();
        }
        const int gap = 16;
        const bool compact = contentWidth < 900;
        const int columns = compact ? 2 : 4;
        const int cardW = (contentWidth - gap * (columns - 1)) / columns;
        const int cardH = 126;
        const int top = 112;
            metric_card(dc, {x, top, x + cardW, top + cardH}, L"DESCARGA",
                    hasSample ? std::to_wstring(down).substr(0, 5) : L"—", L"Mbps", cyan,
                    L"Velocidad actual");
        metric_card(dc, {x + cardW + gap, top, x + 2 * cardW + gap, top + cardH},
                    L"SUBIDA", hasSample ? std::to_wstring(up).substr(0, 5) : L"—",
                    L"Mbps", blue, L"Velocidad actual");
        const int thirdX = compact ? x : x + 2 * (cardW + gap);
        const int fourthX = compact ? x + cardW + gap : x + 3 * (cardW + gap);
        const int secondTop = top + (compact ? cardH + gap : 0);
        metric_card(dc, {thirdX, secondTop, thirdX + cardW, secondTop + cardH},
                    L"ADAPTADORES", std::to_wstring(samples.size()), L"activos", green,
                    L"Detectados por Windows");
        metric_card(dc, {fourthX, secondTop, fourthX + cardW, secondTop + cardH},
                    L"MONITOREO", failed ? L"Error" : (hasSample ? L"Activo" : L"Iniciando"),
                    L"", failed ? RGB(255, 115, 115) : green, L"Sesión local");

        const int chartTop = compact ? 398 : 258;
        draw_chart(dc, {x, chartTop, x + contentWidth, height - 198});
        RECT box{x, height - 174, x + contentWidth, height - 30};
        fill(dc, box, panel);
        text(dc, x + 20, height - 160, L"Conexión activa", white, state.medium);
        if (samples.empty()) {
            text(dc, x + 20, height - 112,
                 failed ? error : L"Esperando datos de las interfaces de red de Windows…",
                 muted, state.regular);
        } else {
            const auto& nic = samples.front().interface;
            text(dc, x + 20, height - 116, widen(nic.description), white, state.regular);
            text(dc, x + 20, height - 82, L"IPv4  " + widen(nic.ipv4) +
                 L"     IPv6  " + widen(nic.ipv6), muted, state.small);
        }
    } else if (state.page == 1) {
        std::vector<aevqor::network::InterfaceSnapshot> interfaces;
        {
            std::lock_guard lock(state.mutex);
            interfaces = state.interfaces;
        }
        RECT box{x, 112, x + contentWidth, height - 30};
        fill(dc, box, panel);
        text(dc, x + 22, 132, L"ADAPTADOR", muted, state.small);
        text(dc, x + contentWidth - 310, 132, L"DIRECCIÓN IPv4", muted, state.small);
        text(dc, x + contentWidth - 135, 132, L"ESTADO", muted, state.small);
        line_rect(dc, x + 20, 168, x + contentWidth - 20, 168, line);
        int row = 0;
        const int listTop = 176, listBottom = height - 92;
        const int visibleRows = (std::max)(1, (listBottom - listTop) / 100);
        const int maxOffset = (std::max)(0, static_cast<int>(interfaces.size()) - visibleRows);
        const int offset = (std::clamp)(state.scroll_offset, 0, maxOffset);
        IntersectClipRect(dc, x + 12, listTop, x + contentWidth - 12, listBottom);
        for (const auto& interface : interfaces) {
            const int y = 184 + (row - offset) * 100;
            text(dc, x + 22, y, widen(interface.description), white, state.medium);
            std::wstring details = widen(interface.name) + L"  ·  " +
                widen(interface.connection_type);
            if (interface.link_speed_megabits_per_second > 0.0) {
                details += L"  ·  Enlace " +
                    std::to_wstring(interface.link_speed_megabits_per_second).substr(0, 6) +
                    L" Mbps";
            } else {
                details += L"  ·  Velocidad no disponible";
            }
            text(dc, x + 22, y + 27, details, muted, state.small);
            text(dc, x + 22, y + 49,
                 L"Puerta de enlace  " + widen(interface.gateway_ipv4),
                 muted, state.small);
            std::wstring dns_details = L"DNS  ";
            if (interface.dns_servers.empty()) {
                dns_details += L"No informado";
            } else {
                for (std::size_t i = 0; i < interface.dns_servers.size(); ++i) {
                    if (i != 0) dns_details += L"  ·  ";
                    dns_details += widen(interface.dns_servers[i]);
                }
            }
            text(dc, x + 22, y + 70, dns_details, muted, state.small);
            text(dc, x + contentWidth - 310, y + 10,
                 widen(interface.ipv4), muted, state.regular);
            text(dc, x + contentWidth - 135, y + 10,
                 interface.operational ? L"●  Conectado" : L"○  Desconectado",
                 interface.operational ? green : muted, state.small);
            line_rect(dc, x + 20, y + 88, x + contentWidth - 20, y + 88, line);
            ++row;
        }
        if (interfaces.empty()) {
            text(dc, x + 24, 205, failed ? error :
                 L"Windows aún no ha informado de ningún adaptador de red.", muted, state.regular);
        }
        SelectClipRgn(dc, nullptr);
        text(dc, x + 22, height - 64,
             L"Inventario completo · incluye interfaces desconectadas · usa la rueda para desplazarte.",
             muted, state.small);
    } else if (state.page == 2) {
        std::vector<LanHistoryEntry> history;
        bool discovery_failed = false;
        std::wstring discovery_error;
        {
            std::lock_guard lock(state.mutex);
            history = state.lan_history;
            discovery_failed = state.devices_error;
            discovery_error = state.devices_error_text;
        }
        std::sort(history.begin(), history.end(),
            [](const LanHistoryEntry& left, const LanHistoryEntry& right) {
                return left.last_seen > right.last_seen;
            });
        RECT box{x, 112, x + contentWidth, height - 30};
        fill(dc, box, panel);
        const auto active_count = std::count_if(history.begin(), history.end(),
            [](const LanHistoryEntry& entry) { return entry.in_current_cache; });
        text(dc, x + 22, 132, L"DIRECCIÓN IP", muted, state.small);
        text(dc, x + 245, 132, L"DIRECCIÓN MAC", muted, state.small);
        text(dc, x + contentWidth - 250, 132, L"ÚLTIMA DETECCIÓN", muted, state.small);
        line_rect(dc, x + 20, 168, x + contentWidth - 20, 168, line);
        int row = 0;
        const int listTop = 176, listBottom = height - 92;
        const int visibleRows = (std::max)(1, (listBottom - listTop) / 58);
        const int maxOffset = (std::max)(0, static_cast<int>(history.size()) - visibleRows);
        const int offset = (std::clamp)(state.scroll_offset, 0, maxOffset);
        IntersectClipRect(dc, x + 12, listTop, x + contentWidth - 12, listBottom);
        const auto now = std::chrono::system_clock::now();
        for (const auto& entry : history) {
            const int y = 184 + (row - offset) * 58;
            text(dc, x + 22, y + 5, widen(entry.device.ipv4), white, state.medium);
            text(dc, x + 245, y + 5, widen(entry.device.mac_address), muted, state.regular);
            const auto age = std::chrono::duration_cast<std::chrono::seconds>(
                now - entry.last_seen).count();
            const std::wstring seen = age < 2 ? L"Hace un momento" :
                (std::to_wstring(age) + L" s");
            const auto first_age = std::chrono::duration_cast<std::chrono::seconds>(
                now - entry.first_seen).count();
            const std::wstring first = L"Primera: " +
                (first_age < 2 ? std::wstring(L"hace un momento") :
                 std::to_wstring(first_age) + L" s");
            text(dc, x + 245, y + 27, first, muted, state.small);
            text(dc, x + contentWidth - 250, y + 5, seen, muted, state.small);
            const std::wstring status = entry.in_current_cache
                ? (entry.device.is_router ? L"En caché · Enrutador" : L"En caché")
                : L"Fuera de caché";
            text(dc, x + contentWidth - 250, y + 27,
                 status + L" · " + std::to_wstring(entry.observations) + L" observaciones",
                 entry.in_current_cache ? green : muted, state.small);
            line_rect(dc, x + 20, y + 48, x + contentWidth - 20, y + 48, line);
            ++row;
        }
        if (history.empty()) {
            text(dc, x + 24, 205, discovery_failed ? discovery_error :
                 L"No se han detectado vecinos IPv4 durante esta sesión.",
                 muted, state.regular);
        }
        SelectClipRgn(dc, nullptr);
        const std::wstring summary = L"Historial de sesión · " +
            std::to_wstring(active_count) + L" en caché · " +
            std::to_wstring(history.size()) + L" observados · usa la rueda para desplazarte";
        text(dc, x + 22, height - 64, summary, muted, state.small);
    }

    } else {
        std::vector<aevqor::network::InterfaceDiagnostics> diagnostics;
        bool ready = false, diagnostic_error = false;
        {
            std::lock_guard lock(state.mutex);
            diagnostics = state.diagnostics;
            ready = state.diagnostics_ready;
            diagnostic_error = state.diagnostics_error;
        }
        RECT box{x, 112, x + contentWidth, height - 30};
        fill(dc, box, panel);
        text(dc, x + 22, 132, L"ADAPTADOR / DIRECCIÓN LOCAL", muted, state.small);
        text(dc, x + contentWidth - 470, 132, L"GATEWAY · LATENCIA / PÉRDIDA", muted, state.small);
        text(dc, x + contentWidth - 230, 132, L"IPv4 EXTERNA", muted, state.small);
        line_rect(dc, x + 20, 168, x + contentWidth - 20, 168, line);
        auto probe_text = [](const aevqor::network::ProbeResult& probe) {
            using aevqor::network::ProbeStatus;
            if (probe.status == ProbeStatus::unavailable) return std::wstring(L"No disponible");
            if (probe.status == ProbeStatus::error) return std::wstring(L"Error ") + std::to_wstring(probe.system_error);
            if (probe.status == ProbeStatus::no_response) return std::wstring(L"Sin respuesta ICMP · 100% pérdida");
            return std::to_wstring(probe.average_latency_ms).substr(0, 5) +
                L" ms · " + std::to_wstring(probe.packet_loss_percent).substr(0, 4) + L"% pérdida";
        };
        int row = 0;
        const int listTop = 176, listBottom = height - 92;
        const int visibleRows = (std::max)(1, (listBottom - listTop) / 112);
        const int maxOffset = (std::max)(0, static_cast<int>(diagnostics.size()) - visibleRows);
        const int offset = (std::clamp)(state.scroll_offset, 0, maxOffset);
        IntersectClipRect(dc, x + 12, listTop, x + contentWidth - 12, listBottom);
        for (const auto& item : diagnostics) {
            const int y = 184 + (row - offset) * 112;
            text(dc, x + 22, y + 2, widen(item.interface_name), white, state.medium);
            text(dc, x + 22, y + 29, widen(item.local_ipv4) + L"  ·  Índice " +
                 std::to_wstring(item.interface_index), muted, state.small);
            text(dc, x + contentWidth - 470, y + 2,
                 L"Gateway " + probe_text(item.gateway),
                 item.gateway.status == aevqor::network::ProbeStatus::success ? green : muted,
                 state.regular);
            text(dc, x + contentWidth - 470, y + 31,
                 L"Destino 1.1.1.1  " + probe_text(item.internet),
                 item.internet.status == aevqor::network::ProbeStatus::success ? cyan : muted,
                 state.regular);
            text(dc, x + 22, y + 57,
                 L"Prueba por esta interfaz · " +
                 std::to_wstring(item.gateway.packets_received) + L"/" +
                 std::to_wstring(item.gateway.packets_sent) + L" respuestas al gateway",
                 muted, state.small);
            line_rect(dc, x + 20, y + 92, x + contentWidth - 20, y + 92, line);
            ++row;
        }
        if (diagnostics.empty()) {
            const std::wstring message = !ready
                ? L"Preparando pruebas de conectividad por adaptador…"
                : (diagnostic_error ? L"No fue posible completar el diagnóstico."
                                    : L"No hay interfaces IPv4 operativas con las que probar.");
            text(dc, x + 24, 205, message, muted, state.regular);
        }
        SelectClipRgn(dc, nullptr);
        text(dc, x + 22, height - 64,
             L"ICMP · 2 solicitudes por destino · actualización periódica · sin respuesta no significa equipo desconectado.",
             muted, state.small);
    }

    BitBlt(target, 0, 0, width, height, dc, 0, 0, SRCCOPY);
    SelectObject(dc, oldBitmap);
    DeleteObject(bitmap);
    DeleteDC(dc);
    EndPaint(hwnd, &ps);
}

LRESULT CALLBACK window_proc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
    case WM_PAINT:
        paint(hwnd);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_CREATE:
        SetTimer(hwnd, refresh_timer, 1000, nullptr);
        state.devices_worker = std::jthread([hwnd](std::stop_token token) {
            std::mutex wait_mutex;
            std::condition_variable_any wait_condition;
            while (!token.stop_requested()) {
                try {
                    aevqor::network::NetworkMonitor monitor;
                    auto interfaces = monitor.enumerate_interfaces();
                    auto devices = monitor.enumerate_lan_devices();
                    const auto observed_at = std::chrono::system_clock::now();
                    {
                        std::lock_guard lock(state.mutex);
                        state.interfaces = std::move(interfaces);
                        state.devices = devices;
                        for (auto& entry : state.lan_history) entry.in_current_cache = false;
                        for (const auto& device : devices) {
                            const auto found = std::find_if(state.lan_history.begin(),
                                state.lan_history.end(), [&](const LanHistoryEntry& entry) {
                                    return entry.device.interface_index == device.interface_index &&
                                           entry.device.mac_address == device.mac_address;
                                });
                            if (found == state.lan_history.end()) {
                                state.lan_history.push_back(
                                    LanHistoryEntry{device, observed_at, observed_at, 1, true});
                            } else {
                                found->device = device;
                                found->last_seen = observed_at;
                                ++found->observations;
                                found->in_current_cache = true;
                            }
                        }
                        // Keep the session history bounded even on large or noisy networks.
                        constexpr std::size_t max_history_entries = 256;
                        if (state.lan_history.size() > max_history_entries) {
                            std::stable_sort(state.lan_history.begin(), state.lan_history.end(),
                                [](const LanHistoryEntry& left, const LanHistoryEntry& right) {
                                    return left.last_seen > right.last_seen;
                                });
                            state.lan_history.resize(max_history_entries);
                        }
                        state.devices_error = false;
                        state.devices_error_text.clear();
                    }
                } catch (const std::exception& e) {
                    const std::string message = e.what();
                    std::lock_guard lock(state.mutex);
                    state.devices_error = true;
                    state.devices_error_text = widen(message);
                } catch (...) {
                    std::lock_guard lock(state.mutex);
                    state.devices_error = true;
                    state.devices_error_text = L"Falló la detección de la red local.";
                }
                if (!PostMessageW(hwnd, devices_updated_message, 0, 0)) break;
                std::unique_lock wait_lock(wait_mutex);
                wait_condition.wait_for(wait_lock, token, std::chrono::seconds{5},
                    [] { return false; });
            }
        });
        state.diagnostics_worker = std::jthread([hwnd](std::stop_token token) {
            std::mutex wait_mutex;
            std::condition_variable_any wait_condition;
            while (!token.stop_requested()) {
                bool failed = false;
                try {
                    aevqor::network::NetworkMonitor monitor;
                    const auto interfaces = monitor.enumerate_interfaces();
                    aevqor::network::NetworkDiagnostics diagnostics;
                    auto results = diagnostics.diagnose_interfaces(interfaces, 2, 350, 4);
                    std::lock_guard lock(state.mutex);
                    state.diagnostics = std::move(results);
                    state.diagnostics_ready = true;
                    state.diagnostics_error = false;
                } catch (...) {
                    failed = true;
                    std::lock_guard lock(state.mutex);
                    state.diagnostics_ready = true;
                    state.diagnostics_error = true;
                }
                if (!PostMessageW(hwnd, diagnostics_updated_message, 0, 0)) break;
                std::unique_lock wait_lock(wait_mutex);
                wait_condition.wait_for(wait_lock, token, std::chrono::seconds{10},
                    [] { return false; });
                if (failed && token.stop_requested()) break;
            }
        });
        state.session = std::make_unique<aevqor::network::MonitorSession>();
        state.session->start(std::chrono::seconds{1},
            [](const std::vector<aevqor::network::ThroughputSample>& samples) {
                double down = 0, up = 0;
                for (const auto& sample : samples) {
                    down += sample.download_megabits_per_second();
                    up += sample.upload_megabits_per_second();
                }
                std::lock_guard lock(state.mutex);
                state.samples = samples;
                state.download[state.cursor] = down;
                state.upload[state.cursor] = up;
                state.cursor = (state.cursor + 1) % state.download.size();
                state.has_sample = true;
                state.monitoring_error = false;
            },
            [](std::exception_ptr error) {
                std::wstring message = L"Falló el monitoreo.";
                try { if (error) std::rethrow_exception(error); }
                catch (const std::exception& e) {
                    const std::string what = e.what();
                    message = widen(what);
                } catch (...) {}
                std::lock_guard lock(state.mutex);
                state.monitoring_error = true;
                state.error = message;
            });
        return 0;
    case WM_TIMER:
        if (wParam == refresh_timer) InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    case devices_updated_message:
    case diagnostics_updated_message:
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    case WM_LBUTTONUP: {
        const int x = GET_X_LPARAM(lParam), y = GET_Y_LPARAM(lParam);
        if (x < 236 && y >= 150 && y < 368) {
            state.page = (y - 160) / 52;
            state.scroll_offset = 0;
            if (state.page < 0) state.page = 0;
            if (state.page > 3) state.page = 3;
            InvalidateRect(hwnd, nullptr, TRUE);
        }
        return 0;
    }
    case WM_MOUSEWHEEL: {
        POINT cursor{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        ScreenToClient(hwnd, &cursor);
        if (cursor.x >= 236 && state.page != 0) {
            const int direction = GET_WHEEL_DELTA_WPARAM(wParam) > 0 ? -3 : 3;
            state.scroll_offset = (std::max)(0, state.scroll_offset + direction);
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    }
    case WM_GETMINMAXINFO: {
        auto info = reinterpret_cast<MINMAXINFO*>(lParam);
        info->ptMinTrackSize.x = 900;
        info->ptMinTrackSize.y = 700;
        return 0;
    }
    case WM_DESTROY:
        KillTimer(hwnd, refresh_timer);
        if (state.diagnostics_worker.joinable()) {
            state.diagnostics_worker.request_stop();
            state.diagnostics_worker.join();
        }
        if (state.devices_worker.joinable()) {
            state.devices_worker.request_stop();
            state.devices_worker.join();
        }
        if (state.session) { state.session->stop(); state.session.reset(); }
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, message, wParam, lParam);
}
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int show) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    state.regular = CreateFontW(-15, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
        DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    state.medium = CreateFontW(-15, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
        DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    state.heading = CreateFontW(-25, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
        DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    state.small = CreateFontW(-11, 0, 0, 0, FW_MEDIUM, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
        DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");

    WNDCLASSEXW wc{sizeof(wc)};
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = window_proc;
    wc.hInstance = instance;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hIcon = LoadIcon(nullptr, IDI_APPLICATION);
    wc.hbrBackground = CreateSolidBrush(bg);
    wc.lpszClassName = L"AEVQORNetworkCenterWindow";
    if (!RegisterClassExW(&wc)) return 1;

    HWND hwnd = CreateWindowExW(0, wc.lpszClassName, L"AEVQOR Centro de Red",
        WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, 1440, 900,
        nullptr, nullptr, instance, nullptr);
    if (!hwnd) return 1;
    ShowWindow(hwnd, show);
    UpdateWindow(hwnd);

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    DeleteObject(state.regular);
    DeleteObject(state.medium);
    DeleteObject(state.heading);
    DeleteObject(state.small);
    return static_cast<int>(msg.wParam);
}
