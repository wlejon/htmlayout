add_library(htmlayout_layout STATIC
    box.cpp
    hit_lines.cpp
    block.cpp
    block_floats.cpp
    block_inline.cpp
    block_inline_items.cpp
    line_clamp.cpp
    inline.cpp
    inline_block.cpp
    flex.cpp
    flex_items.cpp
    grid.cpp
    grid_tracks.cpp
    counter_style.cpp
    table.cpp
    table_structure.cpp
    text.cpp
    text_geometry.cpp
    bidi_line.cpp
    multicol.cpp
    formatting_context.cpp
    formatting_intrinsic.cpp
    formatting_abs.cpp
    style_cache.cpp
)
target_include_directories(htmlayout_layout
    PUBLIC
        $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/src>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}/htmlayout>
)
target_link_libraries(htmlayout_layout PUBLIC htmlayout_css)
target_compile_features(htmlayout_layout PUBLIC cxx_std_20)
