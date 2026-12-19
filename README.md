# AEVQOR Network Center

Aplicación de escritorio para supervisar el tráfico, consultar adaptadores y diagnosticar la conectividad IPv4 desde Windows. Usa C++20, Win32, GDI e IP Helper. La captura y el historial se mantienen en el equipo durante la sesión.

## Uso

| Vista | Información | Cómo interpretarla |
| --- | --- | --- |
| Resumen | Descarga y subida en Mbps, 48 intervalos, interfaces activas y vecinos en caché | Las horas son locales. Un hueco indica que faltó una medición válida. |
| Interfaces | Nombre, descripción, tipo, IPv4, puerta de enlace, DNS, estado del medio y velocidad nominal | El estado operativo, la conexión del medio y el alcance de un destino son señales independientes. |
| Red local | IPv4, MAC, interfaz, primera y última detección, observaciones y estado de caché | Windows aporta vecinos conocidos. La ausencia en una lectura conserva el historial y no prueba una desconexión. |
| Diagnóstico | IP de origen, gateway y destino externo, latencias, pérdidas y errores | Una respuesta ICMP acredita alcance al destino probado. DNS, HTTPS y navegación requieren comprobaciones distintas. |

Cambia de vista con la barra lateral, las teclas 1 a 4 o Tab y Mayús + Tab. Para recorrer listas usa la rueda, las flechas, Inicio, Fin, Av Pág o Re Pág. El panel de interfaces del resumen abre el inventario completo. En ventanas estrechas se sitúa debajo de la gráfica.

### Frecuencia y límites

- El muestreo de tráfico usa el tiempo real transcurrido entre lecturas consecutivas, con un intervalo objetivo de un segundo. La sesión reutiliza el final de un intervalo como inicio del siguiente.
- Cada cinco segundos se consulta el inventario y la caché IPv4. Se cuenta una observación por par de interfaz y MAC en cada lectura. El resumen indica el total de la caché filtrada y el historial conserva hasta 256 entradas, dando prioridad a las presentes. Se excluyen direcciones de grupo, entradas incompletas e inalcanzables. El descubrimiento es pasivo y puede omitir equipos de la subred.
- Al abrir la aplicación se inicia una ronda ICMP. Se espera diez segundos entre rondas. Se prueban hasta cuatro adaptadores IPv4 operativos, con dos solicitudes por destino y 350 ms por intento. Se usa como origen la IP local de cada adaptador. Los destinos son su puerta de enlace, si está configurada, y `1.1.1.1`. El filtrado de ICMP puede impedir una respuesta.
- El estado del motor describe el muestreo. Las consultas de vecinos, inventario y diagnóstico comunican sus errores por separado.

## Requisitos

- Windows 10/11
- Visual Studio 2022 con la carga de trabajo Desarrollo para el escritorio con C++
- CMake 3.24+
- Windows SDK

## Compilar en el equipo

Desde la raíz del repositorio, con la rama `main` activa, ejecuta en PowerShell

```powershell
git pull --ff-only origin main
.\scripts\validate-windows.ps1 -Launch
```

El script compila en Release x64, ejecuta CTest y abre la aplicación si las pruebas terminan correctamente. Para compilar y probar manualmente usa estos comandos.

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

Después de compilar correctamente, inicia `build\Release\aevqor-network-center.exe` para abrir el panel de escritorio. La herramienta de consola estará disponible como `build\Release\network-monitor.exe`.

## Integridad de las mediciones

El motor solicita las puertas de enlace con `GAA_FLAG_INCLUDE_GATEWAYS` y verifica el identificador local (LUID) antes de usar los contadores de cada adaptador. Omite los intervalos con reinicio de contadores, cambio de adaptador o lectura incompleta. Un intervalo válido sin tráfico sí produce cero Mbps. El estado operativo y el estado del medio se conservan por separado.

Para ejecutar las pruebas portables en un equipo sin Windows, usa `cmake -S . -B out/portable -DCMAKE_BUILD_TYPE=Release`, `cmake --build out/portable` y `ctest --test-dir out/portable --output-on-failure`. La aplicación, las API de red y la validación de escritorio requieren Windows.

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

El destructor de la sesión también solicita la detención y espera a que termine el hilo de trabajo. La detención interrumpe la espera entre lecturas. Una enumeración de Windows o una petición ICMP ya iniciada debe terminar antes de liberar sus recursos. Se comprueba la cancelación antes de enviar el siguiente eco. No destruyas la sesión desde una de sus propias funciones de retorno.

## Interfaz de escritorio

`src/win32_main.cpp` controla la ventana. En `src/ui`, `layout.hpp` define la geometría compartida por el dibujo y el ratón, `canvas.cpp` conserva el búfer y los objetos GDI, `views.cpp` presenta las cuatro vistas y `workers.cpp` envía actualizaciones desde los hilos de trabajo. Los datos de sesión se mantienen en `model.cpp`.

El resumen destaca la primera interfaz operativa con gateway IPv4 si existe. No implica que todo el tráfico circule por ella. Las velocidades son la suma de los adaptadores medidos. Cuando se usan túneles puede haber doble conteo.

## Validación

| Prueba | Cobertura |
| --- | --- |
| `throughput-tests` | Conversión a Mbps, contadores de 64 bits, reinicios, cambios de adaptador e intervalos inválidos. |
| `layout-tests` | Geometría de las vistas, límites del desplazamiento y coincidencia de botones y clics a 96, 120, 144 y 192 DPI. |
| `model-tests` | Historial de 48 intervalos, tráfico cero, ausencia de datos y retención de vecinos al superar 256 entradas. |
| `diagnostic-tests` | Media, mínimo, máximo, pérdidas, cancelación y distinción entre errores y tiempos de espera. |
| `session-tests` | Hilos reales con enumeración aislada para pruebas. Cubre parada desde el callback, cierres simultáneos, reinicios y excepciones. |
| `network-core-tests` | En Windows, valida las API de enumeración, eco local a `127.0.0.1`, cancelación y cierre de una sesión con intervalo de 30 segundos. |
| `render-tests` | En Windows, dibuja las cuatro vistas sobre bitmaps en memoria, comprueba el marcador de navegación y compara el número de objetos GDI tras varios ciclos de dibujo y liberación. |

La validación visual requiere ejecutar la aplicación en Windows. Prueba Full HD, QHD y 4K al 100 %, 125 %, 150 % y 200 %. Mueve la ventana entre monitores, reduce su tamaño, recorre hasta la última fila de cada lista y verifica que la selección coincide con el control visible. Comprueba los estados al conectar y desconectar un adaptador y cierra durante una ronda ICMP. Para evaluar consumo, compara CPU, memoria privada y objetos GDI en reposo, durante el muestreo y tras varios cambios de tamaño.
