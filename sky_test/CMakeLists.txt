cmake_minimum_required(VERSION 3.16)
project(sky_test C)

set(CMAKE_C_STANDARD 11)

add_executable(sky_test main.c)
target_link_libraries(sky_test m)
