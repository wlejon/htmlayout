add_library(htmlayout_html STATIC
    entities.cpp
    tags.cpp
    tokenizer.cpp
    tree_builder.cpp
    tree_modes.cpp
    tree_body.cpp
)
target_include_directories(htmlayout_html
    PUBLIC
        $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/src>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}/htmlayout>
)
target_compile_features(htmlayout_html PUBLIC cxx_std_20)
