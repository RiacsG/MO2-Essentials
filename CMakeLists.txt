cmake_minimum_required(VERSION 3.30)

project(mo2-subseparator VERSION 0.3.2)

include(FetchContent)
FetchContent_Populate(
    boost
    URL https://github.com/ModOrganizer2/mob/releases/download/2.5-dependencies/boost_prebuilt_1_85_0.7z
)
set(BOOST_ROOT ${boost_SOURCE_DIR})
FetchContent_Populate(
    mo2
    URL https://github.com/ModOrganizer2/modorganizer/releases/download/v2.5.2/Mod.Organizer-2.5.2-src.7z
    PATCH_COMMAND git apply --ignore-space-change --ignore-whitespace
        ${CMAKE_CURRENT_LIST_DIR}/diff/modlistbypriorityproxy.h.diff
        ${CMAKE_CURRENT_LIST_DIR}/diff/modlistview.h.diff
        ${CMAKE_CURRENT_LIST_DIR}/diff/modlistviewactions.h.diff
)
FetchContent_Populate(
    mo2_uibase
    URL https://github.com/ModOrganizer2/modorganizer/releases/download/v2.5.2/Mod.Organizer-2.5.2-uibase.7z
)
FetchContent_Populate(
    usvfs
    GIT_REPOSITORY https://github.com/ModOrganizer2/usvfs
    GIT_TAG v0.5.6.2
)

include(${mo2_SOURCE_DIR}/cmake_common/mo2.cmake)

add_library(uibase SHARED IMPORTED)
    set_target_properties(uibase
        PROPERTIES
            IMPORTED_IMPLIB ${mo2_uibase_SOURCE_DIR}/uibase.lib
    )
    mo2_add_dependencies(uibase INTERFACE Qt::Widgets Qt::Network Qt::QuickWidgets)
    target_include_directories(uibase INTERFACE ${mo2_uibase_SOURCE_DIR} ${mo2_uibase_SOURCE_DIR}/game_features)

add_subdirectory(modorganizer)
add_subdirectory(src)
