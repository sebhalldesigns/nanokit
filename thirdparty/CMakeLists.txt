# Vendored (trimmed) deps: sdl, yoga, nanovg. Downloaded prebuilt: wgpu-native.
# Versions/commits: see VENDORED.md

# --- SDL3: static, only what a window + events need ---
set(SDL_STATIC ON  CACHE BOOL "" FORCE)
set(SDL_SHARED OFF CACHE BOOL "" FORCE)
set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
set(SDL_TESTS OFF CACHE BOOL "" FORCE)
set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
set(SDL_INSTALL OFF CACHE BOOL "" FORCE)
set(SDL_AUDIO OFF CACHE BOOL "" FORCE)
set(SDL_GPU OFF CACHE BOOL "" FORCE)
set(SDL_RENDER OFF CACHE BOOL "" FORCE)
set(SDL_CAMERA OFF CACHE BOOL "" FORCE)
set(SDL_HAPTIC OFF CACHE BOOL "" FORCE)
set(SDL_JOYSTICK OFF CACHE BOOL "" FORCE)
set(SDL_HIDAPI OFF CACHE BOOL "" FORCE)
set(SDL_SENSOR OFF CACHE BOOL "" FORCE)
set(SDL_OPENGL OFF CACHE BOOL "" FORCE)
set(SDL_OPENGLES OFF CACHE BOOL "" FORCE)
set(SDL_VULKAN OFF CACHE BOOL "" FORCE)
set(SDL_DIRECTX OFF CACHE BOOL "" FORCE)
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
if(NK_WGPU_DIR)
    set(wgpu_SOURCE_DIR ${NK_WGPU_DIR})
else()
    include(FetchContent)
    FetchContent_Declare(wgpu
        URL https://github.com/gfx-rs/wgpu-native/releases/download/v29.0.1.1/wgpu-windows-x86_64-msvc-release.zip
        URL_HASH SHA256=7e67d7445c42aeb85e30f88930fd8d7d83ee769e3390aeb1ada75ebf3cf78132
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
    FetchContent_MakeAvailable(wgpu)
endif()
add_library(wgpu SHARED IMPORTED GLOBAL)
set_target_properties(wgpu PROPERTIES
    IMPORTED_LOCATION ${wgpu_SOURCE_DIR}/lib/wgpu_native.dll
    IMPORTED_IMPLIB ${wgpu_SOURCE_DIR}/lib/wgpu_native.dll.lib
    INTERFACE_INCLUDE_DIRECTORIES ${wgpu_SOURCE_DIR}/include)
set(NK_WGPU_DLL ${wgpu_SOURCE_DIR}/lib/wgpu_native.dll CACHE INTERNAL "")

# --- QuickJS-ng: JS engine for the UI scripts (core only: no quickjs-libc, no qjs CLI) ---
add_library(quickjs STATIC
    quickjs/quickjs.c quickjs/libregexp.c quickjs/libunicode.c quickjs/dtoa.c)
target_include_directories(quickjs PUBLIC quickjs)
target_compile_definitions(quickjs PRIVATE _CRT_SECURE_NO_WARNINGS)
if(MSVC OR CMAKE_C_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
    target_compile_options(quickjs PRIVATE -w)
endif()
