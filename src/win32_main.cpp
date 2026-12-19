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
    constexpr int sideWidth = 216;
    RECT side{0, 0, sideWidth, height};
    fill(dc, side, RGB(13, 18, 26), 0);
    line_rect(dc, sideWidth - 1, 0, sideWidth - 1, height, border);

    // Marca geométrica propia: tres trazos que representan nodos y enlaces.
    HPEN markPen = CreatePen(PS_SOLID, 3, cyan);
    auto oldPen = SelectObject(dc, markPen);
    MoveToEx(dc, 27, 38, nullptr); LineTo(dc, 42, 25); LineTo(dc, 57, 38);
    MoveToEx(dc, 27, 38, nullptr); LineTo(dc, 42, 51); LineTo(dc, 57, 38);
    SelectObject(dc, oldPen); DeleteObject(markPen);
    text(dc, 70, 22, L"AEVQOR", white, state.heading);
    text(dc, 71, 54, L"NETWORK CENTER", muted, state.small);
    text(dc, 24, 112, L"ESPACIO DE TRABAJO", muted, state.small);
    line_rect(dc, 24, 138, 190, 138, line);
    text(dc, 24, 158, L"RED Y CONECTIVIDAD", muted, state.small);

    const wchar_t* labels[] = {L"Resumen", L"Interfaces", L"Red local", L"Diagnóstico"};
    const wchar_t* codes[] = {L"01", L"02", L"03", L"04"};
    for (int i = 0; i < 4; ++i) {
        const int y = 187 + i * 56;
        if (state.page == i) {
            RECT active{12, y - 4, 204, y + 42};
            fill(dc, active, RGB(29, 43, 58), 5);
            RECT marker{12, y + 5, 15, y + 31};
            fill(dc, marker, cyan, 1);
        }
        text(dc, 27, y, codes[i], state.page == i ? cyan : RGB(105, 119, 136), state.small);
        text(dc, 66, y, labels[i], state.page == i ? white : muted, state.medium);
    }

    line_rect(dc, 24, height - 92, 190, height - 92, line);
    RECT statusDot{26, height - 68, 34, height - 60};
    fill(dc, statusDot, green, 4);
    text(dc, 46, height - 76, L"EJECUCIÓN LOCAL", muted, state.small);
    text(dc, 24, height - 48, L"Motor nativo de Windows", white, state.small);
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

    constexpr int sideWidth = 216;
    const int x = 250;
    const int right = width - 34;
    const int contentWidth = (std::max)(300, right - x);
    draw_sidebar(dc, height);

    std::vector<aevqor::network::ThroughputSample> samples;
    std::vector<aevqor::network::InterfaceSnapshot> interfaces;
    std::vector<LanHistoryEntry> history;
    std::vector<aevqor::network::InterfaceDiagnostics> diagnostics;
    bool hasSample = false, failed = false, diagReady = false, diagFailed = false;
    std::wstring error;
    {
        std::lock_guard lock(state.mutex);
        samples = state.samples; interfaces = state.interfaces;
        history = state.lan_history; diagnostics = state.diagnostics;
        hasSample = state.has_sample; failed = state.monitoring_error; error = state.error;
        diagReady = state.diagnostics_ready; diagFailed = state.diagnostics_error;
    }
    const auto activeCount = std::count_if(interfaces.begin(), interfaces.end(),
        [](const auto& item) { return item.operational; });
    const bool hasOperationalSample = std::any_of(samples.begin(), samples.end(),
        [](const auto& item) { return item.interface.operational; });
    const COLORREF stateColor = failed ? RGB(226, 151, 126) :
        (activeCount > 0 ? green : muted);
    const wchar_t* stateLabel = failed ? L"ERROR DEL MOTOR" :
        (!hasSample ? L"INICIALIZANDO" :
         (activeCount > 0 ? L"MONITOREO ACTIVO" : L"SIN INTERFACES ACTIVAS"));

    // Barra de contexto: navegación y estado quedan fuera del área de trabajo.
    text(dc, x, 22, L"CENTRO DE OPERACIONES", muted, state.small);
    const wchar_t* titles[] = {L"Resumen de red", L"Interfaces", L"Red local", L"Diagnóstico"};
    const wchar_t* subtitles[] = {
        L"Actividad y estado de conectividad en tiempo real.",
        L"Inventario de adaptadores y parámetros de enlace.",
        L"Dispositivos observados en la caché de vecinos de Windows.",
        L"Latencia y alcance IPv4 medidos desde cada adaptador."};
    text(dc, x, 43, titles[state.page], white, state.heading);
    text(dc, x, 80, subtitles[state.page], muted, state.regular);
    RECT chip{right - 204, 37, right, 69};
    fill(dc, chip, failed ? RGB(57, 36, 32) :
        (activeCount ? RGB(24, 47, 41) : panel2), 5);
    RECT dot{right - 188, 49, right - 180, 57};
    fill(dc, dot, stateColor, 4);
    text(dc, right - 170, 38, stateLabel, stateColor, state.small);
    line_rect(dc, x, 112, right, 112, border);

    if (state.page == 0) {
        double down = 0.0, up = 0.0;
        for (const auto& sample : samples) {
            down += sample.download_megabits_per_second();
            up += sample.upload_megabits_per_second();
        }
        const auto primary = std::find_if(interfaces.begin(), interfaces.end(),
            [](const auto& item) { return item.operational; });
        const int gap = 14;
        const int railW = (std::clamp)(contentWidth / 3, 250, 320);
        const int mainW = contentWidth - railW - gap;
        const int top = 132;

        // Franja de métricas: lectura inmediata, sin cuatro tarjetas repetidas.
        const int stripH = 92;
        const int cellW = contentWidth / 4;
        const wchar_t* metricNames[] = {L"DESCARGA", L"SUBIDA", L"ADAPTADORES", L"DISPOSITIVOS LAN"};
        const std::wstring metricValues[] = {
            hasOperationalSample ? std::to_wstring(down).substr(0, 6) + L" Mbps" : L"— Mbps",
            hasOperationalSample ? std::to_wstring(up).substr(0, 6) + L" Mbps" : L"— Mbps",
            std::to_wstring(activeCount) + L" / " + std::to_wstring(interfaces.size()),
            std::to_wstring(std::count_if(history.begin(), history.end(),
                [](const LanHistoryEntry& e) { return e.in_current_cache; }))};
        const COLORREF metricColors[] = {cyan, blue, green, violet};
        for (int i = 0; i < 4; ++i) {
            const int cx = x + i * cellW;
            text(dc, cx + 16, top + 8, metricNames[i], muted, state.small);
            text(dc, cx + 16, top + 34, metricValues[i], white, state.medium);
            RECT accent{cx + 16, top + 72, cx + 58, top + 75};
            fill(dc, accent, metricColors[i], 1);
            if (i != 3) line_rect(dc, cx + cellW - 1, top + 8, cx + cellW - 1, top + 78, border);
        }
        line_rect(dc, x, top + stripH, right, top + stripH, border);

        // Gráfica como superficie dominante del espacio de trabajo.
        const int graphTop = top + stripH + 18;
        RECT graph{x, graphTop, x + mainW, height - 34};
        fill(dc, graph, panel, 7);
        text(dc, graph.left + 20, graph.top + 15, L"TRÁFICO DE RED", white, state.medium);
        text(dc, graph.left + 20, graph.top + 43, L"Mbps  /  48 muestras recientes", muted, state.small);
        RECT legendDown{graph.right - 188, graph.top + 25, graph.right - 178, graph.top + 35};
        RECT legendUp{graph.right - 92, graph.top + 25, graph.right - 82, graph.top + 35};
        fill(dc, legendDown, cyan, 2); fill(dc, legendUp, blue, 2);
        text(dc, graph.right - 172, graph.top + 14, L"Descarga", muted, state.small);
        text(dc, graph.right - 76, graph.top + 14, L"Subida", muted, state.small);
        const int plotL = graph.left + 22, plotR = graph.right - 22;
        const int plotT = graph.top + 82, plotB = graph.bottom - 35;
        for (int i = 0; i < 5; ++i) {
            const int yy = plotT + (plotB - plotT) * i / 4;
            line_rect(dc, plotL, yy, plotR, yy, i == 4 ? border : line);
        }
        std::array<double,48> d{}, u{};
        std::size_t cursor = 0;
        {
            std::lock_guard lock(state.mutex);
            d = state.download; u = state.upload; cursor = state.cursor;
        }
        double maxV = 5.0;
        for (double v : d) maxV = (std::max)(maxV, v);
        for (double v : u) maxV = (std::max)(maxV, v);
        maxV *= 1.15;
        auto drawSeries = [&](const std::array<double,48>& values, COLORREF color) {
            HPEN pen = CreatePen(PS_SOLID, 2, color);
            auto old = SelectObject(dc, pen);
            for (int i = 0; i < 48; ++i) {
                const int idx = (static_cast<int>(cursor) + i) % 48;
                const int xx = plotL + (plotR - plotL) * i / 47;
                const int yy = plotB - static_cast<int>((plotB - plotT) * values[idx] / maxV);
                if (i == 0) MoveToEx(dc, xx, yy, nullptr); else LineTo(dc, xx, yy);
            }
            SelectObject(dc, old); DeleteObject(pen);
        };
        drawSeries(d, cyan); drawSeries(u, blue);

        // Panel lateral de interfaz primaria y enlaces disponibles.
        RECT rail{x + mainW + gap, graphTop, right, height - 34};
        fill(dc, rail, surface, 7);
        text(dc, rail.left + 18, rail.top + 15, L"INTERFACES", white, state.medium);
        text(dc, rail.right - 68, rail.top + 15, std::to_wstring(interfaces.size()), muted, state.small);
        line_rect(dc, rail.left + 16, rail.top + 48, rail.right - 16, rail.top + 48, line);
        int row = 0;
        const int rowTop = rail.top + 62;
        const int rowHeight = 76;
        for (const auto& item : interfaces) {
            const int yy = rowTop + row * rowHeight;
            if (yy + 62 > rail.bottom - 12) break;
            const COLORREF c = item.operational ? green : muted;
            RECT indicator{rail.left + 18, yy + 7, rail.left + 22, yy + 43};
            fill(dc, indicator, c, 1);
            text(dc, rail.left + 34, yy, widen(item.description), white, state.medium);
            text(dc, rail.left + 34, yy + 26, widen(item.connection_type) +
                L"  ·  " + widen(item.ipv4), muted, state.small);
            text(dc, rail.left + 34, yy + 49,
                item.operational ? L"ENLACE OPERATIVO" : L"NO OPERATIVA", c, state.small);
            ++row;
        }
        if (interfaces.empty())
            text(dc, rail.left + 18, rowTop + 8,
                failed ? error : L"Esperando adaptadores de Windows…", muted, state.regular);
    } else if (state.page == 1) {
        RECT area{x, 132, right, height - 34};
        fill(dc, area, panel, 7);
        text(dc, x + 20, 149, L"ADAPTADOR", muted, state.small);
        text(dc, right - 300, 149, L"IPv4 / PUERTA DE ENLACE", muted, state.small);
        text(dc, right - 112, 149, L"ESTADO", muted, state.small);
        line_rect(dc, x + 18, 181, right - 18, 181, line);
        int row = 0;
        for (const auto& item : interfaces) {
            const int yy = 194 + row * 94 - state.scroll_offset * 94;
            if (yy > height - 70 || yy + 80 < 185) { ++row; continue; }
            text(dc, x + 22, yy, widen(item.description), white, state.medium);
            text(dc, x + 22, yy + 26, widen(item.name) + L"  ·  " +
                widen(item.connection_type), muted, state.small);
            text(dc, x + 22, yy + 49, L"DNS  " +
                (item.dns_servers.empty() ? std::wstring(L"No informado") : widen(item.dns_servers.front())),
                muted, state.small);
            text(dc, right - 300, yy + 4, widen(item.ipv4), white, state.regular);
            text(dc, right - 300, yy + 31, L"Gateway  " + widen(item.gateway_ipv4), muted, state.small);
            text(dc, right - 112, yy + 4, item.operational ? L"ACTIVA" : L"INACTIVA",
                item.operational ? green : muted, state.small);
            line_rect(dc, x + 18, yy + 78, right - 18, yy + 78, line);
            ++row;
        }
        if (interfaces.empty()) text(dc, x + 22, 205, L"Windows no ha informado adaptadores.", muted, state.regular);
    } else if (state.page == 2) {
        std::sort(history.begin(), history.end(), [](const auto& a, const auto& b) {
            return a.last_seen > b.last_seen;
        });
        RECT area{x, 132, right, height - 34};
        fill(dc, area, panel, 7);
        text(dc, x + 20, 149, L"DIRECCIÓN IPv4", muted, state.small);
        text(dc, x + 260, 149, L"DIRECCIÓN MAC", muted, state.small);
        text(dc, right - 210, 149, L"OBSERVACIÓN", muted, state.small);
        line_rect(dc, x + 18, 181, right - 18, 181, line);
        int row = 0;
        for (const auto& entry : history) {
            const int yy = 194 + row * 58 - state.scroll_offset * 58;
            if (yy > height - 65 || yy + 50 < 185) { ++row; continue; }
            text(dc, x + 22, yy, widen(entry.device.ipv4), white, state.medium);
            text(dc, x + 260, yy, widen(entry.device.mac_address), muted, state.regular);
            text(dc, right - 210, yy, entry.in_current_cache ? L"EN CACHÉ" : L"HISTÓRICO",
                entry.in_current_cache ? green : muted, state.small);
            text(dc, right - 210, yy + 22, std::to_wstring(entry.observations) + L" observaciones", muted, state.small);
            line_rect(dc, x + 18, yy + 48, right - 18, yy + 48, line);
            ++row;
        }
        if (history.empty()) text(dc, x + 22, 205, L"No se han observado vecinos IPv4 en esta sesión.", muted, state.regular);
        text(dc, x + 20, height - 58, L"Descubrimiento pasivo: caché de vecinos de Windows; no es un escaneo activo completo.", muted, state.small);
    } else {
        RECT area{x, 132, right, height - 34};
        fill(dc, area, panel, 7);
        text(dc, x + 20, 149, L"INTERFAZ", muted, state.small);
        text(dc, x + 20, 192, L"PUERTA DE ENLACE", muted, state.small);
        text(dc, x + contentWidth / 2, 192, L"DESTINO IPv4 · 1.1.1.1", muted, state.small);
        line_rect(dc, x + 18, 181, right - 18, 181, line);
        auto describe = [](const aevqor::network::ProbeResult& p) {
            using aevqor::network::ProbeStatus;
            if (p.status == ProbeStatus::unavailable) return std::wstring(L"No disponible");
            if (p.status == ProbeStatus::error) return std::wstring(L"Error ") + std::to_wstring(p.system_error);
            if (p.status == ProbeStatus::no_response) return std::wstring(L"Sin respuesta ICMP");
            return std::to_wstring(p.average_latency_ms).substr(0,5) + L" ms  ·  " +
                std::to_wstring(p.packet_loss_percent).substr(0,4) + L"% pérdida";
        };
        int row = 0;
        for (const auto& item : diagnostics) {
            const int yy = 220 + row * 104 - state.scroll_offset * 104;
            if (yy > height - 70 || yy + 90 < 210) { ++row; continue; }
            text(dc, x + 22, yy, widen(item.interface_name), white, state.medium);
            text(dc, x + 22, yy + 28, widen(item.local_ipv4), muted, state.small);
            text(dc, x + 20, yy + 58, describe(item.gateway),
                item.gateway.status == aevqor::network::ProbeStatus::success ? green : muted, state.regular);
            text(dc, x + contentWidth / 2, yy + 58, describe(item.internet),
                item.internet.status == aevqor::network::ProbeStatus::success ? cyan : muted, state.regular);
            line_rect(dc, x + 18, yy + 90, right - 18, yy + 90, line);
            ++row;
        }
        if (diagnostics.empty()) text(dc, x + 22, 220,
            !diagReady ? L"Ejecutando pruebas ICMP…" :
            (diagFailed ? L"No fue posible completar el diagnóstico." : L"No hay interfaces IPv4 operativas para probar."),
            muted, state.regular);
        text(dc, x + 20, height - 58,
            L"La ausencia de respuesta ICMP no demuestra que un equipo esté desconectado.", muted, state.small);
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
                    auto results = diagnostics.diagnose_interfaces(interfaces, 2, 350, 4, token);
                    if (token.stop_requested()) break;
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
        if (x < 216 && y >= 183 && y < 407) {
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
