#pragma once

#include "aevqor/network_monitor.hpp"

#include <cstdint>
#include <stop_token>
#include <string>
#include <vector>

namespace aevqor::network {

enum class ProbeStatus {
    success,
    no_response,
    unavailable,
    cancelled,
    error
};

struct ProbeResult {
    std::string target;
    ProbeStatus status{ProbeStatus::unavailable};
    std::uint32_t packets_sent{};
    std::uint32_t packets_received{};
    double packet_loss_percent{};
    double minimum_latency_ms{};
    double average_latency_ms{};
    double maximum_latency_ms{};
    std::uint32_t system_error{};
};

struct InterfaceDiagnostics {
    std::uint32_t interface_index{};
    std::string interface_name;
    std::string local_ipv4;
    ProbeResult gateway;
    ProbeResult internet;
};

class NetworkDiagnostics final {
public:
    // Sends bounded ICMP probes using the selected adapter's local IPv4 as source.
    // A missing ICMP response is not proof that the destination is offline.
    [[nodiscard]] ProbeResult probe_ipv4(
        const std::string& source_ipv4,
        const std::string& destination_ipv4,
        std::uint32_t packet_count = 3,
        std::uint32_t timeout_ms = 500,
        std::stop_token stop = {}) const;

    [[nodiscard]] std::vector<InterfaceDiagnostics> diagnose_interfaces(
        const std::vector<InterfaceSnapshot>& interfaces,
        std::uint32_t packet_count = 2,
        std::uint32_t timeout_ms = 350,
        std::size_t maximum_interfaces = 4,
        std::stop_token stop = {}) const;
};

} // namespace aevqor::network
