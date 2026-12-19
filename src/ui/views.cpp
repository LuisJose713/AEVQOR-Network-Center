#include "canvas.hpp"

#include <cmath>
#include <ctime>
#include <cwchar>

namespace aevqor::ui {
namespace {
using namespace network;
using std::to_wstring;
using std::wstring;

constexpr const wchar_t* names[]{L"Resumen", L"Interfaces", L"Red local", L"Diagnóstico"};

wstring wide(const std::string& text) {
    const int size = MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, nullptr, 0);
    if (size <= 1) return L"—";
    wstring result(size, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, result.data(), size);
    result.pop_back();
    return result;
}

wstring number(double value, int precision = 1) {
    wchar_t buf[64]{};
    std::swprintf(buf, 64, L"%.*f", precision, value);
    wstring result(buf);
    std::replace(result.begin(), result.end(), L'.', L',');
    return result;
}

wstring stamp(Clock::time_point value, bool date = false) {
    const auto t = Clock::to_time_t(value);
    std::tm time{};
    if (localtime_s(&time, &t)) return L"—";
    wchar_t result[32]{};
    std::wcsftime(result, 32, date ? L"%d/%m %H:%M:%S" : L"%H:%M:%S", &time);
    return result;
}

wstring alias(const InterfaceSnapshot& nic) {
    return wide(nic.friendly_name.empty() ? nic.description : nic.friendly_name);
}

wstring speed(const InterfaceSnapshot& nic) {
    double rate = nic.link_speed_megabits_per_second;
    if (rate <= 0) return L"Sin dato de enlace";
    return rate >= 1000 ? number(rate / 1000, 2) + L" Gbps" : number(rate) + L" Mbps";
}

wstring kind(const InterfaceSnapshot& nic) {
    if (nic.kind == AdapterKind::hardware) return L"Físico";
    if (nic.kind == AdapterKind::virtual_adapter) return L"Virtual";
    return L"Sin clasificar";
}

void icon(Canvas& c, int x, int y, int page, Color color) {
    auto stroke = [&](int a, int b, int d, int e) { c.line(x+a, y+b, x+d, y+e, color, true); };
    auto node = [&](int a, int b) { c.fill({x+a-2, y+b-2, 5, 5}, color); };
    switch (page) {
    case 0:
        for (int i : {0, 10}) for (int j : {0, 10}) c.fill({x+i, y+j, 7, 7}, color);
        break;
    case 1:
        for (int i : {1, 11}) {
            c.fill({x, y+i, 18, 6}, color);
            c.fill({x+3, y+i+2, 4, 2}, panel);
        }
        break;
    case 2:
        stroke(9, 2, 9, 9); stroke(2, 9, 16, 9); stroke(2, 9, 2, 16); stroke(16, 9, 16, 16);
        node(9, 2); node(2, 16); node(16, 16);
        break;
    case 3:
        stroke(0, 9, 5, 9); stroke(5, 9, 8, 1); stroke(8, 1, 12, 17);
        stroke(12, 17, 15, 9); stroke(15, 9, 20, 9);
        break;
    }
}

void navigation(Canvas& c, const Layout& l, int page, int hover) {
    c.fill({0, 0, l.side, l.height}, panel);
    c.fill({l.side-1, 0, 1, l.height}, rule);
    int x = l.compact ? 36 : 22;
    c.line(x, 50, x+15, 23, aqua, true);
    c.line(x+15, 23, x+30, 50, aqua, true);
    c.line(x+5, 42, x+24, 42, aqua, true);
    c.fill({x+12, 21, 6, 6}, aqua);
    if (!l.compact) {
        c.label({64, 14, 132, 30}, L"AEVQOR", ink, strong);
        c.label({64, 39, 132, 19}, L"Network Center", dim, caption);
        c.fill({20, 83, l.side-40, 1}, rule);
    }
    for (int i = 0; i < 4; ++i) {
        const auto b = l.nav(i);
        if (i == page || i == hover) c.fill(b, i == page ? RGB(27, 54, 64) : raised);
        if (i == page) c.fill({b.x, b.y+5, 3, b.h-10}, aqua);
        const Color color = i == page ? aqua : dim;
        icon(c, l.compact ? b.x+33 : b.x+16, b.y+13, i, color);
        if (l.compact) c.label({b.x, b.y+34, b.w, 22}, names[i], color, caption, DT_CENTER);
        else c.label({b.x+48, b.y, b.w-52, b.h}, names[i], i == page ? ink : dim, strong);
    }
    if (!l.compact && l.height >= 540) {
        c.fill({20, l.height-92, l.side-40, 1}, rule);
        c.label({24, l.height-80, l.side-42, 25}, L"Equipo local", ink, strong);
        c.label({24, l.height-53, l.side-42, 22}, L"Muestreo cada 1 s", dim, caption);
    }
}

void graph(Canvas& c, Box b, const Snapshot& m) {
    c.fill(b, panel);
    const bool short_view = b.h < 290;
    const int h = short_view ? 57 : 96;
    const bool valid = !m.traffic.empty() && m.traffic.back().valid && m.sample_error.empty();
    for (int i = 0; i < 2; ++i) {
        int x = b.x + 20 + (b.w/2-6)*i;
        Color color = i ? gold : aqua;
        c.fill({x, b.y + (short_view ? 13 : 25), 18, 3}, color);
        c.label({x+26, b.y+(short_view ? 2 : 14), b.w/2-48, 24},
                i ? L"Subida  ·  Mbps" : L"Descarga  ·  Mbps", dim, regular);
        wstring value = L"—";
        if (valid) {
            double rate = i ? m.traffic.back().up : m.traffic.back().down;
            value = number(rate, rate < 1 ? 3 : 2);
        }
        c.label({x, b.y+(short_view ? 22 : 38), b.w/2-30, short_view ? 34 : 48},
                value, valid ? color : dim, short_view ? title : figure);
    }
    const int left = b.x + 75, right = b.right()-24, top = b.y+h+7, bottom = b.bottom()-37;
    if (bottom <= top) return;
    double peak = 0;
    int count = 0;
    for (const auto& r : m.traffic) if (r.valid) {
        peak = std::max({peak, r.down, r.up});
        ++count;
    }
    const int ticks = short_view ? 2 : 4;
    const double raw = std::max(peak * 1.08, 0.004) / ticks;
    const double power = std::pow(10., std::floor(std::log10(raw)));
    const double step = std::ceil(raw / power) * power;
    for (int i = 0; i <= ticks; ++i) {
        int y = bottom - (bottom-top)*i/ticks;
        c.line(left, y, right, y, rule);
        c.label({b.x+3, y-11, 62, 22}, number(step*i, step < 0.01 ? 3 : step < 0.1 ? 2 : step < 1 ? 1 : 0),
                dim, caption, DT_RIGHT);
    }
    for (int i = 0; i <= 6; ++i) {
        int x = left+(right-left)*i/6;
        c.line(x, top, x, bottom, rule);
    }
    if (!count) {
        c.label({left, top, right-left, bottom-top},
            !m.sample_error.empty() ? L"Muestreo interrumpido" :
            m.traffic.empty() ? L"Esperando la primera medición…" : L"Sin muestras válidas",
            dim, regular, DT_CENTER);
        return;
    }
    const int length = static_cast<int>(m.traffic.size());
    auto position = [&](int index) { return right - (right-left)*(length-1-index)/47; };
    for (int i = 0; i < 2; ++i) {
        int prev_x{}, prev_y{};
        bool connect = false;
        const Color color = i ? gold : aqua;
        for (int j = 0; j < length; ++j) {
            const auto& r = m.traffic[j];
            if (!r.valid) { connect = false; continue; }
            const int x = position(j);
            const int y = bottom - static_cast<int>(std::round((bottom-top)*(i ? r.up : r.down)/(ticks*step)));
            if (connect) c.line(prev_x, prev_y, x, y, color, true);
            if (!connect || j == length-1) c.fill({x-2, y-2, 5, 5}, color);
            prev_x = x;
            prev_y = y;
            connect = true;
        }
    }
    for (int j = length-1; j >= 0; j -= 12) {
        const int x = std::clamp(position(j)-36, left-36, b.right()-76);
        c.label({x, bottom+8, 72, 25}, stamp(m.traffic[j].time), dim, caption, DT_CENTER);
    }
}

void summary(Canvas& c, const Layout& l, const Snapshot& m, int active, bool hover) {
    graph(c, l.graph, m);
    auto b = l.detail;
    c.fill(b, hover ? raised : panel);
    int x = b.x+16, y = b.y+10, w = b.w-32;
    const wstring links = !m.adapters ? L"—" : to_wstring(active) + L" / " + to_wstring(m.size(1));
    const wstring seen = !m.history || !m.lan_error.empty() ? L"—" :
        to_wstring(std::count_if(m.history->begin(), m.history->end(),
                                [](const auto& e) { return e.in_current_cache; }));
    int split = l.stacked ? w/2 : w;
    c.label({x, y, split-6, 22}, L"Interfaces activas   " + links, ink, strong);
    c.label({x, y+24, split-6, 24}, L"Vecinos en caché   " + seen, m.lan_error.empty() ? dim : bad);
    if (l.stacked) {
        c.fill({x+split-12, y, 1, b.h-20}, rule);
        x += split;
        w -= split;
    } else {
        y += 63;
        c.fill({x, y-4, w, 1}, rule);
        y += 10;
    }
    c.label({x, y, w, 20}, L"INTERFAZ DESTACADA", aqua, caption);
    if (!active) {
        c.label({x, y+25, w, 24}, m.adapters ? L"Sin interfaces activas" : L"Sin datos de interfaz", dim);
        return;
    }
    const auto& nic = m.adapters->front();
    c.label({x, y+21, w, 24}, alias(nic), ink, strong);
    c.label({x, y+46, w, 22}, wide(nic.connection_type) + L"  ·  " + wide(nic.ipv4), dim);
    if (l.stacked) {
        if (b.h >= 108) c.label({x, y+70, w, 22}, speed(nic), dim);
        return;
    }
    c.label({x, y+72, w, 22}, L"Enlace   " + speed(nic), dim);
    c.label({x, y+98, w, 22}, L"Gateway   " + wide(nic.gateway_ipv4), dim);
    y += 140;
    for (const auto& item : *m.adapters) {
        if (&item == &nic) continue;
        if (y+64 > b.bottom()-40) break;
        c.fill({x, y, w, 1}, rule);
        c.label({x, y+7, w, 24}, alias(item), ink, strong);
        c.label({x, y+31, w, 23}, (item.operational ? L"Activa  ·  " : L"Inactiva  ·  ") +
                wide(item.connection_type), item.operational ? good : dim, caption);
        y += 64;
    }
    c.label({x, b.bottom()-37, w, 26}, L"Ver todas las interfaces", aqua);
}

void adapter_row(Canvas& c, Box b, const InterfaceSnapshot& nic, bool compact) {
    const int x = b.x+16, y = b.y+8, w = b.w-32;
    int split = compact ? w/2 : w*42/100;
    c.label({x, y, split-8, 25}, alias(nic), ink, strong);
    c.label({x, y+25, split-8, 23}, wide(nic.description), dim, caption);
    c.label({x, y+49, split-8, 22}, wide(nic.connection_type) + L"  ·  " + kind(nic), dim);
    int a = x+split, end = compact ? b.right()-16 : x+w*73/100;
    c.label({a, y, end-a-6, 25}, L"IPv4    " + wide(nic.ipv4), ink, numeric);
    c.label({a, y+25, end-a-6, 23}, L"Gateway    " + wide(nic.gateway_ipv4), dim);
    c.label({a, y+49, end-a-6, 22}, speed(nic), dim);
    int sx = compact ? x : end;
    int sy = compact ? y+74 : y;
    int sw = compact ? split : x+w-end;
    c.label({sx, sy, sw, 25}, nic.operational ? L"Operativa" : L"No operativa",
            nic.operational ? good : dim, strong);
    c.label({compact ? a : sx, compact ? sy : sy+25, sw, 24},
            nic.media == MediaState::connected ? L"Medio conectado" :
            nic.media == MediaState::disconnected ? L"Medio desconectado" : L"Medio sin informar", dim);
    wstring dns;
    for (const auto& item : nic.dns_servers) {
        if (!dns.empty()) dns += L"   ·   ";
        dns += wide(item);
    }
    c.label({x, b.bottom()-32, w, 23}, L"DNS    " + (dns.empty() ? wstring(L"Sin informar") : dns), dim, numeric);
}

void neighbor_row(Canvas& c, Box b, const LanHistoryEntry& e, bool compact, bool stale) {
    const int x = b.x+16, y = b.y+8, w = b.w-32;
    const int step = compact ? w/3 : w/4;
    c.label({x, y, step-8, 24}, wide(e.device.ipv4), ink, numeric);
    c.label({x, y+25, step-8, 22}, (e.device.is_router ? L"Router  ·  " : L"Interfaz  ") +
            to_wstring(e.device.interface_index), dim, caption);
    c.label({x+step, y, step-6, 24}, wide(e.device.mac_address), ink, numeric);
    c.label({x+step, y+25, step-6, 22}, wide(e.device.state), dim, caption);
    const int last = x+w-step;
    c.label({last, y, step, 24}, stale ? L"Sin actualizar" : e.in_current_cache ? L"En caché" : L"Histórico",
            stale ? gold : e.in_current_cache ? aqua : dim, strong);
    c.label({last, y+25, step, 22}, to_wstring(e.observations) + L" observaciones", dim, caption);
    c.label({compact ? x : x+step*2, compact ? y+54 : y, compact ? w/2 : step-4, 23},
            L"Inicio   " + stamp(e.first_seen, true), dim, caption);
    c.label({compact ? x+w/2 : x+step*2, compact ? y+54 : y+25, compact ? w/2 : step-4, 23},
            L"Última   " + stamp(e.last_seen, true), dim, caption);
}

void probe(Canvas& c, Box b, const ProbeResult& p, bool gateway) {
    wstring state = L"No disponible";
    Color color = dim;
    switch (p.status) {
    case ProbeStatus::success:
        state = L"Media " + number(p.average_latency_ms) + L" ms";
        color = p.packets_received < p.packets_sent ? gold : good;
        break;
    case ProbeStatus::no_response: state = L"Sin respuesta ICMP"; color = gold; break;
    case ProbeStatus::error: state = L"Error de sistema"; color = bad; break;
    case ProbeStatus::cancelled: state = L"Cancelada"; break;
    case ProbeStatus::unavailable: break;
    }
    if (p.system_error) state += L"  " + to_wstring(p.system_error);
    c.label({b.x, b.y, b.w, 22}, (gateway ? L"Gateway    " : L"Externo    ") +
            (p.status == ProbeStatus::unavailable ? wstring(L"—") : wide(p.target)), dim);
    c.label({b.x, b.y+22, b.w, 24}, state, color, strong);
    if (p.packets_sent) {
        c.label({b.x, b.y+46, b.w, 21}, to_wstring(p.packets_received) + L"/" +
            to_wstring(p.packets_sent) + L" respuestas   ·   " +
            number(p.packet_loss_percent, 0) + L" % de pérdida", dim, caption);
    }
    if (p.packets_received) c.label({b.x, b.y+67, b.w, 21},
        L"Mín. " + number(p.minimum_latency_ms, 0) + L" ms    Máx. " +
        number(p.maximum_latency_ms, 0) + L" ms", dim, caption);
}

void listing(Canvas& c, const Layout& l, const Snapshot& m, int page, int first) {
    const auto b = l.body;
    const int count = m.size(page);
    const int last = std::min(first+l.visible(page), count);
    c.fill(b, panel);
    c.fill({b.x,b.y,b.w,42}, raised);
    const wchar_t* header = page == 1 ? L"Adaptadores de Windows" : page == 2 ? L"Vecinos IPv4 observados" :
                            m.probing ? L"ICMP en ejecución" : L"Última ronda ICMP";
    c.label({b.x+16,b.y,b.w-180,42}, header, ink, strong);
    if (count) c.label({b.right()-164,b.y,148,42}, to_wstring(first+1)+L" – "+to_wstring(last)+
                    L" de "+to_wstring(count), dim, regular, DT_RIGHT);
    if (!count) {
        wstring empty = L"Esperando datos…";
        if (page == 1 && m.adapters) empty = L"Windows no informa adaptadores";
        if (page == 2 && m.history) empty = L"Sin vecinos IPv4 observados";
        if (page == 3) empty = m.probing ? L"Ejecutando pruebas ICMP…" : L"Sin interfaces IPv4 operativas";
        if ((page == 1 && !m.inventory_error.empty()) || (page == 2 && !m.lan_error.empty()) ||
            (page == 3 && !m.diagnostic_error.empty())) empty = L"No se pudo completar la consulta";
        c.label(l.rows, empty, dim, regular, DT_CENTER);
        return;
    }
    int h = l.row_height(page);
    for (int i = first; i < last; ++i) {
        Box r{b.x, l.rows.y + (i-first)*h, b.w, h};
        if (page == 1) adapter_row(c, r, m.adapters->at(i), l.narrow);
        if (page == 2) neighbor_row(c, r, m.history->at(i), l.narrow, !m.lan_error.empty());
        if (page == 3) {
            const auto& d = m.diagnostics->at(i);
            c.label({r.x+16,r.y+5,r.w-210,31}, wide(d.interface_name), ink, strong);
            c.label({r.right()-190,r.y+5,174,31}, wide(d.local_ipv4), dim, numeric, DT_RIGHT);
            probe(c, {r.x+16,r.y+37,r.w/2-24,90}, d.gateway, true);
            probe(c, {r.x+r.w/2+8,r.y+37,r.w/2-24,90}, d.internet, false);
        }
        c.fill({r.x+16,r.bottom()-1,r.w-32,1}, rule);
    }
    if (last-first < count) {
        int y = l.rows.y + first*l.rows.h/count;
        c.fill({b.right()-4,y,3,std::max(5,(last-first)*l.rows.h/count)}, aqua);
    }
}
} // namespace

void render(Canvas& c, const Layout& l, const Snapshot& m, int page, int scroll, int hover) {
    navigation(c, l, page, hover);
    int active = m.adapters ? static_cast<int>(std::count_if(m.adapters->begin(), m.adapters->end(),
        [](const auto& item) { return item.operational; })) : 0;
    const bool failed = !m.sample_error.empty() || !m.inventory_error.empty();
    const bool ready = m.adapters && !m.traffic.empty();
    const bool measured = ready && m.traffic.back().valid;
    const wchar_t* status = failed ? L"Error de monitoreo" : !ready ? L"Inicializando" :
        !active ? L"Sin interfaces activas" : !measured ? L"Sin medición" : L"Monitoreo activo";
    const Color color = failed ? bad : active && measured ? good : dim;
    const int y = (l.top-70)/2;
    c.label({l.left,y,l.space-210,38}, page ? names[page] : L"Resumen de red", ink, title);
    c.label({l.left+l.space-205,y,205,38}, status, color, strong, DT_RIGHT);
    const wchar_t* context[]{L"Tráfico agregado de interfaces  ·  Últimas 48 muestras",
        L"Estado operativo, configuración IP y velocidad nominal",
        L"Detección pasiva  ·  Caché de vecinos de Windows",
        L"Pruebas IPv4 desde cada adaptador  ·  Hasta cuatro interfaces"};
    c.label({l.left,y+38,l.space,26}, context[page], dim);
    if (page == 0) summary(c,l,m,active,hover == 4);
    else listing(c,l,m,page,scroll);
    const wchar_t* notes[]{L"Las interfaces virtuales pueden contabilizar el mismo tráfico que las físicas.",
        L"El estado operativo del adaptador no confirma acceso a Internet.",
        L"La ausencia en caché no implica desconexión. Historial de hasta 256 vecinos.",
        L"La falta de respuesta ICMP no demuestra que se haya perdido el acceso a Internet."};
    std::string error = page == 2 ? m.lan_error : page == 3 ? m.diagnostic_error : m.inventory_error;
    if (error.empty()) error = m.sample_error;
    if (!page && error.empty()) error = m.lan_error;
    c.label({l.left,l.body.bottom(),l.space,42}, error.empty() ? notes[page] : wide(error),
            error.empty() ? dim : bad, caption);
}

} // namespace aevqor::ui
