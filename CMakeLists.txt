cmake_minimum_required(VERSION 3.20)
project(beyond-evo VERSION 1.0.0 LANGUAGES CXX)

# ── C++17, Windows only ──────────────────────────────────────────────────────
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT WIN32)
    message(FATAL_ERROR "BEYOND-EVO targets Windows only.")
endif()

# ── Global compile definitions ───────────────────────────────────────────────
add_compile_definitions(UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)

# ── External dependencies ────────────────────────────────────────────────────

# fmt — header-only / compiled library
set(FMT_INSTALL OFF CACHE BOOL "" FORCE)
add_subdirectory(external/fmt EXCLUDE_FROM_ALL)

# MinHook — static lib
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
add_subdirectory(external/minhook EXCLUDE_FROM_ALL)

# DirectX-Headers — header-only imported target
add_subdirectory(external/DirectX-Headers EXCLUDE_FROM_ALL)

# OpenXR-SDK — we only need the headers + loader; disable everything else
set(BUILD_TESTS        OFF CACHE BOOL "" FORCE)
set(BUILD_CONFORMANCE_TESTS OFF CACHE BOOL "" FORCE)
set(BUILD_API_LAYERS   OFF CACHE BOOL "" FORCE)
set(DYNAMIC_LOADER     OFF CACHE BOOL "" FORCE)
add_subdirectory(external/OpenXR-SDK EXCLUDE_FROM_ALL)

# ── DXC shader compiler (optional — used by add_custom_command in task 5) ────
find_program(DXC_EXECUTABLE dxc HINTS
    "$ENV{VULKAN_SDK}/Bin"
    "C:/Program Files (x86)/Windows Kits/10/bin/10.0.22621.0/x64"
    "C:/Program Files/Microsoft DirectX Shader Compiler"
)
if(DXC_EXECUTABLE)
    message(STATUS "DXC found: ${DXC_EXECUTABLE}")
else()
    message(WARNING "DXC not found — HLSL shaders will not be compiled automatically.")
endif()

# ── HLSL shader compilation (Task 5.5 / 5.13) ────────────────────────────────
set(SHADER_OUTPUT_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated")
file(MAKE_DIRECTORY "${SHADER_OUTPUT_DIR}")

set(FOVEATION_HLSL "${CMAKE_CURRENT_SOURCE_DIR}/shaders/Foveation_Shader.hlsl")
set(FOVEATION_CSO  "${SHADER_OUTPUT_DIR}/Foveation_Shader.cso")
set(FOVEATION_HDR  "${SHADER_OUTPUT_DIR}/Foveation_Shader.h")
set(HEATMAP_HLSL   "${CMAKE_CURRENT_SOURCE_DIR}/shaders/Heatmap_Overlay.hlsl")
set(HEATMAP_CSO    "${SHADER_OUTPUT_DIR}/Heatmap_Overlay.cso")
set(HEATMAP_HDR    "${SHADER_OUTPUT_DIR}/Heatmap_Overlay.h")

if(DXC_EXECUTABLE)

    add_custom_command(
        OUTPUT  "${FOVEATION_CSO}"
        COMMAND "${DXC_EXECUTABLE}" -T cs_6_0 -E CSMain -Fo "${FOVEATION_CSO}" "${FOVEATION_HLSL}"
        DEPENDS "${FOVEATION_HLSL}"
        COMMENT "Compiling Foveation_Shader.hlsl → Foveation_Shader.cso"
        VERBATIM
    )

    add_custom_command(
        OUTPUT  "${FOVEATION_HDR}"
        COMMAND "${CMAKE_COMMAND}"
            -DINPUT_FILE=${FOVEATION_CSO}
            -DOUTPUT_FILE=${FOVEATION_HDR}
            -DARRAY_NAME=g_Foveation_Shader_cso
            -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/cso_to_header.cmake"
        DEPENDS "${FOVEATION_CSO}" "${CMAKE_CURRENT_SOURCE_DIR}/cmake/cso_to_header.cmake"
        COMMENT "Embedding Foveation_Shader.cso → Foveation_Shader.h"
        VERBATIM
    )

    # Heatmap_Overlay.hlsl → Heatmap_Overlay.cso → Heatmap_Overlay.h
    add_custom_command(
        OUTPUT  "${HEATMAP_CSO}"
        COMMAND "${DXC_EXECUTABLE}" -T cs_6_0 -E CSMain -Fo "${HEATMAP_CSO}" "${HEATMAP_HLSL}"
        DEPENDS "${HEATMAP_HLSL}"
        COMMENT "Compiling Heatmap_Overlay.hlsl → Heatmap_Overlay.cso"
        VERBATIM
    )

    add_custom_command(
        OUTPUT  "${HEATMAP_HDR}"
        COMMAND "${CMAKE_COMMAND}"
            -DINPUT_FILE=${HEATMAP_CSO}
            -DOUTPUT_FILE=${HEATMAP_HDR}
            -DARRAY_NAME=g_Heatmap_Overlay_cso
            -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/cso_to_header.cmake"
        DEPENDS "${HEATMAP_CSO}" "${CMAKE_CURRENT_SOURCE_DIR}/cmake/cso_to_header.cmake"
        COMMENT "Embedding Heatmap_Overlay.cso → Heatmap_Overlay.h"
        VERBATIM
    )

    # Custom target to drive shader compilation
    add_custom_target(compile_shaders DEPENDS "${FOVEATION_HDR}" "${HEATMAP_HDR}")
else()
    # Create stub headers so the build doesn't fail without DXC
    file(WRITE "${FOVEATION_HDR}" "#pragma once\nstatic const unsigned char g_Foveation_Shader_cso[] = {0};\nstatic const size_t g_Foveation_Shader_cso_size = 0;\n")
    file(WRITE "${HEATMAP_HDR}" "#pragma once\nstatic const unsigned char g_Heatmap_Overlay_cso[] = {0};\nstatic const size_t g_Heatmap_Overlay_cso_size = 0;\n")
    add_custom_target(compile_shaders)
endif()

# ── beyond-evo DLL ───────────────────────────────────────────────────────────
file(GLOB_RECURSE BEYOND_EVO_SOURCES CONFIGURE_DEPENDS
    "src/*.cpp"
    "src/*.c"
)

add_library(beyond-evo SHARED ${BEYOND_EVO_SOURCES})

target_include_directories(beyond-evo PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${SHADER_OUTPUT_DIR}"
)

add_dependencies(beyond-evo compile_shaders)

target_compile_definitions(beyond-evo PRIVATE
    BEYOND_EVO_VERSION_STRING="1.0.0"
)

target_link_libraries(beyond-evo PRIVATE
    fmt::fmt
    minhook
    Microsoft::DirectX-Headers
    openxr_loader
    d3d12
    dxgi
    dxguid
)

# Ensure the DLL exports a clean name (no "lib" prefix on Windows)
set_target_properties(beyond-evo PROPERTIES
    PREFIX ""
    OUTPUT_NAME "beyond-evo"
)

# ── Tests executable ─────────────────────────────────────────────────────────
include(CTest)
enable_testing()

# RapidCheck — fetched via FetchContent if not present as a submodule
include(FetchContent)

FetchContent_Declare(
    rapidcheck
    GIT_REPOSITORY https://github.com/emil-e/rapidcheck.git
    GIT_TAG        master
    GIT_SHALLOW    TRUE
)
set(RC_ENABLE_GTEST ON CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(rapidcheck)

# GoogleTest — also fetched
FetchContent_Declare(
    googletest
    GIT_REPOSITORY https://github.com/google/googletest.git
    GIT_TAG        v1.14.0
    GIT_SHALLOW    TRUE
)
set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(googletest)

file(GLOB_RECURSE TEST_SOURCES CONFIGURE_DEPENDS "tests/*.cpp")

add_executable(beyond-evo-tests ${TEST_SOURCES} ${BEYOND_EVO_SOURCES})

target_include_directories(beyond-evo-tests PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${SHADER_OUTPUT_DIR}"
)

add_dependencies(beyond-evo-tests compile_shaders)

target_compile_definitions(beyond-evo-tests PRIVATE
    BEYOND_EVO_VERSION_STRING="1.0.0"
)

target_link_libraries(beyond-evo-tests PRIVATE
    fmt::fmt
    minhook
    Microsoft::DirectX-Headers
    openxr_loader
    rapidcheck
    rapidcheck_gtest
    GTest::gtest_main
    d3d12
    dxgi
    dxguid
)

include(GoogleTest)
gtest_discover_tests(beyond-evo-tests)
