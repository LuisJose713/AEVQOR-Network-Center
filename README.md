# AEVQOR Centro de Red

Aplicación nativa para supervisar y diagnosticar redes en Windows, con un panel de escritorio oscuro y personalizado.

## Alcance actual — base 0.1 e interfaz de escritorio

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

Sin métricas simuladas, servicios en la nube, Java ni dependencias de ejecución de terceros.

## Requisitos

- Windows 10/11
- Visual Studio 2022 with Desktop development with C++
- CMake 3.24+
- Windows SDK

## Compilar en el equipo

Desde PowerShell, ejecuta el siguiente script de validación:

```powershell
Set-ExecutionPolicy -Scope Process Bypass
.\scripts\validate-windows.ps1
```

O ejecuta CMake manualmente:

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

Después de compilar correctamente, inicia `build\Release\aevqor-network-center.exe` for the desktop dashboard. La herramienta de consola estará disponible como `build\Release\network-monitor.exe`.

## API de monitoreo

`NetworkMonitor::enumerate_interfaces()` devuelve el estado actual de los adaptadores.

`NetworkMonitor::sample(interval)` mide las variaciones reales de los contadores de bytes durante el intervalo indicado. Es una operación puntual bloqueante y no debe ejecutarse en el hilo de la interfaz.

`MonitorSession` realiza mediciones periódicas en su propio `std::jthread`:

```cpp
aevqor::network::MonitorSession session;
session.start(std::chrono::seconds{1},
    [](const auto& samples) {
        // Se ejecuta en el hilo de trabajo. Envía las actualizaciones visuales al hilo de la interfaz.
    },
    [](std::exception_ptr error) {
        // Se ejecuta en el hilo de trabajo. Examina e informa la excepción.
    });

// Después, desde el hilo propietario o de control:
session.stop();
```

El destructor de la sesión también solicita la detención y espera a que termine el hilo de trabajo. El tiempo de detención depende del intervalo de medición actual y del tiempo que Windows tarde en enumerar los adaptadores. No destruyas la sesión desde una de sus propias funciones de retorno.

## Estructura del proyecto

- `src/`: native monitoring engine, Win32 desktop dashboard, and console harness.
- `include/`: public engine interfaces.
- `tests/`: automated unit/configuration tests.

## Principios de ingeniería

- Native Windows APIs and RAII.
- Explicit units (bytes/sec and bits/sec).
- Counter-reset and interface-disconnect handling.
- Background sampling; no blocking UI thread.
- Privileges elevated only for features that genuinely require them.
- UI and platform integrations remain separate from the core.

## Estado de validación

La interfaz de escritorio está publicada, pero es necesario confirmar una compilación correcta y realizar pruebas visuales y de ejecución en Windows antes de considerar validado este hito. La aplicación ofrece actualmente las secciones Resumen, Interfaces de red y Dispositivos de red local. La sección Dispositivos de red local utiliza detección pasiva mediante la caché de vecinos de Windows: muestra los equipos que Windows ya conoce, no todos los dispositivos de la subred. No realiza un escaneo activo de la subred, no identifica nombres de equipo ni fabricantes y no garantiza un inventario completo.
