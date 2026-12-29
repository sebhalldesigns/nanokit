# nk_embed_resources(<target> NAME <c_symbol> DIR <dir>)
# Compiles every file under DIR into <target> as `const nk_resource_t NAME[]` (+ NAME_count),
# readable with no file I/O at runtime (see nk_set_resources / nk_resource in nanokit.h).
# Rebuilds when any file changes; new/removed files are picked up on the next configure.
function(nk_embed_resources target)
    cmake_parse_arguments(E "" "NAME;DIR" "" ${ARGN})
    file(GLOB_RECURSE _files CONFIGURE_DEPENDS ${E_DIR}/*)
    set(_list ${CMAKE_CURRENT_BINARY_DIR}/${target}_${E_NAME}.list)
    string(REPLACE ";" "\n" _text "${_files}")
    file(WRITE ${_list}.tmp "${_text}\n")
    execute_process(COMMAND ${CMAKE_COMMAND} -E copy_if_different ${_list}.tmp ${_list})
    set(_out ${CMAKE_CURRENT_BINARY_DIR}/${target}_${E_NAME}.c)
    add_custom_command(OUTPUT ${_out}
        COMMAND $<TARGET_FILE:nk_embed> ${_out} ${E_NAME} ${E_DIR} ${_list}
        DEPENDS nk_embed ${_files} ${_list}
        COMMENT "Embedding ${E_DIR} -> ${E_NAME}")
    target_sources(${target} PRIVATE ${_out})
endfunction()
