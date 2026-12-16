cmake_minimum_required(VERSION 3.20)
if(WIN32 AND NOT CMAKE_TRY_COMPILE_CONFIGURATION)
    set(CMAKE_TRY_COMPILE_CONFIGURATION Release)
endif()
project(UmbrellaNet VERSION 0.1.0 LANGUAGES CXX)

if(MSVC)
    string(REGEX REPLACE "(^| )/Zi($| )" "\\1/Z7\\2" CMAKE_CXX_FLAGS_DEBUG "${CMAKE_CXX_FLAGS_DEBUG}")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)

option(UMBRELLANET_BUILD_STANDALONE "Build the standalone umbrellanet_server executable" ON)
option(UMBRELLANET_BUILD_TESTS "Build UmbrellaNet end-to-end test suite" ON)

if(MSVC)
    add_compile_options(/W4 /permissive- /EHsc)
else()
    add_compile_options(-Wall -Wextra -Wpedantic)
endif()

add_library(umbrellanet STATIC
    src/crypto.cpp
    src/net_io.cpp
    src/scenario_data.cpp
    src/world_state.cpp
    src/app01_gate.cpp
    src/snap_service.cpp
    src/jp_service.cpp
    src/http_portal.cpp
    src/server.cpp
)

target_include_directories(umbrellanet
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>
)

if(WIN32)
    target_link_libraries(umbrellanet PUBLIC ws2_32)
else()
    find_package(Threads REQUIRED)
    target_link_libraries(umbrellanet PUBLIC Threads::Threads)
endif()

if(UMBRELLANET_BUILD_STANDALONE)
    add_executable(umbrellanet_server src/main.cpp)
    target_link_libraries(umbrellanet_server PRIVATE umbrellanet)
endif()

if(UMBRELLANET_BUILD_TESTS)
    enable_testing()
    add_executable(umbrellanet_tests tests/umbrellanet_tests.cpp)
    target_link_libraries(umbrellanet_tests PRIVATE umbrellanet)
    if(MSVC)
        target_compile_options(umbrellanet_tests PRIVATE /bigobj)
    endif()
    add_test(NAME umbrellanet_e2e COMMAND umbrellanet_tests)
endif()
