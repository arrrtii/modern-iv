cmake_minimum_required(VERSION 3.20)
project(modern-iv VERSION 0.1.0 LANGUAGES CXX)

if(NOT CMAKE_SIZEOF_VOID_P EQUAL 4)
    message(FATAL_ERROR "modern-iv MUST be built as 32-bit x86 (Win32) for GTAIV.exe! Configure with: cmake -B build -A Win32")
endif()

option(MODERN_IV_BUILD_TESTS "Build standalone d3d9.dll smoke test" OFF)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Static CRT (/MT) so d3d9.dll has zero external VC++ runtime DLL dependencies
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

add_library(modern_iv SHARED
    src/dllmain.cpp
    src/exports.def
    src/version.rc
    src/core/config.cpp
    src/core/frame_pacer.cpp
    src/core/log.cpp
    src/core/engine_probe.cpp
    src/core/intro_skip.cpp
    src/engine/render_phases.cpp
    src/telemetry/profiler.cpp
    src/renderer/sys_d3d9.cpp
    src/renderer/d3d9_buffer_pool.cpp
    src/renderer/d3d9_proxy_d3d.cpp
    src/renderer/d3d9_proxy_device.cpp
)

set_target_properties(modern_iv PROPERTIES
    OUTPUT_NAME "d3d9"
    PREFIX ""
    SUFFIX ".dll"
)

target_include_directories(modern_iv PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)

target_compile_definitions(modern_iv PRIVATE
    WIN32_LEAN_AND_MEAN
    NOMINMAX
    _CRT_SECURE_NO_WARNINGS
    _WIN32_WINNT=0x0601
)

if(MSVC)
    target_compile_options(modern_iv PRIVATE
        /W4
        /wd4100
        /arch:SSE2
        /MP
        /hotpatch
        $<$<CONFIG:Release>:/O2>
        $<$<CONFIG:Release>:/Oi>
        $<$<CONFIG:Release>:/GL>
    )
    target_link_options(modern_iv PRIVATE
        /FUNCTIONPADMIN:5
        $<$<CONFIG:Release>:/LTCG>
        $<$<CONFIG:Release>:/OPT:REF>
        $<$<CONFIG:Release>:/OPT:ICF>
    )
endif()

target_link_libraries(modern_iv PRIVATE
    version
    psapi
    shell32
    winmm
)

if(MODERN_IV_BUILD_TESTS)
    add_executable(modern_iv_smoke_test
        tests/smoke_test.cpp
    )
    target_compile_definitions(modern_iv_smoke_test PRIVATE
        WIN32_LEAN_AND_MEAN
        NOMINMAX
    )
    if(MSVC)
        target_compile_options(modern_iv_smoke_test PRIVATE /W4 /wd4100 /arch:SSE2)
    endif()
endif()
