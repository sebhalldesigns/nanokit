# nanokit

nanokit is a toolkit for building web and native desktop apps from one HTML/CSS/vanilla-JS codebase ("the opposite of Tauri"). On the web the browser renders the UI; on desktop nanokit renders a strict subset of HTML/CSS itself. Lightness is the core value: opens in under 1 s, usable on a phone, edits under 100 ms. It was split out of the isopad project (a personal mechatronics design studio, which consumes it as a git submodule at `libs/nanokit`). Libs must not depend on any app.

## Stack (real, not aspirational)
- C11 core with C++ only where a dep needs it, behind a C API.
- Desktop: SDL3 window, NanoVG vector renderer with our own WebGPU backend (`src/render/nvg_wgpu.c`) on wgpu-native (prebuilt, downloaded by CMake), Yoga for flexbox layout, QuickJS-ng for page scripts. NOT Skia, NOT Dawn.
- Web: Emscripten, later grown from `web/` (the glue + a WASM module for the JS bridge); the browser renders the UI.
- No React, no Rust.

## Repo layout
- `include/` public API: `nanokit.h` (umbrella), `nk_app.h` (app-hosting API: an app defines `nk_app_def()`).
- `src/` the library (css, dom, style, layout, js, render, ...), `host/` generic desktop (Windows, macOS) and iOS hosts (provide `main`), `web/` web glue + WASM shim.
- `cmake/` embed (`nk_embed_resources`), toolchains, web site assembly, `nanokit_app.cmake` (`nanokit_add_app`).
- `examples/` `demo_app.c` + `pages/` demo UI (testpage, gallery, viewport), `gpu_demo.c`, `cube.c`; `scene.c` + `scene/`: a 3D scene drawn into the window under a page, with all input hooks. `checks/` one-off checks. `tools/` embed tool, `run-hidden.ps1`, `bmp2png.ps1`. `thirdparty/` pinned deps (see `VENDORED.md`). `docs/` app guide and HTML/CSS subset.

## Toolchain
- clang + Ninja + CMake presets. `cmake --preset <name>` then `cmake --build --preset <name>` (presets: `win-clangcl`, `mac`, `ios-sim`, `web`).
- Native Windows: clang-cl targeting the MSVC ABI (`x86_64-pc-windows-msvc`), as wgpu-native needs it. MSYS2/MinGW clang is the wrong ABI.
- macOS: Apple clang, Apple silicon only; apps are `.app` bundles in `build/mac/bin`. `ios-sim` builds the demo for a simulator.
- Web: an existing emsdk (`-DNK_EMSDK`, `$EMSDK`, or `~/emsdk`); never install one for the user.
- Must work standalone and via `add_subdirectory`: use `CMAKE_CURRENT_LIST_DIR`/`NANOKIT_DIR`, never `CMAKE_SOURCE_DIR`. Examples/checks build only at top level (`NANOKIT_BUILD_EXAMPLES`).

## Style (principles, not rules)
- Plain data, prefer static allocation and global state, handles (indices/ids) over pointers. Module internals stay pragmatic; don't over-engineer. Tests define "done".
- Keep it light: small binaries, fast startup, few dependencies. Justify every new dep. Pin exact versions.

### C style guide
- Allman braces, 4-space indent, `/* */` comments (explain *why*, not what). Always brace `if` bodies except one-line early-outs (`if (!x) return;`).
- Each file starts with the banner header (File / Module / Author SH / Created YYYY-MM-DD / License MIT / Description), then sections in order, each a `/***... ** MARK: NAME ***.../` block: INCLUDES, CONSTANTS & MACROS, TYPEDEFS, STATIC VARIABLES, STATIC FUNCTION DEFS, PUBLIC FUNCTIONS (headers: INCLUDES, CONSTANTS & MACROS, TYPEDEFS, FUNCTION DEFS). Keep the sections even when empty.
- Headers: `#ifndef NAME_H` guards, `extern "C"` wrapper, includes relative to `src/` (`<module/module.h>`), public umbrella header `<nanokit.h>`.
- Naming: `snake_case`; public API prefixed `nk_`, module-internal functions prefixed by module (`ui_`, `resource_`), types end in `_t`, enums/constants `UPPER_SNAKE` with `NK_` prefix (`NK_SIZING_FIT`). Statics unprefixed.
- Modules are folders (`ui/button/button.{c,h}`); one `lib.c` root. Init via `*_init(thing_t *)` on caller-owned structs, not allocating constructors. Callbacks are typedef'd `*_callback_t` with a `user_data` field.
- Designated initialisers for config structs; C11 `bool`/`stdint` types.

### Tests
Be lean. No accumulating suites of low-value tests that slow builds. Prefer one-off checks (a throwaway script or demo run, deleted or kept as a tiny example) and keep a test only if it guards something tricky (parser edge case, layout maths) and runs well under a second. Never add a test framework dependency. Checks live in `checks/` (`--target css_check html_check style_check js_check input_check`).

## Embedded UI
App UI is compiled into executables by `cmake/embed.cmake` (tool `tools/embed`), wired by `nanokit_add_app`. Never load UI files by path at runtime; use `nk_set_resources` + `nk_load_resource`. Window hosts must render during OS live-resize (SDL event watch, see `host/nk_host_desktop.c`; what differs per system is in `host/nk_window_win.c` and `nk_window_mac.m`). JS bridge global is `nanokit.call` / `nanokit.on`.

## Running and checking GUI programs
- Never open windows on the user's real desktop, and never screen-capture it (it shows private content). Preferred: render headless/offscreen with no window at all (`nk_gpu_init(gpu, NULL, w, h)`; every nanokit app exe supports `--shot out.bmp [--size WxH] [--page p.html] [--click X,Y]`). When a real window is genuinely needed (input, resize, SDL), run it on a private hidden Windows desktop: `powershell -NoProfile -File tools/run-hidden.ps1 [-Timeout 30] <exe> [args]`.
- macOS has no hidden desktop: use `--shot`, and an iOS simulator (`xcrun simctl`, without opening Simulator.app) for what needs a real window.
- Convert shots with `tools/bmp2png.ps1 in.bmp out.png` (macOS: `sips -s format png in.bmp --out out.png`) and view the PNG. Put such files in a scratch dir, not the repo.

## Hard constraint
This is a personal project, strictly separate from the user's day job. Never reuse or reference work code. The user once built a Skia/GL renderer at work: do not recreate anything from memory of it. Design nanokit from public docs and first principles. (The name "nanokit" was used for several earlier, unrelated projects; ignore any old ones.)

## Agent workflow
- Opus: architecture and review only, no code or commands. Sonnet: coordination, setup, integration, debugging. Haiku: most code, from tight specs.
- Every task ends with a short report: what was built, test results, open issues. Be token-efficient.
- Stop and ask the user before big or irreversible choices (system-wide installs, changing the dep strategy, scope growth).
- Work on a branch where practical; don't push to `main` of consumers without asking.
