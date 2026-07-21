cmake_minimum_required(VERSION 3.13)

project(chip-8 C)
    set(CMAKE_BUILD_TYPE Release)
    add_executable(chip-8 src/chip-8.c)
    add_subdirectory(raylib-6.0)
    target_compile_options(chip-8 PRIVATE -O2 -std=c99)
    target_link_libraries(chip-8 raylib)

