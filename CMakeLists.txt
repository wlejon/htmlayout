cmake_minimum_required(VERSION 3.24)
project(htmlayout VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_C_STANDARD 11)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(HTMLAYOUT_BUILD_TESTS "Build the htmlayout test suite" ${PROJECT_IS_TOP_LEVEL})
option(HTMLAYOUT_BUILD_BENCH "Build the htmlayout benchmark" ${PROJECT_IS_TOP_LEVEL})
option(HTMLAYOUT_BUILD_SHARED "Build the shared htmlayout library" OFF)
option(HTMLAYOUT_INSTALL "Enable CMake install targets" ${PROJECT_IS_TOP_LEVEL})

if(MSVC)
    add_compile_options(/MP /permissive- /utf-8)
endif()

add_subdirectory(third_party)
add_subdirectory(src)

if(HTMLAYOUT_BUILD_BENCH)
    add_subdirectory(bench)
endif()

if(HTMLAYOUT_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
