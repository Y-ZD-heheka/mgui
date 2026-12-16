cmake_minimum_required(VERSION 3.20)
project(mgui VERSION 0.1.0 LANGUAGES CXX)

if(NOT CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
    message(WARNING "MGUI is developed and tested against clang-cl. "
        "Other compilers may work but are not guaranteed.")
endif()

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(MGUI_BUILD_TESTS "Build MGUI unit tests" ${PROJECT_IS_TOP_LEVEL})
option(MGUI_BUILD_EXAMPLES "Build MGUI example applications" ${PROJECT_IS_TOP_LEVEL})
option(MGUI_ENABLE_ASAN "Build with AddressSanitizer (clang-cl only)" OFF)

if(MGUI_ENABLE_ASAN)
    # clang's Windows ASan rejects the debug CRT ("-MDd not allowed with
    # -fsanitize=address"): force the shared release runtime for every target
    # in the tree, including the FetchContent'd googletest, so no debug/release
    # CRT is ever mixed. Debug info and -O0 are kept; only the CRT flavor
    # changes. Must be set before any target is created.
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreadedDLL")
endif()

# ---------------------------------------------------------------------------
# Dependencies (fetched at configure time; set HTTPS_PROXY if needed)
# ---------------------------------------------------------------------------
include(FetchContent)

if(MGUI_BUILD_TESTS)
    set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
    FetchContent_Declare(googletest
        URL https://github.com/google/googletest/archive/refs/tags/v1.17.0.tar.gz
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
    FetchContent_MakeAvailable(googletest)

    # clang 23 enables -Wcharacter-conversion, which trips inside gtest's own
    # headers while gtest compiles with -Werror. Silence it for the dep only.
    if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        foreach(_gtgt gtest gtest_main gmock gmock_main)
            if(TARGET ${_gtgt})
                target_compile_options(${_gtgt} PRIVATE -Wno-character-conversion)
            endif()
        endforeach()
    endif()

    enable_testing()
endif()

# ---------------------------------------------------------------------------
# MGUI library
# ---------------------------------------------------------------------------
add_library(mgui
    src/platform/window_win32.cpp
    src/platform/gl_context.cpp
    src/render/font_atlas.cpp
    src/render/renderer.cpp
    src/debug/png_writer.cpp
    src/debug/debug_controller.cpp
    src/widgets/widgets.cpp
    src/widgets/spin_box.cpp
    src/widgets/components.cpp
    src/widgets/context_menu.cpp
    src/widgets/layouts.cpp
    src/app/application.cpp
    src/render/image.cpp
    src/widgets/image_view.cpp
    src/widgets/list_view.cpp
    src/widgets/tree_view.cpp
)
target_include_directories(mgui PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_compile_features(mgui PUBLIC cxx_std_23)
target_compile_definitions(mgui PUBLIC NOMINMAX WIN32_LEAN_AND_MEAN UNICODE _UNICODE)
target_link_libraries(mgui PUBLIC user32 gdi32 opengl32)

if(MSVC OR CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    target_compile_options(mgui PRIVATE /W4 /EHsc /utf-8)
endif()

# ---------------------------------------------------------------------------
# Tests
# ---------------------------------------------------------------------------
if(MGUI_BUILD_TESTS)
    add_subdirectory(tests)
endif()

# ---------------------------------------------------------------------------
# Examples
# ---------------------------------------------------------------------------
if(MGUI_BUILD_EXAMPLES)
    add_subdirectory(examples)
endif()

# ---------------------------------------------------------------------------
# AddressSanitizer (opt-in; clang-cl on Windows)
# ---------------------------------------------------------------------------
# Enabled via MGUI_ENABLE_ASAN=ON or the clang-cl-asan preset; the normal
# build is untouched while the option is OFF. Placed after the subdirectory
# calls so mgui_tests / mgui_demo already exist: every executable linking the
# instrumented mgui static lib must itself be compiled AND linked with the
# sanitizer, otherwise the link fails on unresolved __asan_* imports.
#
# Windows uses the clang ASan *dynamic* runtime
# (clang_rt.asan_dynamic-x86_64.dll from the clang resource dir, not bin/);
# it is copied next to the executables at configure time so the binaries --
# and gtest_discover_tests -- run without PATH tweaks. LeakSanitizer is not
# available on Windows; soak runs set ASAN_OPTIONS=halt_on_error=1 and do
# not rely on leak detection (see README).
# ---------------------------------------------------------------------------
if(MGUI_ENABLE_ASAN)
    if(NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        message(FATAL_ERROR
            "MGUI_ENABLE_ASAN=ON requires clang-cl: the ASan runtime ships with the clang toolchain.")
    endif()

    # Instrument every target in the tree. The MSVC STL emits ASan container
    # annotation directives (/FAILIFMISMATCH:"annotate_string=1" +
    # DEFAULTLIB:stl_asan.lib) in sanitizer-compiled TUs; mixing annotated and
    # non-annotated objects in one exe fails lld-link's mismatch check, so
    # googletest must be instrumented too.
    foreach(_mgui_asan_target mgui mgui_tests mgui_demo gtest gtest_main gmock gmock_main)
        if(TARGET ${_mgui_asan_target})
            target_compile_options(${_mgui_asan_target} PRIVATE -fsanitize=address)
            target_link_options(${_mgui_asan_target} PRIVATE -fsanitize=address)
        endif()
    endforeach()

    # CMake links executables with lld-link directly for clang-cl, which
    # ignores -fsanitize=address at link time, so the ASan runtime import libs
    # (the ones the clang-cl driver would add) must be linked explicitly.
    # They are copied to a space-free path under the binary dir to keep the
    # link line quoting trivial; the DLL additionally goes next to the
    # executables (Windows loader), so binaries -- and gtest_discover_tests --
    # run without PATH tweaks.
    get_filename_component(_mgui_clang_bin_dir "${CMAKE_CXX_COMPILER}" DIRECTORY)
    get_filename_component(_mgui_llvm_root "${_mgui_clang_bin_dir}" DIRECTORY)
    file(GLOB _mgui_asan_rt_dll
         "${_mgui_llvm_root}/lib/clang/*/lib/windows/clang_rt.asan_dynamic-x86_64.dll")
    if(_mgui_asan_rt_dll)
        list(GET _mgui_asan_rt_dll 0 _mgui_asan_rt_dll)
        get_filename_component(_mgui_asan_rt_dir "${_mgui_asan_rt_dll}" DIRECTORY)
        set(_mgui_asan_lib_dir "${CMAKE_BINARY_DIR}/asan_rt")
        file(MAKE_DIRECTORY "${_mgui_asan_lib_dir}")
        file(COPY "${_mgui_asan_rt_dir}/clang_rt.asan_dynamic-x86_64.lib"
                  "${_mgui_asan_rt_dir}/clang_rt.asan_dynamic_runtime_thunk-x86_64.lib"
                  "${_mgui_asan_rt_dll}"
             DESTINATION "${_mgui_asan_lib_dir}")
        foreach(_mgui_asan_exe mgui_tests mgui_demo)
            if(TARGET ${_mgui_asan_exe})
                target_link_libraries(${_mgui_asan_exe} PRIVATE
                    "${_mgui_asan_lib_dir}/clang_rt.asan_dynamic-x86_64.lib")
                target_link_options(${_mgui_asan_exe} PRIVATE
                    "-wholearchive:${_mgui_asan_lib_dir}/clang_rt.asan_dynamic_runtime_thunk-x86_64.lib")
            endif()
        endforeach()
        # Default single-config output layout: <subdir> sources land in
        # <binary dir>/<subdir> (neither sub-CMakeLists overrides it).
        if(TARGET mgui_tests)
            file(COPY "${_mgui_asan_lib_dir}/clang_rt.asan_dynamic-x86_64.dll"
                 DESTINATION "${CMAKE_BINARY_DIR}/tests")
        endif()
        if(TARGET mgui_demo)
            file(COPY "${_mgui_asan_lib_dir}/clang_rt.asan_dynamic-x86_64.dll"
                 DESTINATION "${CMAKE_BINARY_DIR}/examples")
        endif()
    else()
        message(WARNING
            "MGUI_ENABLE_ASAN=ON but clang_rt.asan_dynamic-x86_64.dll was not found under "
            "${_mgui_llvm_root}/lib/clang; add the DLL's directory to PATH manually before running.")
    endif()
endif()