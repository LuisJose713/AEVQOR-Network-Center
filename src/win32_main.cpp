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
constexpr COLORREF bg = RGB(12, 16, 22);
constexpr COLORREF panel = RGB(19, 25, 34);
constexpr COLORREF panel2 = RGB(25, 33, 44);
constexpr COLORREF line = RGB(39, 49, 62);
constexpr COLORREF muted = RGB(153, 166, 183);
constexpr COLORREF white = RGB(238, 241, 245);
constexpr COLORREF cyan = RGB(91, 201, 210);
constexpr COLORREF green = RGB(104, 190, 145);
constexpr COLORREF blue = RGB(112, 151, 210);
constexpr COLORREF violet = RGB(151, 139, 194);
constexpr COLORREF surface = RGB(21, 28, 38);
constexpr COLORREF border = RGB(43, 55, 71);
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
    fill(dc, r, surface, 10);
    HPEN edge = CreatePen(PS_SOLID, 1, border);
    auto old_edge = SelectObject(dc, edge);
    auto old_brush = SelectObject(dc, GetStockObject(NULL_BRUSH));
    RoundRect(dc, r.left, r.top, r.right, r.bottom, 10, 10);
    SelectObject(dc, old_brush);
    SelectObject(dc, old_edge);
    DeleteObject(edge);
    RECT accent_bar{r.left + 18, r.top + 18, r.left + 22, r.top + 48};
    fill(dc, accent_bar, accent, 3);
    text(dc, r.left + 34, r.top + 15, label, muted, state.small);
    text(dc, r.left + 20, r.top + 48, value, white, state.heading);
    SIZE size{};
    GetTextExtentPoint32W(dc, value.c_str(), static_cast<int>(value.size()), &size);
    text(dc, r.left + 26 + size.cx, r.top + 55, unit, muted, state.regular);
    line_rect(dc, r.left + 18, r.bottom - 38, r.right - 18, r.bottom - 38, border);
    text(dc, r.left + 20, r.bottom - 31, footnote, muted, state.small);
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
    RECT side{0, 0, 240, height};
    fill(dc, side, RGB(10, 15, 23), 0);
    line_rect(dc, 239, 0, 239, height, RGB(34, 44, 58));
    RECT brand_mark{22, 27, 26, 59};
    fill(dc, brand_mark, cyan, 2);
    text(dc, 38, 22, L"AEVQOR", white, state.heading);
    text(dc, 39, 57, L"NETWORK CENTER", muted, state.small);
    text(dc, 22, 103, L"WORKSPACE", muted, state.small);
    line_rect(dc, 22, 129, 218, 129, line);
    text(dc, 22, 149, L"MONITOREO", muted, state.small);
    const wchar_t* labels[] = {L"Vista general", L"Interfaces", L"Red local", L"Diagnóstico"};
    const wchar_t* glyphs[] = {L"01", L"02", L"03", L"04"};
    for (int i = 0; i < 4; ++i) {
        RECT item{12, 174 + i * 58, 226, 222 + i * 58};
        if (state.page == i) {
            fill(dc, item, RGB(25, 43, 61), 8);
            RECT marker{14, 186 + i * 58, 17, 210 + i * 58};
            fill(dc, marker, cyan, 2);
        }
        text(dc, 27, 181 + i * 58, glyphs[i], state.page == i ? cyan : RGB(105, 120, 139), state.small);
        text(dc, 66, 181 + i * 58, labels[i], state.page == i ? white : muted, state.medium);
    }
    RECT status{14, height - 105, 224, height - 18};
    fill(dc, status, RGB(17, 24, 33), 9);
    RECT dot{29, height - 79, 35, height - 73};
    fill(dc, dot, cyan, 3);
    text(dc, 46, height - 88, L"ENTORNO LOCAL", muted, state.small);
    text(dc, 29, height - 61, L"Windows nativo", white, state.medium);
    text(dc, 29, height - 35, L"Sin nube obligatoria", muted, state.small);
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
    const int x = 270, contentWidth = (std::max)(320, width - x - 38);
    const wchar_t* page_title = state.page == 0 ? L"Resumen de red" :
        (state.page == 1 ? L"Interfaces de red" :
         (state.page == 2 ? L"Dispositivos de red local" : L"Diagnóstico de conectividad"));
    const wchar_t* page_subtitle = state.page == 0 ? L"El estado de tu conexión, de un vistazo." :
        (state.page == 1 ? L"Adaptadores físicos y virtuales detectados por Windows." :
         (state.page == 2 ? L"Dispositivos registrados en la caché de vecinos de Windows." :
          L"Pruebas ICMP por adaptador: gateway local y alcance IPv4 externo."));
    text(dc, x, 22, page_title, white, state.heading);
    text(dc, x, 59, page_subtitle, muted, state.regular);
    std::vector<aevqor::network::ThroughputSample> samples;
    bool hasSample = false, failed = false;
    std::wstring error;
    {
        std::lock_guard lock(state.mutex);
        samples = state.samples; hasSample = state.has_sample;
        failed = state.monitoring_error; error = state.error;
    }
    const bool hasOperationalSample = std::any_of(samples.begin(), samples.end(),
        [](const auto& item) { return item.interface.operational; });
    const wchar_t* monitoring_label = failed ? L"ERROR DE MONITOREO" :
        (!hasSample ? L"INICIANDO MOTOR" :
         (hasOperationalSample ? L"MONITOREO ACTIVO" : L"SIN INTERFACES ACTIVAS"));
    const COLORREF monitoring_color = failed ? RGB(225, 166, 133) :
        (hasOperationalSample ? green : muted);
    RECT live_chip{width - 224, 25, width - 34, 57};
    fill(dc, live_chip, failed ? RGB(54, 34, 31) :
         (hasOperationalSample ? RGB(19, 43, 39) : panel2), 8);
    RECT live_dot{width - 208, 37, width - 200, 45};
    fill(dc, live_dot, monitoring_color, 4);
    text(dc, width - 191, 27, monitoring_label, monitoring_color, state.small);
    line_rect(dc, x, 91, width - 34, 91, border);

    if (state.page == 0) {
        std::vector<aevqor::network::InterfaceSnapshot> interfaces;
        {
            std::lock_guard lock(state.mutex);
            interfaces = state.interfaces;
        }
        double down = 0.0, up = 0.0;
        for (const auto& sample : samples) {
            down += sample.download_megabits_per_second();
            up += sample.upload_megabits_per_second();
        }
        const auto active = std::count_if(interfaces.begin(), interfaces.end(),
            [](const auto& item) { return item.operational; });
        const int gap = 18;
        const int rightW = (std::clamp)(contentWidth / 3, 220, 310);
        const int leftW = contentWidth - rightW - gap;
        const int top = 116;
        // Main connection panel: hierarchy is built around the real active interface.
        RECT hero{x, top, x + leftW, top + 226};
        fill(dc, hero, panel, 12);
        HPEN heroPen = CreatePen(PS_SOLID, 1, border);
        auto oldHeroPen = SelectObject(dc, heroPen);
        auto oldHeroBrush = SelectObject(dc, GetStockObject(NULL_BRUSH));
        RoundRect(dc, hero.left, hero.top, hero.right, hero.bottom, 12, 12);
        SelectObject(dc, oldHeroBrush); SelectObject(dc, oldHeroPen); DeleteObject(heroPen);
        text(dc, x + 24, top + 18, L"ESTADO DE LA CONEXIÓN", muted, state.small);
        RECT live{hero.right - 158, top + 17, hero.right - 22, top + 45};
        fill(dc, live, failed ? RGB(54, 34, 31) :
             (active > 0 ? RGB(22, 48, 43) : RGB(35, 41, 50)), 6);
        RECT dot{x + leftW - 140, top + 27, x + leftW - 132, top + 35};
        fill(dc, dot, failed ? RGB(225, 166, 133) : (active > 0 ? green : muted), 4);
        text(dc, hero.right - 128, top + 15, failed ? L"CON ALERTAS" :
             (active > 0 ? L"INTERFAZ ACTIVA" : L"SIN CONEXIÓN"),
             failed ? RGB(225, 166, 133) : (active > 0 ? green : muted), state.small);
        const auto activeInterface = std::find_if(interfaces.begin(), interfaces.end(),
            [](const auto& item) { return item.operational; });
        const auto primarySample = std::find_if(samples.begin(), samples.end(),
            [](const auto& item) { return item.interface.operational; });
        if (activeInterface != interfaces.end()) {
            text(dc, x + 24, top + 62, widen(activeInterface->description), white, state.heading);
            text(dc, x + 24, top + 108, widen(activeInterface->connection_type) +
                 L"   /   " + widen(activeInterface->ipv4), muted, state.regular);
            const int metricSplit = hero.left + leftW / 2;
            text(dc, x + 24, top + 145, L"DESCARGA", muted, state.small);
            text(dc, x + 24, top + 164,
                 primarySample != samples.end()
                    ? std::to_wstring(down).substr(0, 6) + L" Mbps" : L"— Mbps",
                 cyan, state.heading);
            text(dc, metricSplit, top + 145, L"SUBIDA", muted, state.small);
            text(dc, metricSplit, top + 164,
                 primarySample != samples.end()
                    ? std::to_wstring(up).substr(0, 6) + L" Mbps" : L"— Mbps",
                 blue, state.heading);
        } else {
            text(dc, x + 24, top + 72, hasSample ? L"Sin interfaz operativa" :
                 L"Buscando interfaces", white, state.heading);
            text(dc, x + 24, top + 124, failed ? error :
                 L"El panel se actualizará cuando Windows detecte una interfaz activa.",
                 muted, state.regular);
        }
        line_rect(dc, x + 24, top + 205, hero.right - 24, top + 205, line);
        text(dc, x + 24, top + 207, L"MEDICIÓN LOCAL  ·  CONTADORES REALES DE WINDOWS",
             muted, state.small);

        // Compact operational summary at the right.
        const int rx = hero.right + gap;
        RECT status{rx, top, rx + rightW, top + 106};
        fill(dc, status, panel, 12);
        text(dc, rx + 20, top + 15, L"ADAPTADORES ACTIVOS", muted, state.small);
        text(dc, rx + 20, top + 42, std::to_wstring(active), white, state.heading);
        text(dc, rx + 82, top + 53, L"de " + std::to_wstring(interfaces.size()) + L" detectados",
             muted, state.regular);
        line_rect(dc, rx + 20, top + 82, rx + rightW - 20, top + 82, line);
        text(dc, rx + 20, top + 83, L"Inventario de Windows", muted, state.small);

        RECT monitor{rx, top + 120, rx + rightW, top + 226};
        fill(dc, monitor, panel, 12);
        text(dc, rx + 20, top + 135, L"MONITOREO", muted, state.small);
        const wchar_t* monitor_status = failed ? L"Error de monitoreo" :
            (!hasSample ? L"Inicializando motor" :
             (hasOperationalSample ? L"Interfaz disponible" : L"Sin interfaces activas"));
        const COLORREF monitor_status_color = failed ? RGB(225,166,133) :
            (hasOperationalSample ? green : muted);
        text(dc, rx + 20, top + 161, monitor_status, monitor_status_color, state.medium);
        text(dc, rx + 20, top + 192, hasOperationalSample
             ? L"Actualización cada segundo" : L"Esperando una interfaz operativa", muted, state.small);

        const int chartTop = top + 246;
        draw_chart(dc, {x, chartTop, x + contentWidth, height - 30});
    } else if (state.page == 1) {
        std::vector<aevqor::network::InterfaceSnapshot> interfaces;
        {
            std::lock_guard lock(state.mutex);
            interfaces = state.interfaces;
        }
        RECT box{x, 112, x + contentWidth, height - 30};
        fill(dc, box, surface, 10);
        HPEN box_edge = CreatePen(PS_SOLID, 1, border);
        auto old_box_edge = SelectObject(dc, box_edge);
        auto old_box_brush = SelectObject(dc, GetStockObject(NULL_BRUSH));
        RoundRect(dc, box.left, box.top, box.right, box.bottom, 10, 10);
        SelectObject(dc, old_box_brush);
        SelectObject(dc, old_box_edge);
        DeleteObject(box_edge);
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
        text(dc, x + 22, 132, L"ADAPTADOR · RESULTADOS DE CONECTIVIDAD", muted, state.small);
        line_rect(dc, x + 20, 168, x + contentWidth - 20, 168, line);
        auto probe_text = [](const aevqor::network::ProbeResult& probe) {
            using aevqor::network::ProbeStatus;
            if (probe.status == ProbeStatus::unavailable) return std::wstring(L"No disponible");
            if (probe.status == ProbeStatus::error)
                return std::wstring(L"Error del sistema ") + std::to_wstring(probe.system_error);
            if (probe.status == ProbeStatus::no_response)
                return std::wstring(L"Sin respuesta ICMP · ") +
                    std::to_wstring(probe.packets_sent) + L" solicitudes";
            return std::to_wstring(probe.average_latency_ms).substr(0, 5) +
                L" ms promedio · " +
                std::to_wstring(probe.packet_loss_percent).substr(0, 4) + L"% pérdida";
        };
        int row = 0;
        const int listTop = 176, listBottom = height - 92;
        const int visibleRows = (std::max)(1, (listBottom - listTop) / 112);
        const int maxOffset = (std::max)(0, static_cast<int>(diagnostics.size()) - visibleRows);
        const int offset = (std::clamp)(state.scroll_offset, 0, maxOffset);
        IntersectClipRect(dc, x + 12, listTop, x + contentWidth - 12, listBottom);
        for (const auto& item : diagnostics) {
            const int y = 184 + (row - offset) * 112;
            text(dc, x + 22, y + 1, widen(item.interface_name), white, state.medium);
            text(dc, x + 22, y + 27, widen(item.local_ipv4) + L"  ·  Índice " +
                 std::to_wstring(item.interface_index), muted, state.small);
            const auto gateway_color =
                item.gateway.status == aevqor::network::ProbeStatus::success ? green : muted;
            const auto internet_color =
                item.internet.status == aevqor::network::ProbeStatus::success ? cyan : muted;
            text(dc, x + 22, y + 52, L"Gateway  " + probe_text(item.gateway),
                 gateway_color, state.regular);
            text(dc, x + 22, y + 77, L"IPv4 externo · 1.1.1.1  " + probe_text(item.internet),
                 internet_color, state.regular);
            line_rect(dc, x + 20, y + 100, x + contentWidth - 20, y + 100, line);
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
        if (x < 236 && y >= 177 && y < 401) {
            state.page = (y - 177) / 56;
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
        if (cursor.x >= 240 && state.page != 0) {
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
    state.heading = CreateFontW(-29, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
        DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    state.small = CreateFontW(-12, 0, 0, 0, FW_MEDIUM, FALSE, FALSE, FALSE,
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
