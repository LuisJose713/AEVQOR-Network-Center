#include "aevqor/network_monitor.hpp"

#include <cmath>
#include <iostream>
#include <stdexcept>

int main() {
    aevqor::network::ThroughputSample sample{};
    sample.download_bytes_per_second = 1'000'000.0;
    sample.upload_bytes_per_second = 500'000.0;

    if (std::abs(sample.download_megabits_per_second() - 8.0) > 0.0001) {
        std::cerr << "Download Mbps conversion failed\n";
        return 1;
    }
    if (std::abs(sample.upload_megabits_per_second() - 4.0) > 0.0001) {
        std::cerr << "Upload Mbps conversion failed\n";
        return 1;
    }

    aevqor::network::NetworkMonitor monitor;
    try {
        (void)monitor.sample(std::chrono::milliseconds{0});
        std::cerr << "Zero sampling interval should be rejected\n";
        return 1;
    } catch (const std::invalid_argument&) {
        // Expected: invalid intervals must fail before touching Windows APIs.
    }

    aevqor::network::MonitorSession session;
    try {
        session.start(std::chrono::milliseconds{0}, [](const auto&) {});
        std::cerr << "Zero session interval should be rejected\n";
        return 1;
    } catch (const std::invalid_argument&) {
        // Expected.
    }

    try {
        session.start(std::chrono::seconds{1}, {});
        std::cerr << "Missing callback should be rejected\n";
        return 1;
    } catch (const std::invalid_argument&) {
        // Expected.
    }

    if (session.running()) {
        std::cerr << "Session must remain stopped after rejected starts\n";
        return 1;
    }
    return 0;
}
