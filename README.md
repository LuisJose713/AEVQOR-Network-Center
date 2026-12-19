# AEVQOR Network Center

Native Windows network monitoring and diagnostics.

## Current scope

Version 0.1 starts with the network monitoring engine:
- Enumerate network interfaces using Windows IP Helper APIs.
- Read interface byte counters from Windows.
- Calculate upload/download throughput from counter deltas.
- Report link state and interface identity.
- Keep the monitoring core independent from the future UI.

No simulated telemetry, cloud dependency, Java, or third-party runtime.

## Requirements

- Windows 10/11
- Visual Studio 2022 with Desktop development with C++
- CMake 3.24+
- Windows SDK

## Build

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
.\build\Release\network-monitor.exe
```

## Project structure

- `src/`: native monitoring engine and initial console harness.
- `include/`: public engine interfaces.
- `tests/`: automated tests (being introduced with the first engine milestones).

## Engineering principles

- Native Windows APIs and RAII.
- Explicit units (bytes/sec and bits/sec).
- Counter-reset and interface-disconnect handling.
- No elevated privileges for basic interface monitoring.
- UI and platform integrations remain separate from the core.
