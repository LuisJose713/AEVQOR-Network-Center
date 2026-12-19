#include "ui/model.hpp"

#include <iostream>
#include <stdexcept>

using namespace aevqor::ui;
using namespace aevqor::network;
using namespace std::chrono_literals;

void require(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

int main() {
    const auto t = Clock::time_point{};
    History history;
    LanDeviceSnapshot node;
    node.interface_index = 1;
    node.mac_address = "A";
    node.ipv4 = "192.0.2.10";
    auto other = node;
    other.interface_index = 2;
    require(update_history(history, {node, node, other}, t) == 2, "de-duplicate per adapter");
    require(history.size() == 2 && history[0].observations == 1, "one observation per reading");
    update_history(history, {}, t + 5s);
    require(!history[0].in_current_cache && history[0].last_seen == t, "absence");
    node.ipv4 = "192.0.2.11";
    update_history(history, {node}, t + 10s);
    require(history[0].device.ipv4 == node.ipv4 && history[0].observations == 2 &&
            history[0].first_seen == t && history[0].last_seen == t + 10s, "return");

    std::vector<LanDeviceSnapshot> many;
    history.clear();
    for (int i = 0; i < 256; ++i) {
        node.mac_address = std::to_string(i);
        many.push_back(node);
    }
    update_history(history, many, t);
    const auto last = history.back().device;
    other.mac_address = "new";
    update_history(history, {other, last}, t + 1s);
    require(history.size() == 256 && history[0].device.mac_address == last.mac_address &&
            history[0].first_seen == t && history[0].observations == 2, "eviction order");
    many.push_back(other);
    require(update_history(history, many, t + 2s) == 257 && history.size() == 256, "bounded history");
    Snapshot m;
    m.append({}, t);
    require(!m.traffic.front().valid, "no data");
    ThroughputSample sample;
    m.append({sample}, t + 1s);
    require(m.traffic.back().valid && m.traffic.back().down == 0, "idle");
    sample.download_bytes_per_second = 125000;
    for (int i = 2; i < 60; ++i) m.append({sample, sample}, t + std::chrono::seconds{i});
    require(m.traffic.size() == 48 && m.traffic.front().time == t + 12s &&
            m.traffic.back().down == 2, "traffic window");
    std::cout << "Bounded traffic and neighbour history passed\n";
}
