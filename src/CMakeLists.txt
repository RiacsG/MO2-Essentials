cmake_minimum_required(VERSION 3.30)

add_library(SubSeparator SHARED)

# 2026-12-15: keep the linker PDB reference independent of the build machine.
# The actual PDB and diagnostic instrumentation remain unchanged.
if(MSVC)
    target_link_options(SubSeparator PRIVATE "/PDBALTPATH:SubSeparator.pdb")
endif()

option(MO2_ESSENTIALS_DIAGNOSTIC "Enable MO2 Essentials operation tracing" OFF)
# Generate a configuration header instead of adding another compiler macro
# to a target that reuses the native modorganizer precompiled header.
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/mo2_essentials_diagnostic_config.h"
    CONTENT "#pragma once\n#cmakedefine MO2_ESSENTIALS_DIAGNOSTIC 1\n" @ONLY)
target_include_directories(SubSeparator PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")

# Embed the same revision used by the backup BAT.
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/REVISION.txt")
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/REVISION.txt" MO2_ESSENTIALS_REVISION)
string(STRIP "${MO2_ESSENTIALS_REVISION}" MO2_ESSENTIALS_REVISION)
if(NOT MO2_ESSENTIALS_REVISION MATCHES "^[0-9][0-9A-Za-z.]*$")
    message(FATAL_ERROR "Invalid MO2 Essentials revision identifier")
endif()
target_compile_definitions(SubSeparator PRIVATE MO2_ESSENTIALS_REVISION="${MO2_ESSENTIALS_REVISION}")
set_target_properties(SubSeparator
    PROPERTIES
        CXX_STANDARD 20
)
target_link_libraries(SubSeparator PRIVATE modorganizer)
target_precompile_headers(SubSeparator REUSE_FROM modorganizer)
target_include_directories(
    SubSeparator
    PUBLIC ${CMAKE_CURRENT_LIST_DIR}
    PRIVATE
        $<TARGET_PROPERTY:modorganizer,PUBLIC_INCLUDE_DIRECTORIES>
)
target_compile_options(
    SubSeparator
    PRIVATE
        /bigobj # increase number of sections in .obj file
        /W4     # level 4 warnings
        /WX     # treat all compiler warnings as errors
        /wd4201 # nonstandard extension used: nameless struct/union
        /wd4458 # declaration of 'identifier' hides class member
)

mo2_configure_plugin(
    SubSeparator
    WARNINGS OFF
    PRIVATE_DEPENDS
        uibase
        Qt::Widgets boost
)
