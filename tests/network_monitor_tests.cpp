#include "aevqor/network_monitor.hpp"
#include "aevqor/network_diagnostics.hpp"

#include <iostream>
#include <stdexcept>

int main() {
    aevqor::network::NetworkDiagnostics diagnostics;
    const auto invalid_probe = diagnostics.probe_ipv4("not-an-ip", "1.1.1.1");
    if (invalid_probe.status != aevqor::network::ProbeStatus::unavailable) {
        std::cerr << "Una dirección local inválida debe marcar la prueba como no disponible\n";
        return 1;
    }
    const auto invalid_options = diagnostics.probe_ipv4("192.168.1.2", "1.1.1.1", 0, 500);
    if (invalid_options.status != aevqor::network::ProbeStatus::error ||
        invalid_options.system_error != 87u) {
        std::cerr << "Los parámetros ICMP inválidos deben rechazarse antes de sondear\n";
        return 1;
    }

    aevqor::network::NetworkMonitor monitor;
    try {
        (void)monitor.sample(std::chrono::milliseconds{0});
        std::cerr << "Debe rechazarse un intervalo de muestreo igual a cero\n";
        return 1;
    } catch (const std::invalid_argument&) {
        // Expected: invalid intervals must fail before touching Windows APIs.
    }

    std::stop_source cancelled_sampling;
    cancelled_sampling.request_stop();
    const auto cancelled_samples = monitor.sample(
        std::chrono::milliseconds{1}, cancelled_sampling.get_token());
    if (!cancelled_samples.empty()) {
        std::cerr << "Una muestra cancelada antes de iniciar debe devolver un resultado vacío\n";
        return 1;
    }

    const auto token = cancelled_sampling.get_token();
    const auto cancelled_probe = diagnostics.probe_ipv4("127.0.0.1", "127.0.0.1", 2, 100, token);
    if (cancelled_probe.status != aevqor::network::ProbeStatus::cancelled ||
        cancelled_probe.packets_sent != 0) return 1;
    aevqor::network::InterfaceSnapshot candidate;
    candidate.operational = true;
    candidate.ipv4 = "127.0.0.1";
    if (!diagnostics.diagnose_interfaces({candidate}, 2, 100, 4, token).empty()) return 1;
    if (!diagnostics.diagnose_interfaces({candidate}, 2, 100, 0).empty()) return 1;

    aevqor::network::MonitorSession session;
    try {
        session.start(std::chrono::milliseconds{0}, [](const auto&) {});
        std::cerr << "Debe rechazarse un intervalo de sesión igual a cero\n";
        return 1;
    } catch (const std::invalid_argument&) {
        // Expected.
    }

    try {
        session.start(std::chrono::seconds{1}, {});
        std::cerr << "Debe rechazarse la ausencia de la función de retorno\n";
        return 1;
    } catch (const std::invalid_argument&) {
        // Expected.
    }

    if (session.running()) {
        std::cerr << "La sesión debe permanecer detenida tras rechazar los inicios\n";
        return 1;
    }
    return 0;
}
