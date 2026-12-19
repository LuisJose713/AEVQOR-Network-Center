#include "probe_summary.hpp"

#include <array>
#include <cmath>
#include <iostream>

using namespace aevqor::network;

int main() {
    ProbeResult none;
    detail::summarize(none, {});
    if (none.status != ProbeStatus::unavailable || none.packet_loss_percent != 0) return 1;

    ProbeResult timeout;
    timeout.packets_sent = 2;
    detail::summarize(timeout, {});
    if (timeout.status != ProbeStatus::no_response || timeout.packet_loss_percent != 100) return 1;

    ProbeResult mixed;
    mixed.packets_sent = 4;
    const std::array<double, 3> rtts{12, 0, 24};
    detail::summarize(mixed, rtts);
    if (mixed.status != ProbeStatus::success || mixed.packets_received != 3 ||
        mixed.packet_loss_percent != 25 || mixed.minimum_latency_ms != 0 ||
        mixed.average_latency_ms != 12 || mixed.maximum_latency_ms != 24) return 1;

    ProbeResult error;
    error.system_error = 87;
    detail::summarize(error, {});
    if (error.status != ProbeStatus::error || error.packet_loss_percent != 0) return 1;
    error.packets_sent = 3;
    detail::summarize(error, rtts);
    if (error.status != ProbeStatus::error || error.system_error != 87 ||
        error.packets_received != 3 || error.packet_loss_percent != 0) return 1;

    ProbeResult cancelled;
    cancelled.status = ProbeStatus::cancelled;
    cancelled.packets_sent = 3;
    detail::summarize(cancelled, rtts);
    if (cancelled.status != ProbeStatus::cancelled || cancelled.packets_received != 3) return 1;
    std::cout << "ICMP results retain latency, timeout, cancellation and API errors\n";
}
