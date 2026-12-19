#include "model.hpp"

#include <condition_variable>
#include <utility>

namespace aevqor::ui {
namespace {
using namespace std::chrono_literals;
std::string failure() {
    try { throw; }
    catch (const std::exception& error) { return error.what(); }
    catch (...) { return "Error desconocido de Windows"; }
}

void pause_until_next(std::stop_token token, std::chrono::seconds interval) {
    std::condition_variable_any condition;
    std::mutex mutex;
    std::unique_lock lock(mutex);
    condition.wait_for(lock, token, interval, [] { return false; });
}
} // namespace

void Workers::start(Notify notify) {
    inventory_ = std::jthread([this, notify](std::stop_token token) {
        network::NetworkMonitor monitor;
        History history;
        while (!token.stop_requested()) {
            try {
                auto adapters = std::make_shared<Adapters>(monitor.enumerate_interfaces());
                std::stable_sort(adapters->begin(), adapters->end(), [](const auto& a, const auto& b) {
                    if (a.operational != b.operational) return a.operational;
                    return !a.gateway_ipv4.empty() && b.gateway_ipv4.empty();
                });
                std::lock_guard lock(mutex_);
                model_.adapters = std::move(adapters);
                model_.inventory_error.clear();
            } catch (...) {
                std::lock_guard lock(mutex_);
                model_.inventory_error = failure();
                model_.adapters.reset();
            }
            if (token.stop_requested()) break;
            try {
                const auto devices = monitor.enumerate_lan_devices();
                const auto count = update_history(history, devices, Clock::now());
                auto updated = std::make_shared<const History>(history);
                std::lock_guard lock(mutex_);
                model_.history = std::move(updated);
                model_.cache_count = count;
                model_.lan_error.clear();
            } catch (...) {
                std::lock_guard lock(mutex_);
                model_.lan_error = failure();
            }
            notify();
            pause_until_next(token, 5s);
        }
    });
    probes_ = std::jthread([this, notify](std::stop_token token) {
        while (!token.stop_requested()) {
            {
                std::lock_guard lock(mutex_);
                model_.probing = true;
            }
            notify();
            try {
                const auto adapters = network::NetworkMonitor{}.enumerate_interfaces();
                auto results = std::make_shared<const Diagnostics>(
                    network::NetworkDiagnostics{}.diagnose_interfaces(adapters, 2, 350, 4, token));
                if (token.stop_requested()) break;
                std::lock_guard lock(mutex_);
                model_.diagnostics = std::move(results);
                model_.diagnostic_error.clear();
                model_.probing = false;
            } catch (...) {
                std::lock_guard lock(mutex_);
                model_.diagnostics.reset();
                model_.diagnostic_error = failure();
                model_.probing = false;
            }
            notify();
            pause_until_next(token, 10s);
        }
    });
    session_.start(1s, [this, notify](const auto& samples) {
        {
            std::lock_guard lock(mutex_);
            model_.append(samples, Clock::now());
        }
        notify();
    }, [this, notify](std::exception_ptr error) {
        try { std::rethrow_exception(error); }
        catch (...) {
            std::lock_guard lock(mutex_);
            model_.sample_error = failure();
        }
        notify();
    });
}

void Workers::stop() {
    inventory_.request_stop();
    probes_.request_stop();
    session_.stop();
    if (inventory_.joinable()) inventory_.join();
    if (probes_.joinable()) probes_.join();
}

} // namespace aevqor::ui
