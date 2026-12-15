cmake_minimum_required(VERSION 3.30)

add_library(modorganizer STATIC mo.cpp)
target_precompile_headers(
    modorganizer
    PUBLIC mo.h
)
target_include_directories(
    modorganizer
    PUBLIC
        ${CMAKE_CURRENT_LIST_DIR}
        ${mo2_SOURCE_DIR}/modorganizer/src
        ${mo2_SOURCE_DIR}/modorganizer/src/shared
        ${mo2_SOURCE_DIR}/archive/src
        ${mo2_SOURCE_DIR}/bsatk/src
        ${mo2_SOURCE_DIR}/githubpp/src
        ${mo2_SOURCE_DIR}/lootcli/include
        ${usvfs_SOURCE_DIR}/include/usvfs
)
target_sources(
    modorganizer
    PRIVATE
        ${mo2_SOURCE_DIR}/modorganizer/src/modelutils.cpp
)
target_compile_options(
    modorganizer
    PRIVATE
        /bigobj # increase number of sections in .obj file
        /W4     # level 4 warnings
        /WX     # treat all compiler warnings as errors
        /wd4201 # nonstandard extension used: nameless struct/union
        /wd4458 # declaration of 'identifier' hides class member

        /wd4100
        /wd4267
)

mo2_configure_target(
    modorganizer
    WARNINGS OFF
    TRANSLATIONS OFF
    PRIVATE_DEPENDS
        uibase
        Qt::Widgets boost
)
