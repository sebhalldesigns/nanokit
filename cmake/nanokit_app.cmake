# nanokit_add_app(<target> UI <dir> [ENTRY <page>] SOURCES <files...>)
#
# Builds an app for the current platform from one HTML/CSS/JS UI folder plus C sources that define
# nk_app_def() (see include/nk_app.h):
#   desktop:     <target> executable with UI embedded (no runtime file access), wgpu dll next to it,
#                GUI subsystem on Windows. Output: ${CMAKE_BINARY_DIR}/bin.
#   Emscripten:  WASM module + static site (UI, glue, wasm) in ${CMAKE_BINARY_DIR}/www.
# UI is relative to the calling CMakeLists.txt; ENTRY defaults to index.html.
# The app's sources can include "<anything>" relative to the calling project's root.
include_guard(GLOBAL)

# Web: wasm linear memory is fixed, so an app with large static data (e.g. a solver's scratch) raises this
# before nanokit_add_app(). Default 1 MiB.
if(NOT NK_WEB_INITIAL_MEMORY)
    set(NK_WEB_INITIAL_MEMORY 1048576)
endif()

function(nanokit_add_app target)
    cmake_parse_arguments(A "" "UI;ENTRY" "SOURCES" ${ARGN})
    if(NOT A_UI OR NOT A_SOURCES)
        message(FATAL_ERROR "nanokit_add_app(<target> UI <dir> [ENTRY <page>] SOURCES <files...>)")
    endif()
    if(NOT A_ENTRY)
        set(A_ENTRY index.html)
    endif()
    cmake_path(ABSOLUTE_PATH A_UI BASE_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR} NORMALIZE)
    if(NOT EXISTS ${A_UI}/${A_ENTRY})
        message(FATAL_ERROR "nanokit_add_app: ${A_UI}/${A_ENTRY} does not exist")
    endif()

    add_executable(${target} ${A_SOURCES})
    target_include_directories(${target} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    set_target_properties(${target} PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED ON
        RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)

    if(EMSCRIPTEN)
        target_link_libraries(${target} PRIVATE nanokit_web)
        set_target_properties(${target} PROPERTIES OUTPUT_NAME nanokit_app SUFFIX ".js")
        target_compile_options(${target} PRIVATE -Oz)
        target_link_options(${target} PRIVATE
            -Oz --no-entry
            -sMODULARIZE=1 -sEXPORT_NAME=NanokitApp -sENVIRONMENT=web
            -sNO_FILESYSTEM=1 -sMALLOC=emmalloc -sSTACK_SIZE=65536 -sINITIAL_MEMORY=${NK_WEB_INITIAL_MEMORY}
            -sEXPORTED_RUNTIME_METHODS=ccall
            -sEXPORTED_FUNCTIONS=_nk_web_app_init,_nk_web_call,_nk_web_result)
        add_custom_target(${target}_site ALL
            COMMAND ${CMAKE_COMMAND}
                -DAPP_DIR=${A_UI} -DENTRY=${A_ENTRY}
                -DWEB_DIR=${NANOKIT_DIR}/web
                -DBIN_DIR=$<TARGET_FILE_DIR:${target}> -DOUT_DIR=${CMAKE_BINARY_DIR}/www
                -P ${NANOKIT_DIR}/cmake/web_site.cmake
            DEPENDS ${target}
            COMMENT "Assembling www/")
        return()
    endif()

    if(NOT WIN32)
        message(FATAL_ERROR "nanokit_add_app: only Windows desktop and Emscripten are supported so far")
    endif()
    target_link_libraries(${target} PRIVATE nanokit_host)
    # Entry page name for the host (the host reads it as `nk_app_entry`).
    file(CONFIGURE OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/${target}_entry.c
        CONTENT "const char *const nk_app_entry = \"${A_ENTRY}\";\n")
    target_sources(${target} PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/${target}_entry.c)
    nk_embed_resources(${target} NAME app_res DIR ${A_UI})
    target_link_options(${target} PRIVATE /SUBSYSTEM:WINDOWS /ENTRY:mainCRTStartup)
    add_custom_command(TARGET ${target} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different ${NK_WGPU_DLL} $<TARGET_FILE_DIR:${target}>)
endfunction()
