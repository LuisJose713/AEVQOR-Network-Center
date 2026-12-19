#include "model.hpp"

#include <map>
#include <string_view>

namespace aevqor::ui {

std::size_t update_history(History& history, const std::vector<network::LanDeviceSnapshot>& devices,
                           Clock::time_point now) {
    constexpr std::size_t limit = 256;
    // Index this reading only. Keys reference the input for the duration of the call.
    using Key = std::pair<std::uint32_t, std::string_view>;
    std::map<Key, const network::LanDeviceSnapshot*> current;
    for (const auto& device : devices)
        current.try_emplace(Key{device.interface_index, device.mac_address}, &device);

    const auto cache_count = current.size();
    // Mark every retained neighbour before eviction. A new MAC arriving early
    // in the input must not erase an existing neighbour later in that reading.
    for (auto& entry : history) {
        auto match = current.find({entry.device.interface_index, entry.device.mac_address});
        entry.in_current_cache = match != current.end();
        if (!entry.in_current_cache) continue;
        entry.device = *match->second;
        entry.last_seen = now;
        ++entry.observations;
        current.erase(match);
    }
    std::stable_sort(history.begin(), history.end(), [](const auto& a, const auto& b) {
        if (a.in_current_cache != b.in_current_cache) return a.in_current_cache;
        return a.last_seen > b.last_seen;
    });
    const auto retained = static_cast<std::size_t>(std::count_if(history.begin(), history.end(),
        [](const auto& entry) { return entry.in_current_cache; }));
    const auto to_add = std::min(current.size(), limit - retained);
    history.resize(std::min(history.size(), limit - to_add));
    auto item = current.begin();
    for (std::size_t i = 0; i < to_add; ++i, ++item)
        history.push_back({*item->second, now, now, 1, true});
    std::rotate(history.begin() + retained, history.end() - to_add, history.end());
    return cache_count;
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
