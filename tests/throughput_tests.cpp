#include "aevqor/network_monitor.hpp"

#include <cmath>
#include <iostream>
#include <limits>

using namespace aevqor::network;

int main() {
    InterfaceSnapshot first;
    first.name = "nic-A";
    first.index = 12;
    first.counters_available = first.operational = true;
    first.received_bytes = 1ULL << 54;
    first.sent_bytes = 100;
    auto last = first;
    last.received_bytes += 2'000'000;
    last.sent_bytes += 1'000'000;
    const auto result = calculate_throughput({first}, {last}, 2.0);
    if (result.size() != 1 ||
        std::abs(result[0].download_megabits_per_second() - 8.0) > 0.0001 ||
        std::abs(result[0].upload_megabits_per_second() - 4.0) > 0.0001) {
        std::cerr << "Falló la conversión a Mbps con contadores de 64 bits\n";
        return 1;
    }
    const auto idle = calculate_throughput({first}, {first}, 1);
    if (idle.size() != 1 || idle[0].download_bytes_per_second != 0) return 1;
    for (double invalid : {0., -1., std::numeric_limits<double>::quiet_NaN()}) {
        if (!calculate_throughput({first}, {last}, invalid).empty()) return 1;
    }
    auto gap = [&](auto change) {
        auto changed = last;
        change(changed);
        return calculate_throughput({first}, {changed}, 1).empty();
    };
    if (!gap([](auto& nic) { nic.operational = false; }) ||
        !gap([](auto& nic) { nic.counters_available = false; }) ||
        !gap([](auto& nic) { nic.name = "nic-B"; }) ||
        !gap([](auto& nic) { nic.index = 7; }) ||
        !gap([](auto& nic) { nic.received_bytes = 0; }) ||
        !gap([](auto& nic) { nic.sent_bytes = 0; })) {
        std::cerr << "Una medición inválida produjo tráfico\n";
        return 1;
    }
    return 0;
}
