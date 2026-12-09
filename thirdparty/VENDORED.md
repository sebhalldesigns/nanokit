# Vendored dependencies (trimmed: no tests, docs, examples, other-language bindings)
| dir | upstream | commit / version | notes |
|---|---|---|---|
| sdl | github.com/libsdl-org/SDL | release-3.4.8 (d9d5536704d5) | built static, window/events only; src/hidapi reduced to the disabled-stub SDL_hidapi.c (GPL3 license file and platform code removed, joystick+hidapi off) |
| yoga | github.com/facebook/yoga | v3.2.2 (8e31207cf5d5) | `yoga/` sources + LICENSE only |
| nanovg | github.com/memononen/nanovg | ce3bf745eb2d | nanovg.c/h, fontstash.h, stb_*.h; GL backend dropped, WebGPU backend is ours |
| wgpu-native | github.com/gfx-rs/wgpu-native | v29.0.1.1 | prebuilt, fetched by CMake, SHA256-pinned (Windows x86_64 msvc DLL; iOS aarch64 device and simulator static libs) |
| quickjs | github.com/quickjs-ng/quickjs | v0.18.0 (d7215b0ad386) | MIT; engine only: quickjs.c/h, libregexp, libunicode (+table), dtoa, cutils, list and the generated builtin-*.h. No quickjs-libc, qjs/qjsc, tests, test262, examples, docs |
Local edits to vendored code must be listed here.

## inter
Inter 4.1 (rsms/inter, SIL OFL 1.1; LICENSE.txt alongside). Only the static `Inter-Regular.ttf` and `Inter-Bold.ttf` (~410 KB each) from the release `extras/ttf/`. Compiled into libnanokit (`nk_font_res`) and used by `nk_init(vg, NULL, NULL)`.
