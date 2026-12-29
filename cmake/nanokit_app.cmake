# nanokit_add_app(<target> UI <dir> [ENTRY <page>] [BUNDLE_ID id] [DISPLAY_NAME n] [VERSION v] [PLIST_EXTRA file] SOURCES <files...>)
#                  [BUNDLE_ID <id>] [DISPLAY_NAME <name>] [VERSION <x.y.z>])
#
# Builds an app for the current platform from one HTML/CSS/JS UI folder plus C sources that define
# nk_app_def() (see include/nk_app.h):
#   desktop:     <target> executable with UI embedded (no runtime file access), wgpu dll next to it,
#                GUI subsystem on Windows. Output: ${CMAKE_BINARY_DIR}/bin.
#   macOS:       <target>.app bundle (generated Info.plist, ad-hoc signed; Apple silicon) in ${CMAKE_BINARY_DIR}/bin.
#                BUNDLE_ID, DISPLAY_NAME, VERSION and PLIST_EXTRA as for iOS (NK_MAC_BUNDLE_ID instead of
#                NK_IOS_BUNDLE_ID).
#   Emscripten:  WASM module + static site (UI, glue, wasm) in ${CMAKE_BINARY_DIR}/www.
#   iOS:         <target>.app bundle (generated Info.plist: portrait, full screen, launch screen).
#                BUNDLE_ID defaults to ${NK_IOS_BUNDLE_ID} or com.example.<target>; DISPLAY_NAME to
#                the target name. Simulator builds (Ninja) are ad-hoc signed; device builds use the
#                Xcode generator with automatic signing for team ${NK_IOS_TEAM}.
#                NK_IOS_STATUS_BAR: UIStatusBarStyle (default UIStatusBarStyleLightContent).
#                NK_IOS_DEVICE_FAMILY: "1,2" (default: iPhone + iPad), "1" iPhone only, "2" iPad only.
#                NK_IOS_ORIENTATIONS: iPhone orientations (default "portrait"); NK_IOS_ORIENTATIONS_IPAD:
#                iPad orientations (default "all"). Lists of portrait, upside-down, landscape-left,
#                landscape-right (or "all"). NK_IOS_RESIZABLE: ON lets iPad windows be
#                resized and share the screen (default OFF: UIRequiresFullScreen, letterboxed in a resized window).
# UI is relative to the calling CMakeLists.txt; ENTRY defaults to index.html.
# The app's sources can include "<anything>" relative to the calling project's root.
include_guard(GLOBAL)

function(nanokit_add_app target)
    cmake_parse_arguments(A "" "UI;ENTRY;PLIST_EXTRA;BUNDLE_ID;DISPLAY_NAME;VERSION" "SOURCES" ${ARGN})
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
            -sNO_FILESYSTEM=1 -sMALLOC=emmalloc -sSTACK_SIZE=65536 -sINITIAL_MEMORY=1048576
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

    if(NOT WIN32 AND NOT APPLE)
        message(FATAL_ERROR "nanokit_add_app: only Windows and macOS desktop, iOS and Emscripten are supported so far")
    endif()
    target_link_libraries(${target} PRIVATE nanokit_host)
    # Entry page name for the host (the host reads it as `nk_app_entry`).
    file(CONFIGURE OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/${target}_entry.c
        CONTENT "const char *const nk_app_entry = \"${A_ENTRY}\";\n")
    target_sources(${target} PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/${target}_entry.c)
    nk_embed_resources(${target} NAME app_res DIR ${A_UI})
    if(IOS)
        _nanokit_ios_app(${target})
    elseif(APPLE)
        _nanokit_mac_app(${target})
    else()
        target_link_options(${target} PRIVATE /SUBSYSTEM:WINDOWS /ENTRY:mainCRTStartup)
        nk_copy_wgpu_dll(${target})
    endif()
endfunction()

# Windows: wgpu is a DLL, needed next to the executable. Linked in statically elsewhere.
function(nk_copy_wgpu_dll target)
    if(WIN32)
        add_custom_command(TARGET ${target} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different ${NK_WGPU_DLL} $<TARGET_FILE_DIR:${target}>)
    endif()
endfunction()

# The Info.plist values both Apple platforms have (reads the caller's parsed A_* variables, sets NK_PLIST_*).
macro(_nanokit_plist_common target default_bundle_id)
    set(NK_PLIST_EXECUTABLE ${target})
    if(A_BUNDLE_ID)
        set(NK_PLIST_BUNDLE_ID ${A_BUNDLE_ID})
    elseif(NOT "${default_bundle_id}" STREQUAL "")
        set(NK_PLIST_BUNDLE_ID ${default_bundle_id})
    else()
        string(REPLACE "_" "-" NK_PLIST_BUNDLE_ID "com.example.${target}")
    endif()
    set(NK_PLIST_DISPLAY_NAME ${target})
    if(A_DISPLAY_NAME)
        set(NK_PLIST_DISPLAY_NAME ${A_DISPLAY_NAME})
    endif()
    set(NK_PLIST_VERSION 0.1.0)
    if(A_VERSION)
        set(NK_PLIST_VERSION ${A_VERSION})
    endif()
    # PLIST_EXTRA: a file of extra <key>/<value> pairs (e.g. location usage strings, background modes).
    set(NK_PLIST_EXTRA "")
    if(A_PLIST_EXTRA)
        cmake_path(ABSOLUTE_PATH A_PLIST_EXTRA BASE_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR} NORMALIZE)
        file(READ ${A_PLIST_EXTRA} NK_PLIST_EXTRA)
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${A_PLIST_EXTRA})
    endif()
endmacro()

# macOS half of nanokit_add_app.
macro(_nanokit_mac_app target)
    _nanokit_plist_common(${target} "${NK_MAC_BUNDLE_ID}")
    set(NK_PLIST_MIN_OS 13.0)
    if(CMAKE_OSX_DEPLOYMENT_TARGET)
        set(NK_PLIST_MIN_OS ${CMAKE_OSX_DEPLOYMENT_TARGET})
    endif()
    set(_plist ${CMAKE_CURRENT_BINARY_DIR}/${target}-Info.plist)
    configure_file(${NANOKIT_DIR}/cmake/mac/Info.plist.in ${_plist} @ONLY)
    set_target_properties(${target} PROPERTIES
        MACOSX_BUNDLE TRUE
        MACOSX_BUNDLE_INFO_PLIST ${_plist}
        MACOSX_BUNDLE_GUI_IDENTIFIER ${NK_PLIST_BUNDLE_ID}
        XCODE_ATTRIBUTE_PRODUCT_BUNDLE_IDENTIFIER ${NK_PLIST_BUNDLE_ID})
    target_link_options(${target} PRIVATE -Wl,-dead_strip)     # wgpu's static library is mostly unused code
    if(NOT CMAKE_GENERATOR STREQUAL "Xcode")
        add_custom_command(TARGET ${target} POST_BUILD
            COMMAND codesign --force --sign - --timestamp=none $<TARGET_BUNDLE_DIR:${target}>
            COMMENT "Ad-hoc signing ${target}.app")
    endif()
endmacro()

# Appends a plist <key>/<array> of interface orientations to the variable named by out.
function(_nk_plist_orientations out key list)
    string(REPLACE "," ";" _l "${list}")
    if("${_l}" STREQUAL "all")
        set(_l portrait;upside-down;landscape-left;landscape-right)
    endif()
    set(_map_portrait UIInterfaceOrientationPortrait)
    set(_map_upside-down UIInterfaceOrientationPortraitUpsideDown)
    set(_map_landscape-left UIInterfaceOrientationLandscapeLeft)
    set(_map_landscape-right UIInterfaceOrientationLandscapeRight)
    set(_x "    <key>${key}</key>\n    <array>\n")
    foreach(_o IN LISTS _l)
        if(NOT DEFINED _map_${_o})
            message(FATAL_ERROR "nanokit_add_app: unknown iOS orientation '${_o}'")
        endif()
        string(APPEND _x "        <string>${_map_${_o}}</string>\n")
    endforeach()
    string(APPEND _x "    </array>\n")
    set(${out} "${${out}}${_x}" PARENT_SCOPE)
endfunction()

# iOS half of nanokit_add_app.
macro(_nanokit_ios_app target)
    _nanokit_plist_common(${target} "${NK_IOS_BUNDLE_ID}")
    set(NK_PLIST_MIN_OS 16.0)
    if(CMAKE_OSX_DEPLOYMENT_TARGET)
        set(NK_PLIST_MIN_OS ${CMAKE_OSX_DEPLOYMENT_TARGET})
    endif()
    set(NK_PLIST_STATUS_BAR UIStatusBarStyleLightContent)
    if(NK_IOS_STATUS_BAR)
        set(NK_PLIST_STATUS_BAR ${NK_IOS_STATUS_BAR})
    endif()
    set(NK_PLIST_FULL_SCREEN true)
    if(NK_IOS_RESIZABLE)
        set(NK_PLIST_FULL_SCREEN false)
    endif()
    # Device family and orientations (see the header comment for the knobs).
    set(_family "1,2")
    if(DEFINED NK_IOS_DEVICE_FAMILY)
        set(_family ${NK_IOS_DEVICE_FAMILY})
    endif()
    set(NK_PLIST_FAMILY_ARRAY "")
    string(REPLACE "," ";" _fam_list "${_family}")
    foreach(_f IN LISTS _fam_list)
        string(APPEND NK_PLIST_FAMILY_ARRAY "        <integer>${_f}</integer>\n")
    endforeach()
    set(_ori_phone "portrait")
    if(DEFINED NK_IOS_ORIENTATIONS)
        set(_ori_phone ${NK_IOS_ORIENTATIONS})
    endif()
    set(_ori_pad "all")
    if(DEFINED NK_IOS_ORIENTATIONS_IPAD)
        set(_ori_pad ${NK_IOS_ORIENTATIONS_IPAD})
    endif()
    set(NK_PLIST_ORIENTATIONS "")
    _nk_plist_orientations(NK_PLIST_ORIENTATIONS UISupportedInterfaceOrientations "${_ori_phone}")
    if(_family MATCHES "2")
        _nk_plist_orientations(NK_PLIST_ORIENTATIONS UISupportedInterfaceOrientations~ipad "${_ori_pad}")
    endif()
    set(_sim FALSE)
    set(NK_PLIST_PLATFORM iPhoneOS)
    if(CMAKE_OSX_SYSROOT MATCHES "[Ss]imulator")
        set(_sim TRUE)
        set(NK_PLIST_PLATFORM iPhoneSimulator)
    endif()
    set(_plist ${CMAKE_CURRENT_BINARY_DIR}/${target}-Info.plist)
    configure_file(${NANOKIT_DIR}/cmake/ios/Info.plist.in ${_plist} @ONLY)

    set_target_properties(${target} PROPERTIES
        MACOSX_BUNDLE TRUE
        MACOSX_BUNDLE_INFO_PLIST ${_plist}
        MACOSX_BUNDLE_GUI_IDENTIFIER ${NK_PLIST_BUNDLE_ID}
        XCODE_ATTRIBUTE_PRODUCT_BUNDLE_IDENTIFIER ${NK_PLIST_BUNDLE_ID}
        XCODE_ATTRIBUTE_TARGETED_DEVICE_FAMILY "${_family}"
        XCODE_ATTRIBUTE_CODE_SIGN_STYLE Automatic
        XCODE_ATTRIBUTE_DEVELOPMENT_TEAM "${NK_IOS_TEAM}")
    if(_sim AND NOT CMAKE_GENERATOR STREQUAL "Xcode")
        # The simulator only needs an ad-hoc signature on the whole bundle.
        add_custom_command(TARGET ${target} POST_BUILD
            COMMAND codesign --force --sign - --timestamp=none $<TARGET_BUNDLE_DIR:${target}>
            COMMENT "Ad-hoc signing ${target}.app")
    elseif(NOT CMAKE_GENERATOR STREQUAL "Xcode")
        message(WARNING "nanokit_add_app: iOS device builds need the Xcode generator for signing (see the ios preset)")
    endif()
endmacro()
