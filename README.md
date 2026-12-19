# AEVQOR Network Center

Native Windows network monitoring and diagnostics.

## Current scope — 0.1 engine foundation

- Enumerate network interfaces with Windows IP Helper APIs.
- Read interface byte counters from Windows.
- Calculate upload/download throughput from counter deltas.
- Report interface state, identity, IPv4 and IPv6 addresses.
- Run repeated sampling on a dedicated C++20 worker thread.
- Stop the worker safely and report worker exceptions through a callback.
- Keep the monitoring core independent from the future desktop UI.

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

After a successful build, launch `build\Release\network-monitor.exe`. It prints live interface throughput until you press Ctrl+C.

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

- `src/`: native monitoring engine and initial console harness.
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

The repository contains build and test instructions, but a successful Windows build and runtime test must be confirmed on a Windows machine before this milestone is considered validated.
