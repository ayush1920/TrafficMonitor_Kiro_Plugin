cmake_minimum_required(VERSION 3.21)

set(KIRO_USAGE_VERSION "0.2.0" CACHE STRING "KiroUsage plugin version")

project(KiroUsage VERSION "${KIRO_USAGE_VERSION}" LANGUAGES CXX RC)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/src/KiroUsageVersion.h.in"
    "${CMAKE_CURRENT_BINARY_DIR}/generated/KiroUsageVersion.h"
    @ONLY
)

set(TRAFFICMONITOR_INCLUDE_DIR "" CACHE PATH "Directory containing TrafficMonitor PluginInterface.h")

if(NOT TRAFFICMONITOR_INCLUDE_DIR)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/include/PluginInterface.h")
        set(TRAFFICMONITOR_INCLUDE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/include")
    elseif(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../TrafficMonitor_repo/include/PluginInterface.h")
        set(TRAFFICMONITOR_INCLUDE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../TrafficMonitor_repo/include")
    else()
        message(FATAL_ERROR "PluginInterface.h not found. Set TRAFFICMONITOR_INCLUDE_DIR.")
    endif()
endif()

add_library(KiroUsageCore STATIC
    src/KiroUsageCore.cpp
    src/JsonLite.cpp
    src/KiroUsageConfig.cpp
    src/KiroUsageFetcher.cpp
)

target_include_directories(KiroUsageCore PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${CMAKE_CURRENT_BINARY_DIR}/generated"
)

target_compile_definitions(KiroUsageCore PRIVATE
    UNICODE
    _UNICODE
    NOMINMAX
    WIN32_LEAN_AND_MEAN
)

if(MSVC)
    target_compile_options(KiroUsageCore PRIVATE /utf-8)
endif()

target_link_libraries(KiroUsageCore PUBLIC
    shlwapi
    shell32
    winhttp
)

add_library(KiroUsage SHARED
    src/KiroUsagePlugin.cpp
    src/KiroUsageOptions.cpp
    src/KiroUsage.rc
)

target_include_directories(KiroUsage PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${CMAKE_CURRENT_BINARY_DIR}/generated"
    "${TRAFFICMONITOR_INCLUDE_DIR}"
)

target_compile_definitions(KiroUsage PRIVATE
    UNICODE
    _UNICODE
    NOMINMAX
    WIN32_LEAN_AND_MEAN
)

if(MSVC)
    target_compile_options(KiroUsage PRIVATE $<$<COMPILE_LANGUAGE:CXX>:/utf-8>)
endif()

target_link_libraries(KiroUsage PRIVATE
    KiroUsageCore
    comctl32
    comdlg32
    shlwapi
    shell32
    winhttp
)

set_target_properties(KiroUsage PROPERTIES
    PREFIX ""
    OUTPUT_NAME "KiroUsage"
)

add_executable(KiroUsageTests
    tests/KiroUsageTests.cpp
)

target_compile_definitions(KiroUsageTests PRIVATE
    UNICODE
    _UNICODE
    NOMINMAX
    WIN32_LEAN_AND_MEAN
)

if(MSVC)
    target_compile_options(KiroUsageTests PRIVATE /utf-8)
endif()

target_link_libraries(KiroUsageTests PRIVATE
    KiroUsageCore
)

enable_testing()
add_test(NAME KiroUsageTests COMMAND KiroUsageTests)
