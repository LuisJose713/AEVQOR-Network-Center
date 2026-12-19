#pragma once

#include "aevqor/network_diagnostics.hpp"

#include <algorithm>
#include <chrono>
#include <deque>
#include <memory>
#include <mutex>

namespace aevqor::ui {
using Clock = std::chrono::system_clock;

struct LanHistoryEntry {
    network::LanDeviceSnapshot device;
    Clock::time_point first_seen;
    Clock::time_point last_seen;
    std::uint64_t observations{};
    bool in_current_cache{};
};

using History = std::vector<LanHistoryEntry>;
using Adapters = std::vector<network::InterfaceSnapshot>;
using Diagnostics = std::vector<network::InterfaceDiagnostics>;

std::size_t update_history(History& history, const std::vector<network::LanDeviceSnapshot>& devices,
                    Clock::time_point now);

struct Reading {
    Clock::time_point time;
    double down{}, up{};
    bool valid{};
};

struct Snapshot {
    std::shared_ptr<const Adapters> adapters;
    std::shared_ptr<const History> history;
    std::shared_ptr<const Diagnostics> diagnostics;
    std::string sample_error, inventory_error, lan_error, diagnostic_error;
    bool probing{};
    std::size_t cache_count{};
    std::deque<Reading> traffic;
    void append(const std::vector<network::ThroughputSample>& samples, Clock::time_point now);
    int size(int page) const;
};

class Workers {
public:
    using Notify = std::function<void()>;
    void start(Notify notify);
    void stop();
    ~Workers() { stop(); }
    Snapshot snapshot() {
        std::lock_guard lock(mutex_);
        return model_;
    }

private:
    std::mutex mutex_;
    Snapshot model_;
    network::MonitorSession session_;
    std::jthread inventory_, probes_;
};

} // namespace aevqor::ui
