cmake_minimum_required(VERSION 3.24)
project(htmlayout_c_example LANGUAGES C)

find_package(htmlayout CONFIG REQUIRED)

add_executable(c_layout main.c)
target_link_libraries(c_layout PRIVATE htmlayout::c)
set_target_properties(c_layout PROPERTIES
    C_STANDARD 11
    C_STANDARD_REQUIRED ON
    C_EXTENSIONS OFF
)
