#include "model.hpp"

namespace aevqor::ui {

void update_history(History& history, const std::vector<network::LanDeviceSnapshot>& devices,
                    Clock::time_point now) {
    constexpr std::size_t limit = 256;
    for (auto& entry : history) entry.in_current_cache = false;
    for (const auto& device : devices) {
        const auto found = std::find_if(history.begin(), history.end(), [&](const auto& entry) {
            return entry.device.interface_index == device.interface_index &&
                   entry.device.mac_address == device.mac_address;
        });
        if (found != history.end()) {
            if (!found->in_current_cache) ++found->observations;
            found->last_seen = now;
            found->device = device;
            found->in_current_cache = true;
        } else if (history.size() < limit) {
            history.push_back({device, now, now, 1, true});
        } else {
            auto oldest = std::find_if(history.rbegin(), history.rend(),
                [](const auto& entry) { return !entry.in_current_cache; });
            if (oldest != history.rend()) *oldest = {device, now, now, 1, true};
        }
    }
    std::stable_sort(history.begin(), history.end(), [](const auto& a, const auto& b) {
        if (a.in_current_cache != b.in_current_cache) return a.in_current_cache;
        return a.last_seen > b.last_seen;
    });
}

void Snapshot::append(const std::vector<network::ThroughputSample>& samples, Clock::time_point now) {
    Reading reading{now};
    for (const auto& sample : samples) {
        reading.down += sample.download_megabits_per_second();
        reading.up += sample.upload_megabits_per_second();
        reading.valid = true;
    }
    traffic.push_back(reading);
    if (traffic.size() > 48) traffic.pop_front();
}

int Snapshot::size(int page) const {
    if (page == 1 && adapters) return static_cast<int>(adapters->size());
    if (page == 2 && history) return static_cast<int>(history->size());
    if (page == 3 && diagnostics) return static_cast<int>(diagnostics->size());
    return 0;
}

} // namespace aevqor::ui
