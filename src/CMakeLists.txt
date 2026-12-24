include(GNUInstallDirs)
include(CMakePackageConfigHelpers)

add_subdirectory(html)
add_subdirectory(css)
add_subdirectory(layout)

# C11 API static library wrapping CSS + layout
add_library(htmlayout_c STATIC
    c_api/htmlayout_c.cpp
)
add_library(htmlayout::c ALIAS htmlayout_c)
set_target_properties(htmlayout_c PROPERTIES EXPORT_NAME c)
target_include_directories(htmlayout_c
    PUBLIC
        $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
)
target_link_libraries(htmlayout_c PRIVATE htmlayout_css htmlayout_layout)
if(APPLE)
    target_link_libraries(htmlayout_c INTERFACE $<$<LINK_LANGUAGE:C>:-lc++>)
elseif(UNIX)
    target_link_libraries(htmlayout_c INTERFACE $<$<LINK_LANGUAGE:C>:-lstdc++> $<$<LINK_LANGUAGE:C>:-lm>)
endif()
target_compile_features(htmlayout_c PUBLIC c_std_11)

# Main library: combines css + layout (+ C API) into a single target for consumers
add_library(htmlayout INTERFACE)
add_library(htmlayout::htmlayout ALIAS htmlayout)
target_link_libraries(htmlayout INTERFACE htmlayout_html htmlayout_css htmlayout_layout htmlayout_c)
target_include_directories(htmlayout
    INTERFACE
        $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/src>
        $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}/htmlayout>
)

if(HTMLAYOUT_BUILD_SHARED)
    add_library(htmlayout_shared SHARED
        c_api/htmlayout_c.cpp
    )
    add_library(htmlayout::shared ALIAS htmlayout_shared)
    set_target_properties(htmlayout_shared PROPERTIES
        OUTPUT_NAME htmlayout
        EXPORT_NAME shared
        MACOSX_RPATH ON
        VERSION ${PROJECT_VERSION}
        SOVERSION ${PROJECT_VERSION_MAJOR}
    )
    target_include_directories(htmlayout_shared
        PUBLIC
            $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/include>
            $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
    )
    target_link_libraries(htmlayout_shared PRIVATE htmlayout_css htmlayout_layout)
    target_compile_definitions(htmlayout_shared PRIVATE HTMLAYOUT_BUILDING_SHARED)
    if(WIN32)
        target_compile_definitions(htmlayout_shared PUBLIC HTMLAYOUT_SHARED)
    endif()
endif()

if(HTMLAYOUT_INSTALL)
    set(_hl_install_targets htmlayout_html htmlayout_css htmlayout_layout htmlayout_c htmlayout)
    if(HTMLAYOUT_BUILD_SHARED)
        list(APPEND _hl_install_targets htmlayout_shared)
    endif()

    install(TARGETS ${_hl_install_targets}
        EXPORT htmlayoutTargets
        ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
        LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
        RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
    )

    install(DIRECTORY "${PROJECT_SOURCE_DIR}/include/htmlayout"
        DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}")
    install(DIRECTORY "${PROJECT_SOURCE_DIR}/src/html"
        DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/htmlayout"
        FILES_MATCHING PATTERN "*.h")
    install(DIRECTORY "${PROJECT_SOURCE_DIR}/src/css"
        DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/htmlayout"
        FILES_MATCHING PATTERN "*.h")
    install(DIRECTORY "${PROJECT_SOURCE_DIR}/src/layout"
        DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/htmlayout"
        FILES_MATCHING PATTERN "*.h")

    install(EXPORT htmlayoutTargets
        FILE htmlayoutTargets.cmake
        NAMESPACE htmlayout::
        DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/htmlayout")

    configure_package_config_file(
        "${PROJECT_SOURCE_DIR}/cmake/htmlayoutConfig.cmake.in"
        "${PROJECT_BINARY_DIR}/htmlayoutConfig.cmake"
        INSTALL_DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/htmlayout")

    write_basic_package_version_file(
        "${PROJECT_BINARY_DIR}/htmlayoutConfigVersion.cmake"
        VERSION ${PROJECT_VERSION}
        COMPATIBILITY SameMajorVersion)

    install(FILES
        "${PROJECT_BINARY_DIR}/htmlayoutConfig.cmake"
        "${PROJECT_BINARY_DIR}/htmlayoutConfigVersion.cmake"
        DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/htmlayout")

    if(IS_ABSOLUTE "${CMAKE_INSTALL_LIBDIR}")
        set(HTMLAYOUT_PC_PREFIX "${CMAKE_INSTALL_PREFIX}")
        set(HTMLAYOUT_PC_LIBDIR "${CMAKE_INSTALL_LIBDIR}")
    else()
        # Any absolute root works for the relative walk ("/" is not one on Windows).
        set(_hl_pc_root "${PROJECT_BINARY_DIR}/pc-root")
        file(RELATIVE_PATH _hl_pc_rel "${_hl_pc_root}/${CMAKE_INSTALL_LIBDIR}/pkgconfig" "${_hl_pc_root}")
        string(REGEX REPLACE "/$" "" _hl_pc_rel "${_hl_pc_rel}")
        set(HTMLAYOUT_PC_PREFIX "\${pcfiledir}/${_hl_pc_rel}")
        set(HTMLAYOUT_PC_LIBDIR "\${prefix}/${CMAKE_INSTALL_LIBDIR}")
    endif()
    if(IS_ABSOLUTE "${CMAKE_INSTALL_INCLUDEDIR}")
        set(HTMLAYOUT_PC_INCLUDEDIR "${CMAKE_INSTALL_INCLUDEDIR}")
    else()
        set(HTMLAYOUT_PC_INCLUDEDIR "\${prefix}/${CMAKE_INSTALL_INCLUDEDIR}")
    endif()
    set(HTMLAYOUT_PC_LIBS_PRIVATE "")
    if(APPLE)
        set(HTMLAYOUT_PC_LIBS_PRIVATE "-lc++")
    elseif(UNIX)
        set(HTMLAYOUT_PC_LIBS_PRIVATE "-lstdc++ -lm")
    endif()
    configure_file(
        "${PROJECT_SOURCE_DIR}/cmake/htmlayout.pc.in"
        "${PROJECT_BINARY_DIR}/htmlayout.pc"
        @ONLY)
    install(FILES "${PROJECT_BINARY_DIR}/htmlayout.pc"
        DESTINATION "${CMAKE_INSTALL_LIBDIR}/pkgconfig")
endif()
