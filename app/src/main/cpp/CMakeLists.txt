cmake_minimum_required(VERSION 3.22.1)
project(region_shim LANGUAGES C)

add_library(region_shim SHARED region_shim.c)

target_compile_options(region_shim PRIVATE
    -Wall -Wextra
    -Os
    -fvisibility=hidden
    -ffunction-sections -fdata-sections
    -fomit-frame-pointer
    -fno-unwind-tables -fno-asynchronous-unwind-tables)

target_link_options(region_shim PRIVATE
    -Wl,--gc-sections
    -Wl,--exclude-libs,ALL
    -Wl,--build-id=none)

target_link_libraries(region_shim log dl)
