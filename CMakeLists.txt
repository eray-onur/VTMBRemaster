cmake_minimum_required(VERSION 3.25)

project(OpenBL
    VERSION 0.0.1
    DESCRIPTION "Open-source engine reimplementation compatible with Bloodlines game data"
    LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
# No C++20 modules are used; scanning for them makes Ninja see a cycle in SDL's precompiled header.
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)

if(NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
    message(FATAL_ERROR "OpenBL is 64-bit only.")
endif()

option(OPENBL_BUILD_TESTS "Build unit tests" ON)
option(OPENBL_BUILD_TOOLS "Build command-line tools" ON)
option(OPENBL_BUILD_GAME "Build the renderer and the game (VTMBRemastered) (fetches SDL3, Vulkan headers, glslang, ...)" ON)
option(OPENBL_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" OFF)

# The release preset (RelWithDebInfo) inlines with MSVC as Release does:
# CMake's /Ob1 inlines only what is marked inline, which leaves std::min,
# std::max and small helpers as calls in hot loops; /Ob2 made frames 9-13%
# shorter on la_hub_1 and ch_hub_1 (docs/ARCHITECTURE.md, decision 9).
# Set here, not in the preset, so build folders made before take it too.
if(MSVC)
    foreach(lang C CXX)
        string(REPLACE "/Ob1" "/Ob2" CMAKE_${lang}_FLAGS_RELWITHDEBINFO "${CMAKE_${lang}_FLAGS_RELWITHDEBINFO}")
    endforeach()
endif()

# Shared compile options for all first-party targets.
add_library(openbl_options INTERFACE)
if(MSVC)
    target_compile_options(openbl_options INTERFACE /W4 /permissive- /utf-8 /Zc:__cplusplus)
    target_compile_definitions(openbl_options INTERFACE NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
    # Control Flow Guard: first-party code emits a check before each indirect
    # call, and the executables that link it are marked CFG-enabled (alongside
    # the ASLR and DEP the toolchain sets by default). Defence in depth for a
    # program that parses untrusted maps, models, textures and saves from mods.
    # /guard:cf is the compiler flag, /GUARD:CF the linker's; a static library
    # ignores the link option, so only the executables are marked.
    target_compile_options(openbl_options INTERFACE /guard:cf)
    target_link_options(openbl_options INTERFACE /GUARD:CF)
    if(OPENBL_WARNINGS_AS_ERRORS)
        target_compile_options(openbl_options INTERFACE /WX)
    endif()
else()
    target_compile_options(openbl_options INTERFACE -Wall -Wextra -Wpedantic -Wconversion -Wshadow)
    if(OPENBL_WARNINGS_AS_ERRORS)
        target_compile_options(openbl_options INTERFACE -Werror)
    endif()
endif()

include(cmake/Dependencies.cmake)
include(cmake/Python21.cmake)
include(cmake/Shaders.cmake)

add_subdirectory(src)

if(OPENBL_BUILD_TOOLS)
    add_subdirectory(tools)
endif()

if(OPENBL_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
