cmake_minimum_required(VERSION 3.22.1)
project(region_shim LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_library(region_shim SHARED
        region_shim.cpp
        region_hook/region_hook.cpp
        region_hook/legacy_region_hook.cpp
        region_hook/vtable_region_hook.cpp)

target_include_directories(region_shim PRIVATE region_hook)

target_compile_options(region_shim PRIVATE
        -Wall -Wextra
        -Os
        -fvisibility=hidden
        -ffunction-sections -fdata-sections
        -fomit-frame-pointer
        -fno-unwind-tables -fno-asynchronous-unwind-tables
        -fno-exceptions -fno-rtti)

target_link_options(region_shim PRIVATE
        -Wl,--gc-sections
        -Wl,--exclude-libs,ALL
        -Wl,--build-id=none)

target_link_libraries(region_shim log dl)
