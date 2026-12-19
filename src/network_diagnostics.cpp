#include "aevqor/network_diagnostics.hpp"

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <iphlpapi.h>
#include <ipexport.h>
#include <icmpapi.h>

#include <algorithm>
#include <array>
#include <memory>
#include <numeric>
#include <vector>

namespace aevqor::network {
namespace {

struct IcmpHandleDeleter {
    void operator()(HANDLE handle) const noexcept {
        if (handle && handle != INVALID_HANDLE_VALUE) IcmpCloseHandle(handle);
    }
};

bool parse_ipv4(const std::string& value, IPAddr& address) {
    IN_ADDR parsed{};
    if (InetPtonA(AF_INET, value.c_str(), &parsed) != 1) return false;
    address = parsed.S_un.S_addr;
    return true;
}

ProbeResult unavailable_result(const std::string& target) {
    ProbeResult result;
    result.target = target;
    result.status = ProbeStatus::unavailable;
    return result;
}

} // namespace

ProbeResult NetworkDiagnostics::probe_ipv4(
    const std::string& source_ipv4,
    const std::string& destination_ipv4,
    std::uint32_t packet_count,
    std::uint32_t timeout_ms,
    std::stop_token stop) const {
    ProbeResult result;
    result.target = destination_ipv4;
    if (stop.stop_requested()) {
        result.status = ProbeStatus::cancelled;
        return result;
    }
    if (packet_count == 0 || packet_count > 10 || timeout_ms == 0 || timeout_ms > 3000) {
        result.status = ProbeStatus::error;
        result.system_error = ERROR_INVALID_PARAMETER;
        return result;
    }

    IPAddr source{}, destination{};
    if (!parse_ipv4(source_ipv4, source) || !parse_ipv4(destination_ipv4, destination)) {
        result.status = ProbeStatus::unavailable;
        result.system_error = ERROR_INVALID_ADDRESS;
        return result;
    }

    std::unique_ptr<void, IcmpHandleDeleter> handle(IcmpCreateFile());
    if (!handle || handle.get() == INVALID_HANDLE_VALUE) {
        result.status = ProbeStatus::error;
        result.system_error = GetLastError();
        return result;
    }

    std::array<unsigned char, 32> payload{
        0x41,0x45,0x56,0x51,0x4F,0x52,0x2D,0x4E,
        0x45,0x54,0x57,0x4F,0x52,0x4B,0x2D,0x50,
        0x52,0x4F,0x42,0x45,0x2D,0x31,0x2E,0x30,
        0x00,0x01,0x02,0x03,0x04,0x05,0x06,0x07
    };
    std::vector<double> latencies;
    latencies.reserve(packet_count);
    // Reserve the additional eight bytes required for an ICMP error message.
    alignas(ICMP_ECHO_REPLY) std::array<unsigned char, sizeof(ICMP_ECHO_REPLY) + 32 + 8> reply_buffer{};

    for (std::uint32_t i = 0; i < packet_count; ++i) {
        if (stop.stop_requested()) {
            result.status = ProbeStatus::cancelled;
            return result;
        }
        const DWORD replies = IcmpSendEcho2Ex(
            handle.get(), nullptr, nullptr, nullptr, source, destination,
            payload.data(),
            static_cast<WORD>(payload.size()), nullptr,
            reply_buffer.data(), static_cast<DWORD>(reply_buffer.size()), timeout_ms);

        if (replies > 0) {
            ++result.packets_sent;
            const auto* reply = reinterpret_cast<const ICMP_ECHO_REPLY*>(reply_buffer.data());
            if (reply->Status == IP_SUCCESS) {
                ++result.packets_received;
                latencies.push_back(static_cast<double>(reply->RoundTripTime));
            } else if (reply->Status != IP_REQ_TIMED_OUT) {
                result.system_error = reply->Status;
            }
        } else {
            const DWORD error = GetLastError();
            if (error != IP_REQ_TIMED_OUT) {
                result.system_error = error;
                result.status = ProbeStatus::error;
                break;
            }
            ++result.packets_sent;
        }
    }

    if (result.packets_sent == 0) return result;
    result.packet_loss_percent = 100.0 *
        static_cast<double>(result.packets_sent - result.packets_received) /
        static_cast<double>(result.packets_sent);

    if (latencies.empty()) {
        result.status = result.system_error == 0 || result.system_error == IP_REQ_TIMED_OUT
            ? ProbeStatus::no_response : ProbeStatus::error;
        return result;
    }

    result.status = result.system_error ? ProbeStatus::error : ProbeStatus::success;
    result.minimum_latency_ms = *std::min_element(latencies.begin(), latencies.end());
    result.maximum_latency_ms = *std::max_element(latencies.begin(), latencies.end());
    result.average_latency_ms =
        std::accumulate(latencies.begin(), latencies.end(), 0.0) /
        static_cast<double>(latencies.size());
    return result;
}

std::vector<InterfaceDiagnostics> NetworkDiagnostics::diagnose_interfaces(
    const std::vector<InterfaceSnapshot>& interfaces,
    std::uint32_t packet_count,
    std::uint32_t timeout_ms,
    std::size_t maximum_interfaces,
    std::stop_token stop) const {
    std::vector<InterfaceDiagnostics> results;
    results.reserve((std::min)(interfaces.size(), maximum_interfaces));

    for (const auto& adapter : interfaces) {
        if (stop.stop_requested()) return {};
        if (results.size() >= maximum_interfaces) break;
        if (!adapter.operational || adapter.ipv4.empty()) continue;

        InterfaceDiagnostics item;
        item.interface_index = adapter.index;
        item.interface_name = adapter.description;
        item.local_ipv4 = adapter.ipv4;
        if (adapter.gateway_ipv4.empty()) {
            item.gateway = unavailable_result("Puerta de enlace no configurada");
        } else {
            item.gateway = probe_ipv4(adapter.ipv4, adapter.gateway_ipv4,
                                       packet_count, timeout_ms, stop);
        }
        // Comprueba alcance IPv4 enrutable; no equivale a verificar navegación web.
        item.internet = probe_ipv4(adapter.ipv4, "1.1.1.1",
                                   packet_count, timeout_ms, stop);
        if (stop.stop_requested()) return {};
        results.push_back(std::move(item));
    }
    return results;
}

} // namespace aevqor::network
