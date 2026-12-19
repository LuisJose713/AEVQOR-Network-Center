#pragma once

#include "aevqor/network_diagnostics.hpp"

#include <algorithm>
#include <numeric>
#include <span>

namespace aevqor::network::detail {

// Only completed sends belong in the loss denominator. A local API failure
// keeps its error code even when an earlier echo in the same round succeeded.
inline void summarize(ProbeResult& result, std::span<const double> round_trips) {
    result.packets_received = static_cast<std::uint32_t>(round_trips.size());
    if (result.packets_sent) {
        result.packet_loss_percent = 100.0 *
            (result.packets_sent - result.packets_received) / result.packets_sent;
    }
    if (!round_trips.empty()) {
        const auto [low, high] = std::minmax_element(round_trips.begin(), round_trips.end());
        result.minimum_latency_ms = *low;
        result.maximum_latency_ms = *high;
        result.average_latency_ms =
            std::accumulate(round_trips.begin(), round_trips.end(), 0.0) / result.packets_received;
    }
    if (result.status == ProbeStatus::cancelled) return;
    if (result.system_error || result.status == ProbeStatus::error) result.status = ProbeStatus::error;
    else if (result.packets_received) result.status = ProbeStatus::success;
    else if (result.packets_sent) result.status = ProbeStatus::no_response;
    else result.status = ProbeStatus::unavailable;
}

} // namespace aevqor::network::detail
