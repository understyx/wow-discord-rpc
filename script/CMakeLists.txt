cmake_minimum_required(VERSION 3.10)
project(vklayer_wow_rpc C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_definitions(-D_GNU_SOURCE)

include_directories(include)

add_library(vklayer_wow_rpc SHARED
    src/vklayer.cpp
)

target_compile_options(vklayer_wow_rpc PRIVATE -Wall -Wextra -fPIC)
target_link_libraries(vklayer_wow_rpc PRIVATE dl pthread)
