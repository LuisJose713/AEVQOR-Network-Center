#include "aevqor/network_monitor.hpp"

#include <cmath>
#include <iostream>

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
    return 0;
}
