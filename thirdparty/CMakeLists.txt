# Vendored (trimmed) deps: sdl, yoga, nanovg. Downloaded prebuilt: wgpu-native.
# Versions/commits: see VENDORED.md

# --- SDL3: static, only what a window + events need ---
set(SDL_STATIC ON  CACHE BOOL "" FORCE)
set(SDL_SHARED OFF CACHE BOOL "" FORCE)
set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
set(SDL_TESTS OFF CACHE BOOL "" FORCE)
set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
set(SDL_INSTALL OFF CACHE BOOL "" FORCE)
# Off unless an app needs them, so that the others stay small (set before add_subdirectory(nanokit)).
option(NANOKIT_AUDIO "Build SDL's audio (SDL_audio.h) into nanokit apps" OFF)
option(NANOKIT_GAMEPAD "Build game controller support (nk_app_def_t.gamepad) into nanokit apps" OFF)
set(SDL_AUDIO ${NANOKIT_AUDIO} CACHE BOOL "" FORCE)
set(SDL_GPU OFF CACHE BOOL "" FORCE)
set(SDL_RENDER OFF CACHE BOOL "" FORCE)
set(SDL_CAMERA OFF CACHE BOOL "" FORCE)
set(SDL_HAPTIC OFF CACHE BOOL "" FORCE)
set(SDL_JOYSTICK ${NANOKIT_GAMEPAD} CACHE BOOL "" FORCE)
set(SDL_HIDAPI OFF CACHE BOOL "" FORCE)
set(SDL_SENSOR OFF CACHE BOOL "" FORCE)
set(SDL_OPENGL OFF CACHE BOOL "" FORCE)
set(SDL_OPENGLES OFF CACHE BOOL "" FORCE)
set(SDL_VULKAN OFF CACHE BOOL "" FORCE)
# DirectInput: Windows controllers that are no Xbox ones (header and system library, no renderer)
set(SDL_DIRECTX ${NANOKIT_GAMEPAD} CACHE BOOL "" FORCE)
add_subdirectory(sdl EXCLUDE_FROM_ALL)

# --- Yoga: flexbox layout ---
file(GLOB_RECURSE YOGA_SRC CONFIGURE_DEPENDS yoga/yoga/*.cpp)
add_library(yoga STATIC ${YOGA_SRC})
target_include_directories(yoga PUBLIC yoga)
target_compile_features(yoga PUBLIC cxx_std_20)

# --- NanoVG (vector renderer; our own WebGPU backend lives in src/render) ---
add_library(nanovg STATIC nanovg/nanovg.c)
target_include_directories(nanovg PUBLIC nanovg)
target_compile_definitions(nanovg PRIVATE _CRT_SECURE_NO_WARNINGS)

# --- wgpu-native: prebuilt release, pinned by hash (override: -DNK_WGPU_DIR=...) ---
# Windows: DLL + import lib. macOS (Apple silicon): static lib. iOS: static lib, device or simulator build picked
# from CMAKE_OSX_SYSROOT.
set(NK_WGPU_VERSION v29.0.1.1)
if(IOS)
    if(CMAKE_OSX_SYSROOT MATCHES "[Ss]imulator")
        set(_wgpu_asset wgpu-ios-aarch64-simulator-release.zip)
        set(_wgpu_sha 750e706765bef3744313745194774d095c916fc21d2a0e7d4d7b0bc4d0c92789)
    else()
        set(_wgpu_asset wgpu-ios-aarch64-release.zip)
        set(_wgpu_sha e36c9913b9e5095a530fa9121c50b16a4e3dd020e1eebf601f2f47ce24d56941)
    endif()
elseif(APPLE)
    set(_wgpu_asset wgpu-macos-aarch64-release.zip)
    set(_wgpu_sha a5797a37b1adf720bcd5dcffb291edbbd5b7b14be0a3874c28e6393a655a7a3e)
else()
    set(_wgpu_asset wgpu-windows-x86_64-msvc-release.zip)
    set(_wgpu_sha 7e67d7445c42aeb85e30f88930fd8d7d83ee769e3390aeb1ada75ebf3cf78132)
endif()
if(NK_WGPU_DIR)
    set(wgpu_SOURCE_DIR ${NK_WGPU_DIR})
else()
    include(FetchContent)
    FetchContent_Declare(wgpu
        URL https://github.com/gfx-rs/wgpu-native/releases/download/${NK_WGPU_VERSION}/${_wgpu_asset}
        URL_HASH SHA256=${_wgpu_sha}
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
    FetchContent_MakeAvailable(wgpu)
endif()
if(APPLE)
    set(_wgpu_frameworks Metal QuartzCore Foundation CoreGraphics)
    if(IOS)
        list(APPEND _wgpu_frameworks UIKit)
    endif()
    list(TRANSFORM _wgpu_frameworks REPLACE "(.+)" "$<LINK_LIBRARY:FRAMEWORK,\\1>")
    add_library(wgpu STATIC IMPORTED GLOBAL)
    set_target_properties(wgpu PROPERTIES
        IMPORTED_LOCATION ${wgpu_SOURCE_DIR}/lib/libwgpu_native.a
        INTERFACE_INCLUDE_DIRECTORIES ${wgpu_SOURCE_DIR}/include
        INTERFACE_LINK_LIBRARIES "${_wgpu_frameworks};objc")
else()
    add_library(wgpu SHARED IMPORTED GLOBAL)
    set_target_properties(wgpu PROPERTIES
        IMPORTED_LOCATION ${wgpu_SOURCE_DIR}/lib/wgpu_native.dll
        IMPORTED_IMPLIB ${wgpu_SOURCE_DIR}/lib/wgpu_native.dll.lib
        INTERFACE_INCLUDE_DIRECTORIES ${wgpu_SOURCE_DIR}/include)
    set(NK_WGPU_DLL ${wgpu_SOURCE_DIR}/lib/wgpu_native.dll CACHE INTERNAL "")
endif()

# --- QuickJS-ng: JS engine for the UI scripts (core only: no quickjs-libc, no qjs CLI) ---
add_library(quickjs STATIC
    quickjs/quickjs.c quickjs/libregexp.c quickjs/libunicode.c quickjs/dtoa.c)
target_include_directories(quickjs PUBLIC quickjs)
target_compile_definitions(quickjs PRIVATE _CRT_SECURE_NO_WARNINGS)
if(MSVC OR CMAKE_C_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
    target_compile_options(quickjs PRIVATE -w)
endif()
