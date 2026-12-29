# nanokit: HTML/CSS/JS UI toolkit for web + native desktop apps from one codebase.
# Standalone:  cmake --preset win-clangcl ; cmake --build --preset win-clangcl   (macOS: mac, iOS simulator: ios-sim)
# As a subproject:  add_subdirectory(libs/nanokit)  then  nanokit_add_app(...)  (see cmake/nanokit_app.cmake)
cmake_minimum_required(VERSION 3.25)
project(nanokit C CXX)

# Cache (internal) so nanokit_add_app() sees it from the parent project's scope too.
set(NANOKIT_DIR ${CMAKE_CURRENT_LIST_DIR} CACHE INTERNAL "nanokit source dir")
option(NANOKIT_BUILD_EXAMPLES "Build the demo app, gpu_demo and the checks" ${PROJECT_IS_TOP_LEVEL})

if(PROJECT_IS_TOP_LEVEL)
    set(CMAKE_C_STANDARD 11)
    set(CMAKE_C_STANDARD_REQUIRED ON)
    set(CMAKE_CXX_STANDARD 20)
    set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
endif()

include(${NANOKIT_DIR}/cmake/embed.cmake)
include(${NANOKIT_DIR}/cmake/nanokit_app.cmake)

if(EMSCRIPTEN)
    # Web: the browser renders the UI itself; only the JS-bridge half of nanokit is built.
    add_library(nanokit_web STATIC web/nk_web.c web/nk_web_app.c)
    target_include_directories(nanokit_web PUBLIC ${NANOKIT_DIR}/include ${NANOKIT_DIR}/thirdparty/nanovg)   # nanokit.h pulls nanovg.h
    if(NANOKIT_BUILD_EXAMPLES)
        nanokit_add_app(nk_demo UI examples/pages ENTRY testpage.html SOURCES examples/demo_app.c)
    endif()
    return()
endif()

add_subdirectory(thirdparty)
if(CMAKE_CROSSCOMPILING AND NOT CMAKE_HOST_SYSTEM_NAME STREQUAL CMAKE_SYSTEM_NAME)
    # The embed tool runs at build time, so it must be a host binary: compile it at configure
    # time with the host compiler (iOS from macOS: xcrun's macOS clang; override -DNK_HOST_CC=...).
    if(NOT NK_HOST_CC)
        set(NK_HOST_CC xcrun --sdk macosx clang)
    endif()
    set(_nk_embed_exe ${CMAKE_BINARY_DIR}/host-tools/nk_embed)
    file(MAKE_DIRECTORY ${CMAKE_BINARY_DIR}/host-tools)
    execute_process(COMMAND ${NK_HOST_CC} -O2 -o ${_nk_embed_exe} ${NANOKIT_DIR}/tools/embed/embed.c
        RESULT_VARIABLE _rc)
    if(NOT _rc EQUAL 0)
        message(FATAL_ERROR "building the host nk_embed tool failed (${_rc}); set NK_HOST_CC")
    endif()
    add_executable(nk_embed IMPORTED GLOBAL)
    set_target_properties(nk_embed PROPERTIES IMPORTED_LOCATION ${_nk_embed_exe})
else()
    add_executable(nk_embed tools/embed/embed.c)
    target_compile_definitions(nk_embed PRIVATE _CRT_SECURE_NO_WARNINGS)
endif()

file(GLOB_RECURSE NK_SRC CONFIGURE_DEPENDS src/*.c src/*.cpp)
add_library(nanokit STATIC ${NK_SRC})
target_include_directories(nanokit PUBLIC ${NANOKIT_DIR}/src ${NANOKIT_DIR}/include)
target_link_libraries(nanokit PUBLIC nanovg yoga wgpu SDL3::SDL3 quickjs)
target_compile_definitions(nanokit PUBLIC _CRT_SECURE_NO_WARNINGS)
set_target_properties(nanokit PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED ON)

# Built-in font (Inter): compiled into the library, no runtime file access.
nk_embed_resources(nanokit NAME nk_font_res DIR ${NANOKIT_DIR}/thirdparty/inter)
# Phosphor icon fonts (Light, Fill) and their name table.
nk_embed_resources(nanokit NAME nk_icon_res DIR ${NANOKIT_DIR}/thirdparty/phosphor)

# Generic desktop host: provides main() and drives the app's nk_app_def_t (see nk_app.h).
if(WIN32)
    add_library(nanokit_host STATIC host/nk_host_desktop.c host/nk_window_win.c host/nk_input.c host/nk_post.c)
    target_link_libraries(nanokit_host PUBLIC nanokit)
    set_target_properties(nanokit_host PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED ON)
elseif(APPLE AND NOT IOS)
    enable_language(OBJC)
    add_library(nanokit_host STATIC host/nk_host_desktop.c host/nk_window_mac.m host/nk_input.c host/nk_post.c)
    set_source_files_properties(host/nk_window_mac.m PROPERTIES COMPILE_OPTIONS -fobjc-arc)
    target_link_libraries(nanokit_host PUBLIC nanokit "-framework AppKit" "-framework QuartzCore")
    set_target_properties(nanokit_host PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED ON)
elseif(IOS)
    enable_language(OBJC)
    add_library(nanokit_host STATIC host/nk_host_ios.c host/nk_input.c host/nk_post.c host/nk_scroll_ios.m host/nk_text_ios.m host/nk_orient_ios.m)
    set_source_files_properties(host/nk_scroll_ios.m host/nk_text_ios.m host/nk_orient_ios.m PROPERTIES COMPILE_OPTIONS -fobjc-arc)
    target_link_libraries(nanokit_host PUBLIC "-framework UIKit" "-framework CoreText")
    target_link_libraries(nanokit_host PUBLIC nanokit)
    set_target_properties(nanokit_host PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED ON)
endif()

if(NANOKIT_BUILD_EXAMPLES AND NOT IOS)   # these are command line programs
    # One-off checks: not part of `all`; build with --target <name>.
    file(GLOB NK_CHECKS CONFIGURE_DEPENDS checks/*.c)
    foreach(c ${NK_CHECKS})
        get_filename_component(n ${c} NAME_WE)
        add_executable(${n} EXCLUDE_FROM_ALL ${c})
        target_link_libraries(${n} PRIVATE nanokit)
        if(n STREQUAL "input_check")
            target_sources(${n} PRIVATE host/nk_input.c)     # part of the host, not of the library
            target_include_directories(${n} PRIVATE host)
        endif()
        nk_copy_wgpu_dll(${n})
    endforeach()

    add_executable(gpu_demo examples/gpu_demo.c)
    target_link_libraries(gpu_demo PRIVATE nanokit)
    nk_copy_wgpu_dll(gpu_demo)
endif()
if(NANOKIT_BUILD_EXAMPLES)
    # The demo app (testpage, gallery, viewport with a spinning WebGPU cube).
    nanokit_add_app(nk_demo UI examples/pages ENTRY testpage.html SOURCES examples/demo_app.c examples/cube.c)

    # A 3D scene drawn straight into the window, under an HTML panel. (On the web the page has no such window.)
    if(NOT EMSCRIPTEN)
        nanokit_add_app(nk_scene UI examples/scene DISPLAY_NAME "nanokit scene" PLIST_EXTRA examples/scene-Info.plist.in SOURCES examples/scene.c)
        if(NANOKIT_AUDIO)
            target_compile_definitions(nk_scene PRIVATE SCENE_AUDIO=1)
        endif()
    endif()
endif()
