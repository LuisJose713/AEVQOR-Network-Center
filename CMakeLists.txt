cmake_minimum_required(VERSION 3.24)

project(AEVQORNetworkCenter
    VERSION 0.1.0
    DESCRIPTION "Monitoreo y diagnóstico nativo de redes para Windows"
    LANGUAGES CXX
)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(MSVC)
    # Interpreta todos los archivos C++ como UTF-8, incluidos consola y pruebas.
    add_compile_options(/utf-8)
endif()

include(CTest)
add_library(network_metrics src/throughput.cpp)
target_include_directories(network_metrics PUBLIC include)
if(BUILD_TESTING)
    add_executable(throughput-tests tests/throughput_tests.cpp)
    target_link_libraries(throughput-tests PRIVATE network_metrics)
    add_test(NAME throughput-tests COMMAND throughput-tests)
    add_executable(layout-tests tests/layout_tests.cpp)
    target_include_directories(layout-tests PRIVATE src)
    add_test(NAME layout-tests COMMAND layout-tests)
endif()

if(NOT WIN32)
    message(STATUS "Solo se compilará la lógica portable. La aplicación requiere Windows.")
    return()
endif()

add_library(network_core
    src/network_monitor.cpp
    src/network_diagnostics.cpp
)
target_include_directories(network_core PUBLIC include)
target_compile_definitions(network_core PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
target_link_libraries(network_core PUBLIC network_metrics iphlpapi ws2_32)
if(MSVC)
    target_compile_options(network_core PRIVATE /W4 /permissive- /EHsc)
endif()

add_executable(network-monitor src/main.cpp)
target_link_libraries(network-monitor PRIVATE network_core)

add_executable(aevqor-network-center WIN32
    src/win32_main.cpp
    src/ui/model.cpp
    src/ui/workers.cpp
    src/ui/canvas.cpp
    src/ui/views.cpp
)
target_link_libraries(aevqor-network-center PRIVATE network_core user32 gdi32)
target_compile_definitions(aevqor-network-center PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
if(MSVC)
    target_compile_options(aevqor-network-center PRIVATE /W4 /permissive- /EHsc)
endif()

if(MINGW)
    target_link_options(aevqor-network-center PRIVATE -municode)
endif()

if(BUILD_TESTING)
    add_executable(network-core-tests tests/network_monitor_tests.cpp)
    target_link_libraries(network-core-tests PRIVATE network_core)
    add_test(NAME network-core-tests COMMAND network-core-tests)
endif()
