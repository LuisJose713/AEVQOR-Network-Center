#include "aevqor/network_monitor.hpp"

#include <future>
#include <iostream>
#include <stdexcept>

using namespace aevqor::network;
using namespace std::chrono_literals;

namespace {
std::atomic_int enumerations{};
std::atomic_bool fail_read{};

void require(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}
} // namespace

// Only this test executable substitutes the Windows enumeration boundary.
// The session, cancellation, timing and counter arithmetic are production code.
std::vector<InterfaceSnapshot> NetworkMonitor::enumerate_interfaces() const {
    ++enumerations;
    if (fail_read) throw std::runtime_error("test enumeration");
    return {};
}

int main() {
    MonitorSession session;
    std::atomic_int samples{};
    std::promise<void> self_stop;
    session.start(2ms, [&](const auto&) {
        if (++samples == 4) {
            session.stop();
            self_stop.set_value();
        }
    });
    require(self_stop.get_future().wait_for(2s) == std::future_status::ready, "self stop");
    session.stop();
    require(!session.running() && samples == 4 && enumerations == 5, "snapshot reuse");

    fail_read = true;
    std::promise<bool> failure;
    session.start(1ms, [](const auto&) {}, [&](std::exception_ptr error) {
        failure.set_value(error != nullptr);
        throw std::runtime_error("test callback");
    });
    require(failure.get_future().get(), "error callback");
    session.stop();
    fail_read = false;

    std::promise<void> entered, resume;
    auto released = resume.get_future();
    session.start(1ms, [&](const auto&) {
        entered.set_value();
        released.wait();
        session.stop();
    });
    entered.get_future().wait();
    auto first = std::async(std::launch::async, [&] { session.stop(); });
    auto second = std::async(std::launch::async, [&] { session.stop(); });
    const bool waiting = first.wait_for(30ms) == std::future_status::timeout &&
                         second.wait_for(30ms) == std::future_status::timeout;
    bool rejected = false;
    try { session.start(1s, [](const auto&) {}); }
    catch (const std::logic_error&) { rejected = true; }
    resume.set_value();
    first.get();
    second.get();
    require(waiting && rejected && !session.running(), "concurrent stop/restart");

    for (int i = 0; i < 25; ++i) {
        session.start(30s, [&](const auto&) { ++samples; });
        session.stop();
    }
    int before = enumerations.load();
    {
        MonitorSession scoped;
        scoped.start(30s, [&](const auto&) { ++samples; });
        while (enumerations == before) std::this_thread::sleep_for(1ms);
    }
    require(samples == 4, "callback after cancellation");
    std::cout << "Session shutdown, concurrent stops, restart and error handling passed\n";
}
