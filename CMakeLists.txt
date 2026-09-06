cmake_minimum_required(VERSION 3.20)

project(MiracleIRC
    VERSION 0.0.1
    DESCRIPTION "An mIRC-shaped IRC client for Linux"
    LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Debug CACHE STRING "Build type" FORCE)
endif()

option(MIRACLE_BUILD_TESTS "Build the test suite" ON)
option(MIRACLE_BUILD_QT "Build the Qt transport and applications" ON)
option(MIRACLE_WERROR "Treat compiler warnings as errors" OFF)

# Shared warning set, attached to every target we own. Kept as an INTERFACE
# target so third-party code we may vendor later does not inherit it.
add_library(miracle_warnings INTERFACE)
target_compile_options(miracle_warnings INTERFACE
    -Wall
    -Wextra
    -Wpedantic
    -Wshadow
    -Wnon-virtual-dtor
    -Wold-style-cast
    $<$<BOOL:${MIRACLE_WERROR}>:-Werror>)

# Qt targets get a slightly relaxed set: moc-generated sources and Qt's own
# headers trip -Wold-style-cast, which is not something we can fix and not
# worth suppressing case by case.
add_library(miracle_qt_warnings INTERFACE)
target_compile_options(miracle_qt_warnings INTERFACE
    -Wall
    -Wextra
    -Wpedantic
    -Wshadow
    -Wnon-virtual-dtor
    $<$<BOOL:${MIRACLE_WERROR}>:-Werror>)

add_subdirectory(libmiracle)

if(MIRACLE_BUILD_QT)
    set(CMAKE_AUTOMOC ON)
    add_subdirectory(libmiracle-net)
    add_subdirectory(libmiracle-gui)
    add_subdirectory(apps/miracle-cli)
    add_subdirectory(apps/miracle)
endif()

if(MIRACLE_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
