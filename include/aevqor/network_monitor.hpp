#pragma once

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <exception>
#include <functional>
#include <mutex>
#include <string>
#include <stop_token>
#include <thread>
#include <vector>

namespace aevqor::network {

enum class AdapterKind { unknown, hardware, virtual_adapter };
enum class MediaState { unknown, connected, disconnected };

struct InterfaceSnapshot {
    std::uint32_t index{};
    std::string name;
    std::string description;
    std::string ipv4;
    std::string ipv6;
    std::string gateway_ipv4;
    std::vector<std::string> dns_servers;
    std::string connection_type;
    double link_speed_megabits_per_second{};
    bool operational{};
    std::uint64_t received_bytes{};
    std::uint64_t sent_bytes{};
    AdapterKind kind{AdapterKind::unknown};
    MediaState media{MediaState::unknown};
    bool counters_available{};
    std::string friendly_name;
};

struct LanDeviceSnapshot {
    std::uint32_t interface_index{};
    std::string ipv4;
    std::string mac_address;
    std::string state;
    bool is_router{};
};

struct ThroughputSample {
    InterfaceSnapshot interface;
    double download_bytes_per_second{};
    double upload_bytes_per_second{};

    [[nodiscard]] double download_megabits_per_second() const noexcept;
    [[nodiscard]] double upload_megabits_per_second() const noexcept;
};

// Only matched adapters with valid, monotonic counters yield a sample.
[[nodiscard]] std::vector<ThroughputSample> calculate_throughput(
    const std::vector<InterfaceSnapshot>& before,
    const std::vector<InterfaceSnapshot>& after,
    double elapsed_seconds);

class NetworkMonitor final {
public:
    [[nodiscard]] std::vector<InterfaceSnapshot> enumerate_interfaces() const;
    // Returns IPv4 neighbors currently known to the Windows neighbor cache.
    // This is passive discovery, not an exhaustive active LAN scan.
    [[nodiscard]] std::vector<LanDeviceSnapshot> enumerate_lan_devices() const;
    [[nodiscard]] std::vector<ThroughputSample> sample(
        std::chrono::milliseconds interval = std::chrono::seconds{1},
        std::stop_token stop_token = {}) const;
};

// Runs sampling on a dedicated worker thread. Callbacks execute on that worker;
// GUI clients must dispatch UI updates to their UI thread.
class MonitorSession final {
public:
    using SampleCallback = std::function<void(const std::vector<ThroughputSample>&)>;
    using ErrorCallback = std::function<void(std::exception_ptr)>;

    MonitorSession() = default;
    ~MonitorSession();

    MonitorSession(const MonitorSession&) = delete;
    MonitorSession& operator=(const MonitorSession&) = delete;

    void start(std::chrono::milliseconds interval,
               SampleCallback on_sample,
               ErrorCallback on_error = {});
    void stop();
    [[nodiscard]] bool running() const noexcept;

private:
    NetworkMonitor monitor_;
    std::atomic_bool running_{false};
    std::mutex mutex_;
    std::condition_variable joined_;
    std::thread::id joining_{};
    std::jthread worker_;
};

} // namespace aevqor::network
