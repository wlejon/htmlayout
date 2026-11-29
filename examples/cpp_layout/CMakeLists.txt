cmake_minimum_required(VERSION 3.24)
project(htmlayout_cpp_example LANGUAGES CXX)

find_package(htmlayout CONFIG REQUIRED)

add_executable(cpp_layout main.cpp)
target_link_libraries(cpp_layout PRIVATE htmlayout::htmlayout)
target_compile_features(cpp_layout PRIVATE cxx_std_20)
