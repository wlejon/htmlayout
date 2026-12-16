add_library(htmlayout_css STATIC
    tokenizer.cpp
    parser.cpp
    supports.cpp
    media_query.cpp
    selector.cpp
    selector_match.cpp
    cascade.cpp
    cascade_resolve.cpp
    user_style.cpp
    container_query.cpp
    properties.cpp
    shorthand.cpp
    font_features.cpp
    ua_stylesheet.cpp
    color.cpp
    color_calc.cpp
    color_space.cpp
    nesting.cpp
    transform.cpp
    length.cpp
)
target_include_directories(htmlayout_css
    PUBLIC
        $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/src>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}/htmlayout>
)
target_compile_features(htmlayout_css PUBLIC cxx_std_20)
