#include "aevqor/network_monitor.hpp"

#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <netioapi.h>

#include <chrono>
#include <condition_variable>
#include <algorithm>
#include <cstdlib>
#include <memory>
#include <stdexcept>
#include <thread>
#include <unordered_map>
#include <utility>

namespace aevqor::network {
namespace {

struct AdapterAddressesDeleter {
    void operator()(IP_ADAPTER_ADDRESSES* value) const noexcept {
        std::free(value);
    }
};

std::string utf8(const wchar_t* value) {
    if (!value || *value == L'\0') return {};
    const int required = WideCharToMultiByte(CP_UTF8, 0, value, -1, nullptr, 0, nullptr, nullptr);
    if (required <= 1) return {};
    std::string result(static_cast<std::size_t>(required), '\0');
    if (WideCharToMultiByte(CP_UTF8, 0, value, -1, result.data(), required, nullptr, nullptr) == 0) {
        return {};
    }
    result.resize(static_cast<std::size_t>(required - 1));
    return result;
}

std::string address_to_string(const SOCKADDR* address) {
    if (!address) return {};
    wchar_t buffer[INET6_ADDRSTRLEN]{};
    PCWSTR converted = nullptr;

    if (address->sa_family == AF_INET) {
        const auto* ipv4 = reinterpret_cast<const SOCKADDR_IN*>(address);
        converted = InetNtopW(AF_INET, const_cast<IN_ADDR*>(&ipv4->sin_addr), buffer, INET6_ADDRSTRLEN);
    } else if (address->sa_family == AF_INET6) {
        const auto* ipv6 = reinterpret_cast<const SOCKADDR_IN6*>(address);
        converted = InetNtopW(AF_INET6, const_cast<IN6_ADDR*>(&ipv6->sin6_addr), buffer, INET6_ADDRSTRLEN);
    }
    return converted ? utf8(buffer) : std::string{};
}

std::string connection_type(ULONG type) {
    switch (type) {
    case IF_TYPE_ETHERNET_CSMACD: return "Ethernet";
    case IF_TYPE_IEEE80211: return "Wi-Fi";
    case IF_TYPE_WWANPP:
    case IF_TYPE_WWANPP2: return "Red móvil";
    case IF_TYPE_TUNNEL: return "Túnel";
    case IF_TYPE_PPP: return "PPP";
    case IF_TYPE_IEEE1394: return "FireWire";
    default: return "Otro adaptador";
    }
}

struct IfTableDeleter {
    void operator()(MIB_IF_TABLE2* value) const noexcept {
        if (value) FreeMibTable(value);
    }
};

std::unordered_map<std::uint32_t, MIB_IF_ROW2> read_counters() {
    std::unordered_map<std::uint32_t, MIB_IF_ROW2> result;
    PMIB_IF_TABLE2 raw_table = nullptr;
    const DWORD status = GetIfTable2(&raw_table);
    if (status != NO_ERROR || !raw_table) {
        throw std::runtime_error("Falló GetIfTable2. Código de error de Windows: " + std::to_string(status));
    }
    std::unique_ptr<MIB_IF_TABLE2, IfTableDeleter> table(raw_table);

    for (ULONG i = 0; i < table->NumEntries; ++i) {
        const auto& row = table->Table[i];
        result.emplace(row.InterfaceIndex, row);
    }
    return result;
}

} // namespace

double ThroughputSample::download_megabits_per_second() const noexcept {
    return download_bytes_per_second * 8.0 / 1'000'000.0;
}

double ThroughputSample::upload_megabits_per_second() const noexcept {
    return upload_bytes_per_second * 8.0 / 1'000'000.0;
}

std::vector<InterfaceSnapshot> NetworkMonitor::enumerate_interfaces() const {
    ULONG buffer_size = 16 * 1024;
    std::unique_ptr<IP_ADAPTER_ADDRESSES, AdapterAddressesDeleter> adapters;
    ULONG status = ERROR_BUFFER_OVERFLOW;

    for (int attempt = 0; attempt < 3 && status == ERROR_BUFFER_OVERFLOW; ++attempt) {
        auto* buffer = static_cast<IP_ADAPTER_ADDRESSES*>(std::malloc(buffer_size));
        if (!buffer) throw std::bad_alloc{};
        status = GetAdaptersAddresses(AF_UNSPEC, GAA_FLAG_INCLUDE_PREFIX, nullptr, buffer, &buffer_size);
        if (status == NO_ERROR) adapters.reset(buffer);
        else std::free(buffer);
    }

    if (status != NO_ERROR || !adapters) {
        throw std::runtime_error("Falló GetAdaptersAddresses. Código de error de Windows: " + std::to_string(status));
    }

    const auto counters = read_counters();
    std::vector<InterfaceSnapshot> result;

    for (auto* adapter = adapters.get(); adapter; adapter = adapter->Next) {
        if (adapter->IfType == IF_TYPE_SOFTWARE_LOOPBACK) continue;

        InterfaceSnapshot item;
        item.index = adapter->IfIndex != 0 ? adapter->IfIndex : adapter->Ipv6IfIndex;
        item.name = adapter->AdapterName ? adapter->AdapterName : "";
        item.description = utf8(adapter->Description);
        item.connection_type = connection_type(adapter->IfType);
        item.operational = adapter->OperStatus == IfOperStatusUp;

        for (auto* address = adapter->FirstUnicastAddress; address; address = address->Next) {
            if (!address->Address.lpSockaddr) continue;
            const auto family = address->Address.lpSockaddr->sa_family;
            const auto formatted = address_to_string(address->Address.lpSockaddr);
            if (family == AF_INET && item.ipv4.empty()) item.ipv4 = formatted;
            if (family == AF_INET6 && item.ipv6.empty()) item.ipv6 = formatted;
        }

        for (auto* gateway = adapter->FirstGatewayAddress; gateway; gateway = gateway->Next) {
            if (!gateway->Address.lpSockaddr ||
                gateway->Address.lpSockaddr->sa_family != AF_INET) continue;
            item.gateway_ipv4 = address_to_string(gateway->Address.lpSockaddr);
            if (!item.gateway_ipv4.empty()) break;
        }

        for (auto* dns = adapter->FirstDnsServerAddress; dns; dns = dns->Next) {
            if (!dns->Address.lpSockaddr) continue;
            const auto server = address_to_string(dns->Address.lpSockaddr);
            if (!server.empty() &&
                std::find(item.dns_servers.begin(), item.dns_servers.end(), server) ==
                    item.dns_servers.end()) {
                item.dns_servers.push_back(server);
            }
        }

        if (const auto it = counters.find(item.index); it != counters.end()) {
            item.received_bytes = it->second.InOctets;
            item.sent_bytes = it->second.OutOctets;
            item.link_speed_megabits_per_second =
                static_cast<double>(it->second.TransmitLinkSpeed) / 1'000'000.0;
        }
        result.push_back(std::move(item));
    }
    return result;
}


std::vector<LanDeviceSnapshot> NetworkMonitor::enumerate_lan_devices() const {
    PMIB_IPNET_TABLE2 table = nullptr;
    const DWORD status = GetIpNetTable2(AF_INET, &table);
    if (status != NO_ERROR || !table) {
        throw std::runtime_error("Falló GetIpNetTable2. Código de error de Windows: " + std::to_string(status));
    }

    struct TableGuard {
        PMIB_IPNET_TABLE2 value;
        ~TableGuard() { if (value) FreeMibTable(value); }
    } guard{table};

    std::vector<LanDeviceSnapshot> devices;
    devices.reserve(table->NumEntries);

    for (ULONG i = 0; i < table->NumEntries; ++i) {
        const auto& row = table->Table[i];
        if (row.Address.si_family != AF_INET) continue;
        if (row.State == NlnsUnreachable || row.State == NlnsIncomplete) continue;
        if (row.PhysicalAddressLength == 0) continue;

        const auto* socket_address = reinterpret_cast<const SOCKADDR*>(&row.Address);
        const std::string ipv4 = address_to_string(socket_address);
        if (ipv4.empty() || ipv4 == "0.0.0.0") continue;

        LanDeviceSnapshot device;
        device.interface_index = row.InterfaceIndex;
        device.ipv4 = ipv4;
        device.is_router = row.IsRouter != FALSE;

        static constexpr char hex[] = "0123456789ABCDEF";
        for (ULONG byte = 0; byte < row.PhysicalAddressLength; ++byte) {
            if (byte != 0) device.mac_address += ':';
            const auto value = row.PhysicalAddress[byte];
            device.mac_address += hex[(value >> 4) & 0x0F];
            device.mac_address += hex[value & 0x0F];
        }

        switch (row.State) {
        case NlnsReachable: device.state = "Alcanzable"; break;
        case NlnsStale: device.state = "Desactualizado"; break;
        case NlnsDelay: device.state = "En espera"; break;
        case NlnsProbe: device.state = "En comprobación"; break;
        case NlnsPermanent: device.state = "Permanente"; break;
        default: device.state = "Desconocido"; break;
        }
        devices.push_back(std::move(device));
    }

    std::sort(devices.begin(), devices.end(),
        [](const LanDeviceSnapshot& left, const LanDeviceSnapshot& right) {
            return left.ipv4 < right.ipv4;
        });
    return devices;
}

std::vector<ThroughputSample> NetworkMonitor::sample(
    std::chrono::milliseconds interval, std::stop_token stop_token) const {
    if (interval <= std::chrono::milliseconds::zero()) {
        throw std::invalid_argument("El intervalo de muestreo debe ser mayor que cero.");
    }

    if (stop_token.stop_requested()) return {};

    const auto started = std::chrono::steady_clock::now();
    const auto before = enumerate_interfaces();
    if (stop_token.stop_requested()) return {};

    // A stop request interrupts the sampling interval instead of forcing the
    // owner to wait for the full interval during shutdown.
    std::mutex wait_mutex;
    std::condition_variable_any wait_condition;
    std::unique_lock wait_lock(wait_mutex);
    wait_condition.wait_until(wait_lock, stop_token, started + interval,
        [] { return false; });
    if (stop_token.stop_requested()) return {};

    const auto after = enumerate_interfaces();
    const double seconds = std::chrono::duration<double>(
        std::chrono::steady_clock::now() - started).count();

    std::unordered_map<std::uint32_t, InterfaceSnapshot> previous;
    for (const auto& item : before) previous.emplace(item.index, item);

    std::vector<ThroughputSample> samples;
    for (const auto& current : after) {
        const auto it = previous.find(current.index);
        if (it == previous.end() || !current.operational || !it->second.operational) continue;

        // Counter reset or wrap: report zero rather than a false traffic spike.
        const auto rx = current.received_bytes >= it->second.received_bytes
            ? current.received_bytes - it->second.received_bytes : 0;
        const auto tx = current.sent_bytes >= it->second.sent_bytes
            ? current.sent_bytes - it->second.sent_bytes : 0;

        samples.push_back({current, static_cast<double>(rx) / seconds, static_cast<double>(tx) / seconds});
    }
    return samples;
}

MonitorSession::~MonitorSession() {
    stop();
}

void MonitorSession::start(std::chrono::milliseconds interval,
                           SampleCallback on_sample,
                           ErrorCallback on_error) {
    if (interval <= std::chrono::milliseconds::zero()) {
        throw std::invalid_argument("El intervalo de muestreo debe ser mayor que cero.");
    }
    if (!on_sample) {
        throw std::invalid_argument("Se requiere una función de retorno para las muestras.");
    }

    std::lock_guard lock(mutex_);
    if (worker_.joinable() || running_.load()) {
        throw std::logic_error("La sesión de monitoreo ya está en ejecución; detenla antes de iniciarla de nuevo.");
    }

    running_.store(true);
    worker_ = std::jthread([this, interval, callback = std::move(on_sample),
                            error_callback = std::move(on_error)](std::stop_token token) mutable {
        try {
            while (!token.stop_requested()) {
                auto samples = monitor_.sample(interval, token);
                if (token.stop_requested()) break;
                callback(samples);
            }
        } catch (...) {
            if (error_callback) {
                try { error_callback(std::current_exception()); }
                catch (...) { /* Never allow client callback exceptions to escape the worker. */ }
            }
        }
        running_.store(false);
    });
}

void MonitorSession::stop() {
    std::jthread worker;
    {
        std::lock_guard lock(mutex_);
        if (!worker_.joinable()) {
            running_.store(false);
            return;
        }
        worker_.request_stop();
        // A callback may request shutdown from the worker itself. Leave the
        // jthread owned by the session in that case; a later external stop()
        // or the destructor will join it safely.
        if (worker_.get_id() == std::this_thread::get_id()) return;
        worker = std::move(worker_);
    }
    if (worker.joinable()) worker.join();
}

bool MonitorSession::running() const noexcept {
    return running_.load();
}

} // namespace aevqor::network
