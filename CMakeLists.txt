cmake_minimum_required(VERSION 3.10)

project(TriFMatch LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
find_package(Threads REQUIRED)
add_compile_options(-march=native -g -O3)

add_subdirectory(graph)
add_subdirectory(utility)
add_subdirectory(src)
