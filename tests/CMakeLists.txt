add_executable(htmlayout_test
    main.cpp
    test_foundation.cpp
    test_tokenizer.cpp
    test_parser.cpp
    test_selector.cpp
    test_cascade.cpp
    test_explain.cpp
    test_shorthand.cpp
    test_layout.cpp
    test_inline.cpp
    test_flex.cpp
    test_position.cpp
    test_table_sizing.cpp
    test_tables.cpp
    test_media_query.cpp
    test_writing_modes.cpp
    test_containment.cpp
    test_hittest.cpp
    test_calc.cpp
    test_grid.cpp
    test_remaining.cpp
    test_final.cpp
    test_webcomponents.cpp
    test_coverage_css.cpp
    test_coverage_layout.cpp
    test_coverage_grid_flex.cpp
    test_spec_completeness.cpp
    test_spec_validator.cpp
    test_transform.cpp
    test_coverage_extra.cpp
    test_layout_extra.cpp
    test_flex_grid_extra.cpp
    test_more_coverage.cpp
    test_parser_extra.cpp
    test_incremental.cpp
    test_bidi.cpp
    test_color.cpp
    test_nesting.cpp
    test_line_clamp.cpp
    test_math.cpp
    test_text_rules.cpp
    test_font_rules.cpp
    test_margin_collapse.cpp
    test_sizing_fixes.cpp
    test_inline_boxes.cpp
    test_parity_fixes.cpp
)
target_include_directories(htmlayout_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(htmlayout_test PRIVATE htmlayout)

# One aggregate binary runs every suite from main() and returns non-zero on any
# failure, so a single ctest entry is the whole surface.
add_test(NAME htmlayout_test COMMAND htmlayout_test)

add_executable(htmlayout_html_test test_html_parser.cpp)
target_link_libraries(htmlayout_html_test PRIVATE htmlayout)
add_test(NAME htmlayout_html_test COMMAND htmlayout_html_test ${CMAKE_CURRENT_SOURCE_DIR}/html)

add_executable(htmlayout_incremental_oracle_test test_incremental_oracle.cpp)
target_link_libraries(htmlayout_incremental_oracle_test PRIVATE htmlayout)
add_test(NAME htmlayout_incremental_oracle_test COMMAND htmlayout_incremental_oracle_test)

add_library(htmlayout_c_headers_check STATIC test_c_headers.c)
target_link_libraries(htmlayout_c_headers_check PRIVATE htmlayout::c)
set_target_properties(htmlayout_c_headers_check PROPERTIES
    C_STANDARD 11
    C_STANDARD_REQUIRED ON
    C_EXTENSIONS OFF
)
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(htmlayout_c_headers_check PRIVATE -std=c11 -Wall -Wextra -Werror)
endif()

add_executable(htmlayout_c_api_test test_c_api.c)
target_link_libraries(htmlayout_c_api_test PRIVATE htmlayout::c)
set_target_properties(htmlayout_c_api_test PROPERTIES
    C_STANDARD 11
    C_STANDARD_REQUIRED ON
    C_EXTENSIONS OFF
)
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(htmlayout_c_api_test PRIVATE -std=c11 -Wall -Wextra)
else()
    target_link_libraries(htmlayout_c_api_test PRIVATE)
endif()
if(UNIX AND NOT APPLE)
    target_link_libraries(htmlayout_c_api_test PRIVATE m)
endif()
add_test(NAME htmlayout_c_api_test COMMAND htmlayout_c_api_test)
