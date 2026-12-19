#include "aevqor/network_monitor.hpp"

#include <chrono>
#include <exception>
#include <iomanip>
#include <iostream>

int main() {
    try {
        aevqor::network::NetworkMonitor monitor;
        std::cout << "AEVQOR Network Center 0.1 - Windows Network Engine\n";
        std::cout << "Sampling active interfaces for one second...\n\n";

        for (const auto& sample : monitor.sample(std::chrono::seconds{1})) {
            const auto& nic = sample.interface;
            std::cout << nic.description << " [" << nic.name << "]\n"
                      << "  IPv4: " << (nic.ipv4.empty() ? "N/A" : nic.ipv4) << "\n"
                      << "  IPv6: " << (nic.ipv6.empty() ? "N/A" : nic.ipv6) << "\n"
                      << std::fixed << std::setprecision(3)
                      << "  Download: " << sample.download_megabits_per_second() << " Mbps\n"
                      << "  Upload:   " << sample.upload_megabits_per_second() << " Mbps\n\n";
        }
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "Network monitor error: " << error.what() << '\n';
        return 1;
    }
}
