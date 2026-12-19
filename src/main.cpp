#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "aevqor/network_monitor.hpp"

#include <chrono>
#include <csignal>
#include <exception>
#include <iomanip>
#include <iostream>
#include <thread>

namespace {
volatile std::sig_atomic_t keep_running = 1;

void handle_interrupt(int) {
    keep_running = 0;
}
}

int main() {
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);
    std::signal(SIGINT, handle_interrupt);

    std::atomic_bool failed{};
    aevqor::network::MonitorSession session;
    std::cout << "AEVQOR Network Center 0.1 - Monitoreo de red en tiempo real\n"
              << "Muestreo cada segundo. Pulsa Ctrl+C para detener.\n\n";

    try {
        session.start(std::chrono::seconds{1},
            [](const std::vector<aevqor::network::ThroughputSample>& samples) {
                if (samples.empty()) {
                    std::cout << "Sin contadores válidos para este intervalo.\n";
                    return;
                }

                for (const auto& sample : samples) {
                    const auto& nic = sample.interface;
                    std::cout << nic.description << " [" << nic.name << "]\n"
                              << "  IPv4: " << (nic.ipv4.empty() ? "No disponible" : nic.ipv4) << "\n"
                              << "  IPv6: " << (nic.ipv6.empty() ? "No disponible" : nic.ipv6) << "\n"
                              << std::fixed << std::setprecision(3)
                              << "  Descarga: " << sample.download_megabits_per_second() << " Mbps\n"
                              << "  Subida:   " << sample.upload_megabits_per_second() << " Mbps\n\n";
                }
            },
            [&](std::exception_ptr error) {
                failed = true;
                try {
                    if (error) std::rethrow_exception(error);
                } catch (const std::exception& exception) {
                    std::cerr << "Falló la sesión de monitoreo: " << exception.what() << '\n';
                } catch (...) {
                    std::cerr << "La sesión de monitoreo falló por un error desconocido.\n";
                }
            });

        while (keep_running && session.running()) {
            std::this_thread::sleep_for(std::chrono::milliseconds{100});
        }
        session.stop();
        return failed ? 1 : 0;
    } catch (const std::exception& error) {
        std::cerr << "Error del monitor de red: " << error.what() << '\n';
        return 1;
    }
}
