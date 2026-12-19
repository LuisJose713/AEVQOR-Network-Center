# AEVQOR Network Center

Native Windows network monitoring and diagnostics, with a custom dark desktop dashboard.

## Current scope — 0.1 foundation + desktop shell

- Enumerate network interfaces with Windows IP Helper APIs.
- Read interface byte counters from Windows.
- Calculate upload/download throughput from counter deltas.
- Report interface state, identity, IPv4 and IPv6 addresses.
- Run repeated sampling on a dedicated C++20 worker thread.
- Stop the worker safely and report worker exceptions through a callback.
- Keep the monitoring core independent from the desktop UI.
- Provide a native Win32 dashboard with Overview, Network Interfaces, and LAN Devices views.
- Dispatch Win32 paint messages explicitly and render the dashboard through a buffered GDI paint path.
- Display live throughput and adapter details from real Windows counters; no fabricated metrics.
- Refresh the complete Windows adapter inventory and IPv4 neighbor cache on a stoppable background worker; UI updates are dispatched back to the window thread.
- Show connected and disconnected adapters in the Interfaces view; throughput sampling remains limited to operational adapters.
- Show known LAN neighbors including IP, MAC, cache state, and router flag without blocking the interface during refresh.
- Maintain a bounded, session-only LAN observation history with first-seen age, last-seen age, and observation count; absence from the neighbor cache is not presented as proof that a device is offline.
- Clip long adapter/device lists to their content panels and adapt LAN table columns to the available window width.

No simulated telemetry, cloud dependency, Java, or third-party runtime.

## Requirements

- Windows 10/11
- Visual Studio 2022 with Desktop development with C++
- CMake 3.24+
- Windows SDK

## Build locally

From PowerShell, run the validation script:

```powershell
Set-ExecutionPolicy -Scope Process Bypass
.\scripts\validate-windows.ps1
```

Or run CMake manually:

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

After a successful build, launch `build\Release\aevqor-network-center.exe` for the desktop dashboard. The console harness remains available as `build\Release\network-monitor.exe`.

## Monitoring API

`NetworkMonitor::enumerate_interfaces()` returns the current adapter snapshot.

`NetworkMonitor::sample(interval)` measures real byte-counter deltas across the requested interval. It is a blocking one-shot operation and should not run on a UI thread.

`MonitorSession` repeatedly samples on its own `std::jthread`:

```cpp
aevqor::network::MonitorSession session;
session.start(std::chrono::seconds{1},
    [](const auto& samples) {
        // Runs on the worker thread. Dispatch UI work to the UI thread.
    },
    [](std::exception_ptr error) {
        // Runs on the worker thread. Inspect/report the exception.
    });

// Later, from the owning/control thread:
session.stop();
```

The session destructor also requests stop and joins the worker. Stop latency is bounded by the current sampling interval plus the time spent in Windows adapter enumeration. Do not destroy the session from inside its own callback.

## Project structure

- `src/`: native monitoring engine, Win32 desktop dashboard, and console harness.
- `include/`: public engine interfaces.
- `tests/`: automated unit/configuration tests.

## Engineering principles

- Native Windows APIs and RAII.
- Explicit units (bytes/sec and bits/sec).
- Counter-reset and interface-disconnect handling.
- Background sampling; no blocking UI thread.
- Privileges elevated only for features that genuinely require them.
- UI and platform integrations remain separate from the core.

## Validation status

The desktop shell is committed, but a successful Windows build and visual/runtime test must be confirmed on a Windows machine before this milestone is considered validated. The desktop currently exposes Overview, Network Interfaces, and LAN Devices. LAN Devices uses passive Windows neighbor-cache discovery: it shows peers Windows already knows about, not every device on the subnet. It does not perform an active subnet scan, identify hostnames/vendors, or guarantee a complete inventory.
