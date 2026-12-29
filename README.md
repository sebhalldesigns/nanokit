# nanokit
The opposite of Tauri.

Build web and native desktop apps from one HTML/CSS/vanilla-JS codebase. On the web the browser renders the UI; on desktop nanokit renders a strict, browser-identical subset of HTML/CSS itself (NanoVG with a WebGPU backend on wgpu-native, in an SDL3 window; Yoga for flexbox layout; QuickJS-ng for page scripts). A small C API links the UI to your code: `nanokit.call` / `nanokit.on` in JS, `nk_js_register` / `nk_js_emit` in C, and `<canvas>` viewports you render with WebGPU.

```cmake
add_subdirectory(libs/nanokit)
nanokit_add_app(myapp UI ui ENTRY index.html SOURCES src/app.c)   # src/app.c defines nk_app_def()
```

Build standalone (demo app + checks): `cmake --preset win-clangcl` then `cmake --build --preset win-clangcl` (Windows, clang-cl); `cmake --preset mac` (Apple silicon) and `cmake --preset ios-sim` (iOS simulator) on a Mac; `cmake --preset web` for the Emscripten build (needs an existing emsdk).

- [docs/app-guide.md](docs/app-guide.md): writing a UI, hosting an app, checking your work
- [docs/html-css-subset.md](docs/html-css-subset.md): the supported HTML/CSS/JS subset
- [thirdparty/VENDORED.md](thirdparty/VENDORED.md): pinned dependencies

MIT licensed.
