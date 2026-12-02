# Builds the Jolt bridge the Go server links against:
#   server/libs/libhaki_physics.a  (this bridge)
#   server/libs/libJolt.a          (Jolt v5.3.0, same version and options as the engine)
#
# Usually run through ../build.sh. Reuses the engine's downloaded Jolt sources when present.
cmake_minimum_required(VERSION 3.16)
project(haki_physics LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

set(HAKI_SERVER_LIBS "${CMAKE_CURRENT_SOURCE_DIR}/../libs")
set(ENGINE_JOLT_SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/../../build/_deps/joltphysics-src")
if(EXISTS "${ENGINE_JOLT_SOURCE}/Jolt/Jolt.h" AND NOT DEFINED FETCHCONTENT_SOURCE_DIR_JOLTPHYSICS)
    set(FETCHCONTENT_SOURCE_DIR_JOLTPHYSICS "${ENGINE_JOLT_SOURCE}")
endif()

include(FetchContent)
FetchContent_Declare(
    JoltPhysics
    GIT_REPOSITORY https://github.com/jrouwe/JoltPhysics.git
    GIT_TAG        v5.3.0
    SOURCE_SUBDIR  Build
)
# Same simulation-relevant options as the engine (CMakeLists.txt, "Jolt Physics").
set(CPP_RTTI_ENABLED ON CACHE INTERNAL "")
set(CPP_EXCEPTIONS_ENABLED ON CACHE INTERNAL "")
set(OVERRIDE_CXX_FLAGS OFF CACHE INTERNAL "")
set(INTERPROCEDURAL_OPTIMIZATION OFF CACHE INTERNAL "")
set(ENABLE_ALL_WARNINGS OFF CACHE INTERNAL "")
set(DOUBLE_PRECISION OFF CACHE INTERNAL "")
set(TARGET_UNIT_TESTS OFF CACHE INTERNAL "")
set(TARGET_HELLO_WORLD OFF CACHE INTERNAL "")
set(TARGET_PERFORMANCE_TEST OFF CACHE INTERNAL "")
set(TARGET_SAMPLES OFF CACHE INTERNAL "")
set(TARGET_VIEWER OFF CACHE INTERNAL "")
# Server-only: no debug drawing or profiler (they don't change the simulation).
set(DEBUG_RENDERER_IN_DEBUG_AND_RELEASE OFF CACHE INTERNAL "")
set(PROFILER_IN_DEBUG_AND_RELEASE OFF CACHE INTERNAL "")
set(ENABLE_INSTALL OFF CACHE INTERNAL "")
set(GENERATE_DEBUG_SYMBOLS OFF CACHE INTERNAL "")
FetchContent_MakeAvailable(JoltPhysics)

add_library(haki_physics STATIC
    haki_physics.cpp
    character.cpp
    layers.cpp
    shapes.cpp
)
target_include_directories(haki_physics PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(haki_physics PUBLIC Jolt)

set_target_properties(haki_physics Jolt PROPERTIES ARCHIVE_OUTPUT_DIRECTORY "${HAKI_SERVER_LIBS}")
