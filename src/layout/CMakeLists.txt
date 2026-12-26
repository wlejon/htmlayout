# The English hyphenation patterns, compiled in: the lines of the TeX file that
# are a pattern or a word.
set(pattern_file hyph-en-us.tex)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/data/${pattern_file}")
file(STRINGS "data/${pattern_file}" pattern_copyright REGEX "^% copyright: ")
string(REPLACE "% copyright: " "" pattern_copyright "${pattern_copyright}")
file(STRINGS "data/${pattern_file}" pattern_list REGEX "^[a-z0-9.-]+$")
list(TRANSFORM pattern_list REPLACE "^.+$" "    \"\\0\\\\n\"")
list(JOIN pattern_list "\n" pattern_lines)
configure_file(data/hyphen_patterns.cpp.in "${CMAKE_CURRENT_BINARY_DIR}/hyphen_patterns.cpp" @ONLY)

add_library(htmlayout_layout STATIC
    "${CMAKE_CURRENT_BINARY_DIR}/hyphen_patterns.cpp"
    box.cpp
    subtree_bounds.cpp
    box_rules.cpp
    anchor_place.cpp
    anchor_follow.cpp
    hit_lines.cpp
    hit_3d.cpp
    overflow_clip.cpp
    block.cpp
    block_floats.cpp
    block_inline.cpp
    block_inline_items.cpp
    line_clamp.cpp
    long_flow.cpp
    inline.cpp
    inline_block.cpp
    flex.cpp
    flex_items.cpp
    flex_measure.cpp
    grid.cpp
    grid_tracks.cpp
    grid_place.cpp
    grid_plan.cpp
    grid_sizing.cpp
    static_align.cpp
    counter_style.cpp
    table.cpp
    table_columns.cpp
    table_sizing.cpp
    table_structure.cpp
    text.cpp
    text_geometry.cpp
    text_breaks.cpp
    text_parts.cpp
    hyphenate.cpp
    hyphenate_languages.cpp
    line_break.cpp
    line_edges.cpp
    text_case.cpp
    justify.cpp
    ruby.cpp
    text_box_trim.cpp
    inline_features.cpp
    bidi_line.cpp
    multicol.cpp
    replaced_size.cpp
    containment.cpp
    flow_axes.cpp
    formatting_context.cpp
    formatting_intrinsic.cpp
    percent_height.cpp
    formatting_abs.cpp
    used_width.cpp
    style_cache.cpp
    math/math_font.cpp
    math/math_operators.cpp
    math/math_chars.cpp
    math/math_stretch.cpp
    math/math_operator_use.cpp
    math/math_tokens.cpp
    math/math_build.cpp
    math/math_scripts.cpp
    math/math_table.cpp
)
target_include_directories(htmlayout_layout
    PUBLIC
        $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/src>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}/htmlayout>
)
target_link_libraries(htmlayout_layout PUBLIC htmlayout_css)
target_compile_features(htmlayout_layout PUBLIC cxx_std_20)
