cmake_minimum_required(VERSION 3.24)

project(AEVQORNetworkCenter
    VERSION 0.1.0
    DESCRIPTION "Monitoreo y diagnóstico nativo de redes para Windows"
    LANGUAGES CXX
)

if(NOT WIN32)
    message(FATAL_ERROR "AEVQOR Centro de Red 0.1 está diseñado actualmente solo para Windows.")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(MSVC)
    # Interpreta todos los archivos C++ como UTF-8, incluidos consola y pruebas.
    add_compile_options(/utf-8)
endif()

add_library(network_core
    src/network_monitor.cpp
    src/network_diagnostics.cpp
)
target_include_directories(network_core PUBLIC include)
target_compile_definitions(network_core PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
target_link_libraries(network_core PUBLIC iphlpapi ws2_32)
if(MSVC)
    target_compile_options(network_core PRIVATE /W4 /permissive- /EHsc)
endif()

add_executable(network-monitor src/main.cpp)
target_link_libraries(network-monitor PRIVATE network_core)

add_executable(aevqor-network-center WIN32 src/win32_main.cpp)
target_link_libraries(aevqor-network-center PRIVATE network_core user32 gdi32)
target_compile_definitions(aevqor-network-center PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
if(MSVC)
    target_compile_options(aevqor-network-center PRIVATE /W4 /permissive- /EHsc)
endif()

include(CTest)
if(BUILD_TESTING)
    add_executable(network-core-tests tests/network_monitor_tests.cpp)
    target_link_libraries(network-core-tests PRIVATE network_core)
    add_test(NAME network-core-tests COMMAND network-core-tests)
endif()
