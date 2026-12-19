# AEVQOR Network Center

Aplicación nativa para supervisar y diagnosticar redes en Windows, con un panel de escritorio oscuro y personalizado.

## Alcance actual — base 0.1 e interfaz de escritorio

- Enumerar las interfaces de red mediante las API IP Helper de Windows.
- Leer los contadores de bytes de las interfaces directamente desde Windows.
- Calcular las velocidades de subida y descarga a partir de las diferencias entre contadores.
- Informar el estado, la identidad y las direcciones IPv4 e IPv6 de cada interfaz.
- Realizar mediciones periódicas en un hilo de trabajo dedicado de C++20.
- Detener el hilo de trabajo de forma segura e informar sus excepciones mediante una función de retorno.
- Mantener el motor de monitoreo independiente de la interfaz de escritorio.
- Ofrecer un panel nativo Win32 con las secciones Resumen, Interfaces de red, Dispositivos de red local y Diagnóstico de conectividad.
- Procesar explícitamente los mensajes de dibujo de Win32 y representar el panel mediante dibujo GDI con búfer.
- Mostrar velocidades en tiempo real y detalles de los adaptadores a partir de contadores reales de Windows, sin métricas inventadas.
- Actualizar el inventario completo de adaptadores de Windows y la caché de vecinos IPv4 mediante un hilo de fondo que puede detenerse; los cambios visuales se envían al hilo de la ventana.
- Mostrar los adaptadores conectados y desconectados en la sección Interfaces; las mediciones de velocidad se limitan a los adaptadores operativos.
- Mostrar los dispositivos vecinos conocidos de la red local, incluida su IP, MAC, estado de caché e identificación de enrutador, sin bloquear la interfaz durante la actualización.
- Mantener un historial limitado a la sesión de los dispositivos observados en la red local, con primera y última detección y número de observaciones; la ausencia en la caché de vecinos no se presenta como prueba de que un dispositivo esté desconectado.
- Dar prioridad a las curvas de descarga y subida. En una ventana estrecha el panel de interfaces pasa debajo de las curvas. Las horas son locales y una interrupción del muestreo deja un hueco.
- Permitir desplazarse con la rueda del ratón por inventarios extensos de interfaces y dispositivos sin dibujar filas fuera del área de contenido.
- Mostrar para cada adaptador su tecnología de conexión y la velocidad nominal de enlace informada por Windows.
- Identificar la puerta de enlace IPv4 predeterminada y los servidores DNS configurados por Windows para cada adaptador, sin confundirlos con una prueba de conectividad.
- Ejecutar diagnósticos ICMP en segundo plano por adaptador IPv4 operativo, usando la dirección local de origen para probar su gateway y un destino IPv4 externo.
- Calcular latencia media, mínima y máxima, paquetes enviados/recibidos y porcentaje de pérdida por destino; limitar cada ciclo a cuatro interfaces y dos solicitudes por destino para controlar la carga.
- Separar la falta de respuesta ICMP de un error de sistema y de la ausencia de gateway; una prueba ICMP fallida no se interpreta como desconexión ni como prueba definitiva de falta de Internet.
- Presentar el diagnóstico en una sección independiente, sin bloquear el hilo de interfaz.
- Ajustar la escala del dibujo, la tipografía y las áreas de clic al DPI del monitor. Usa 1–4 o Tab para cambiar de vista, y rueda, flechas, Inicio, Fin o Av Pág y Re Pág para recorrer filas.

Sin métricas simuladas, servicios en la nube, Java ni dependencias de ejecución de terceros.

## Requisitos

- Windows 10/11
- Visual Studio 2022 con la carga de trabajo Desarrollo para el escritorio con C++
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

Después de compilar correctamente, inicia `build\Release\aevqor-network-center.exe` para abrir el panel de escritorio. La herramienta de consola estará disponible como `build\Release\network-monitor.exe`.

## Integridad de las mediciones

El motor solicita las puertas de enlace con `GAA_FLAG_INCLUDE_GATEWAYS` y verifica el identificador local (LUID) antes de usar los contadores de cada adaptador. Omite los intervalos con reinicio de contadores, cambio de adaptador o lectura incompleta. Un intervalo válido sin tráfico sí produce cero Mbps. El estado operativo y el estado del medio se conservan por separado.

Para ejecutar solo las pruebas portables del cálculo de tráfico en un equipo sin Windows, usa `cmake -S . -B out/portable -DCMAKE_BUILD_TYPE=Release`, `cmake --build out/portable` y `ctest --test-dir out/portable --output-on-failure`. La aplicación, las API de red y la validación de escritorio requieren Windows.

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

## Estructura del proyecto

- `src/`: motor de monitoreo, panel de escritorio Win32 y programa de consola.
- `include/`: interfaces públicas del motor.
- `tests/`: pruebas automatizadas de unidades y configuración.

## Principios de ingeniería

- API nativas de Windows y gestión de recursos mediante RAII.
- Unidades explícitas (bytes por segundo y bits por segundo).
- Gestión del reinicio de contadores y la desconexión de interfaces.
- Mediciones en segundo plano, sin bloquear el hilo de la interfaz.
- Elevación de privilegios únicamente para las funciones que realmente la necesitan.
- La interfaz y las integraciones de plataforma se mantienen separadas del motor.

## Interfaz de escritorio

`src/win32_main.cpp` controla la ventana. En `src/ui`, `layout.hpp` define la geometría compartida por el dibujo y el ratón, `canvas.cpp` conserva el búfer y los objetos GDI, `views.cpp` presenta las cuatro vistas y `workers.cpp` envía actualizaciones desde los hilos de trabajo. Los datos de sesión se mantienen en `model.cpp`.

El resumen destaca la primera interfaz operativa con gateway IPv4 si existe. No implica que todo el tráfico circule por ella. Las velocidades son la suma de los adaptadores medidos. Cuando se usan túneles puede haber doble conteo.

## Estado de validación

La interfaz de escritorio está publicada con adaptación del resumen para ventanas compactas, desplazamiento mediante la rueda del ratón y detalles de tecnología y velocidad nominal de enlace por adaptador. Es necesario confirmar una compilación correcta y realizar pruebas visuales y de ejecución en Windows antes de considerar validado este hito. La aplicación ofrece actualmente las secciones Resumen, Interfaces de red, Dispositivos de red local y Diagnóstico de conectividad. La sección Diagnóstico de conectividad utiliza ICMPv4 hacia el gateway de cada adaptador y hacia 1.1.1.1, con la IP local del adaptador como origen. El destino público comprueba alcance IPv4 enrutable, no disponibilidad de DNS, HTTPS ni navegación web. Algunos routers o redes filtran ICMP; por ello, una falta de respuesta se presenta como ausencia de respuesta ICMP y no como desconexión.



La sección Dispositivos de red local utiliza detección pasiva mediante la caché de vecinos de Windows: muestra los equipos que Windows ya conoce, no todos los dispositivos de la subred. No realiza un escaneo activo de la subred, no identifica nombres de equipo ni fabricantes y no garantiza un inventario completo.
