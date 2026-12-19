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
    std::signal(SIGINT, handle_interrupt);

    aevqor::network::MonitorSession session;
    std::cout << "AEVQOR Network Center 0.1 - Live Network Monitor\n"
              << "Sampling every second. Press Ctrl+C to stop.\n\n";

    try {
        session.start(std::chrono::seconds{1},
            [](const std::vector<aevqor::network::ThroughputSample>& samples) {
                if (samples.empty()) {
                    std::cout << "No active network interfaces available for throughput sampling.\n";
                    return;
                }

                for (const auto& sample : samples) {
                    const auto& nic = sample.interface;
                    std::cout << nic.description << " [" << nic.name << "]\n"
                              << "  IPv4: " << (nic.ipv4.empty() ? "N/A" : nic.ipv4) << "\n"
                              << "  IPv6: " << (nic.ipv6.empty() ? "N/A" : nic.ipv6) << "\n"
                              << std::fixed << std::setprecision(3)
                              << "  Download: " << sample.download_megabits_per_second() << " Mbps\n"
                              << "  Upload:   " << sample.upload_megabits_per_second() << " Mbps\n\n";
                }
            },
            [](std::exception_ptr error) {
                try {
                    if (error) std::rethrow_exception(error);
                } catch (const std::exception& exception) {
                    std::cerr << "Monitoring session failed: " << exception.what() << '\n';
                } catch (...) {
                    std::cerr << "Monitoring session failed with an unknown error.\n";
                }
            });

        while (keep_running && session.running()) {
            std::this_thread::sleep_for(std::chrono::milliseconds{100});
        }
        session.stop();
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "Network monitor error: " << error.what() << '\n';
        return 1;
    }
}
