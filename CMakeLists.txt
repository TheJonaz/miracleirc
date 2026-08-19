cmake_minimum_required(VERSION 3.20)

project(MircaleIRC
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

option(MIRCALE_BUILD_TESTS "Build the test suite" ON)
option(MIRCALE_WERROR "Treat compiler warnings as errors" OFF)

# Shared warning set, attached to every target we own. Kept as an INTERFACE
# target so third-party code we may vendor later does not inherit it.
add_library(mircale_warnings INTERFACE)
target_compile_options(mircale_warnings INTERFACE
    -Wall
    -Wextra
    -Wpedantic
    -Wshadow
    -Wnon-virtual-dtor
    -Wold-style-cast
    $<$<BOOL:${MIRCALE_WERROR}>:-Werror>)

add_subdirectory(libmircale)

if(MIRCALE_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
