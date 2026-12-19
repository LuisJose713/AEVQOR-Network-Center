#include "aevqor/network_monitor.hpp"

#include <stdexcept>
#include <utility>

namespace aevqor::network {
namespace {
using namespace std::chrono;

void validate_interval(milliseconds interval) {
    if (interval <= milliseconds::zero())
        throw std::invalid_argument("El intervalo de muestreo debe ser mayor que cero.");
}

struct CounterReading {
    std::vector<InterfaceSnapshot> adapters;
    steady_clock::time_point at;
};

CounterReading read(const NetworkMonitor& monitor) {
    return {monitor.enumerate_interfaces(), steady_clock::now()};
}

// The previous end reading is the next start reading. A continuous session
// needs only one fresh Windows snapshot per interval after the first one.
std::vector<ThroughputSample> next(const NetworkMonitor& monitor, CounterReading& prior,
                                  milliseconds interval, std::stop_token stop) {
    if (stop.stop_requested()) return {};
    std::mutex mutex;
    std::condition_variable_any condition;
    std::unique_lock lock(mutex);
    condition.wait_until(lock, stop, prior.at + interval, [] { return false; });
    if (stop.stop_requested()) return {};
    auto current = read(monitor);
    if (stop.stop_requested()) return {};
    auto result = calculate_throughput(prior.adapters, current.adapters,
                                      duration<double>(current.at - prior.at).count());
    prior = std::move(current);
    return result;
}
} // namespace

std::vector<ThroughputSample> NetworkMonitor::sample(
    std::chrono::milliseconds interval, std::stop_token stop) const {
    validate_interval(interval);
    if (stop.stop_requested()) return {};
    auto prior = read(*this);
    return next(*this, prior, interval, stop);
}

MonitorSession::~MonitorSession() {
    stop();
}

void MonitorSession::start(std::chrono::milliseconds interval,
                           SampleCallback on_sample,
                           ErrorCallback on_error) {
    validate_interval(interval);
    if (!on_sample) throw std::invalid_argument("Se requiere una función de retorno para las muestras.");

    std::lock_guard lock(mutex_);
    if (worker_.joinable() || joining_ != std::thread::id{}) {
        throw std::logic_error("La sesión todavía no se ha detenido.");
    }
    running_.store(true);
    try {
        worker_ = std::jthread([this, interval, callback = std::move(on_sample),
                                on_failure = std::move(on_error)](std::stop_token stop) {
            try {
                if (!stop.stop_requested()) {
                    auto prior = read(monitor_);
                    while (!stop.stop_requested()) {
                        auto samples = next(monitor_, prior, interval, stop);
                        if (!stop.stop_requested()) callback(samples);
                    }
                }
            } catch (...) {
                if (on_failure && !stop.stop_requested()) {
                    try { on_failure(std::current_exception()); }
                    catch (...) { /* Keep client exceptions inside the worker. */ }
                }
            }
            running_.store(false);
        });
    } catch (...) {
        running_.store(false);
        throw;
    }
}

void MonitorSession::stop() {
    std::unique_lock lock(mutex_);
    const auto caller = std::this_thread::get_id();
    if (joining_ != std::thread::id{}) {
        // A callback can request stop while another caller is joining it.
        if (joining_ != caller) joined_.wait(lock, [this] { return joining_ == std::thread::id{}; });
        return;
    }
    if (!worker_.joinable()) return;
    worker_.request_stop();
    if (worker_.get_id() == caller) return;

    joining_ = worker_.get_id();
    std::jthread worker = std::move(worker_);
    lock.unlock();
    worker.join();
    lock.lock();
    joining_ = {};
    joined_.notify_all();
}

bool MonitorSession::running() const noexcept {
    return running_.load();
}
} // namespace aevqor::network
