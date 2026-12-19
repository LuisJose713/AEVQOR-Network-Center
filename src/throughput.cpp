#include "aevqor/network_monitor.hpp"

#include <cmath>
#include <unordered_map>

namespace aevqor::network {

double ThroughputSample::download_megabits_per_second() const noexcept {
    return download_bytes_per_second * 8.0 / 1'000'000.0;
}

double ThroughputSample::upload_megabits_per_second() const noexcept {
    return upload_bytes_per_second * 8.0 / 1'000'000.0;
}

std::vector<ThroughputSample> calculate_throughput(
    const std::vector<InterfaceSnapshot>& before,
    const std::vector<InterfaceSnapshot>& after,
    double seconds) {
    if (!std::isfinite(seconds) || seconds <= 0) return {};
    std::unordered_map<std::uint32_t, const InterfaceSnapshot*> previous;
    for (const auto& item : before) previous.emplace(item.index, &item);

    std::vector<ThroughputSample> samples;
    for (const auto& current : after) {
        const auto it = previous.find(current.index);
        if (it == previous.end() || !current.operational || !it->second->operational) continue;

        const auto& prior = *it->second;
        // A recycled index, missing counter or reset is a gap, not a measurement.
        if (current.name != prior.name || !prior.counters_available || !current.counters_available ||
            current.received_bytes < prior.received_bytes || current.sent_bytes < prior.sent_bytes) continue;
        const auto rx = current.received_bytes - prior.received_bytes;
        const auto tx = current.sent_bytes - prior.sent_bytes;

        samples.push_back({current, static_cast<double>(rx) / seconds, static_cast<double>(tx) / seconds});
    }
    return samples;
}

} // namespace aevqor::network
