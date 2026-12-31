# Vendored dependencies (trimmed: no tests, docs, examples, other-language bindings)
| dir | upstream | commit / version | notes |
|---|---|---|---|
| sdl | github.com/libsdl-org/SDL | release-3.4.8 (d9d5536704d5) | built static, window/events only; src/hidapi reduced to the disabled-stub SDL_hidapi.c (GPL3 license file and platform code removed, hidapi off); audio and joystick only with NANOKIT_AUDIO and NANOKIT_GAMEPAD (the latter turns SDL_DIRECTX on, for DirectInput) |
| yoga | github.com/facebook/yoga | v3.2.2 (8e31207cf5d5) | `yoga/` sources + LICENSE only |
| nanovg | github.com/memononen/nanovg | ce3bf745eb2d | nanovg.c/h, fontstash.h, stb_*.h; GL backend dropped, WebGPU backend is ours |
| wgpu-native | github.com/gfx-rs/wgpu-native | v29.0.1.1 | prebuilt, fetched by CMake, SHA256-pinned (Windows x86_64 msvc DLL; macOS aarch64 static lib; iOS aarch64 device and simulator static libs) |
| quickjs | github.com/quickjs-ng/quickjs | v0.18.0 (d7215b0ad386) | MIT; engine only: quickjs.c/h, libregexp, libunicode (+table), dtoa, cutils, list and the generated builtin-*.h. No quickjs-libc, qjs/qjsc, tests, test262, examples, docs |
Local edits to vendored code must be listed here.
- nanovg/fontstash.h `fons__getQuad`: the kerning+letter-spacing step is no longer rounded to whole pixels when letter-spacing is non-zero (identical output when it is 0).

## inter
Inter 4.1 (rsms/inter, release v4.1, SIL OFL 1.1; LICENSE.txt alongside). Static `Inter-*.ttf` and `InterDisplay-*.ttf` (Light, Regular, Medium, SemiBold, Bold) from the release `extras/ttf/`, **modified**: subset to Latin and with `tnum` (digits/math signs) and `cv11` frozen into the cmap, ~38 KB each. Regenerate with `tools/fonts/build_fonts.py` (fonttools). Inter has no Reserved Font Name. Compiled into libnanokit (`nk_font_res`) and used by `nk_init(vg, NULL, NULL)`.

Pretendard 1.3.9 (github.com/orioncactus/pretendard, SIL OFL 1.1; LICENSE-Pretendard.txt), `Pretendard-Regular.ttf` and `-SemiBold.ttf`, unmodified: the fallback for Hangul, which Inter lacks.

## phosphor
Phosphor Icons web fonts 2.1.2 (github.com/phosphor-icons/web v2.1.2, MIT; LICENSE.txt alongside). `Phosphor-Light.ttf` and `Phosphor-Fill.ttf` from `src/light` and `src/fill`, **modified**: subset to the ~370 icons listed in `tools/fonts/icons-list.txt` (private-use glyphs only, ligature table dropped, ~100 KB and ~85 KB). `icons.txt` is the generated `name codepoint` table (names and codepoints from the release's `style.css`). Regenerate with `tools/fonts/build_icons.py`. Compiled into libnanokit (`nk_icon_res`).
- sdl/src/main/ios/SDL_sysmain_callbacks.m: the display link runs in the common run loop modes, so the app keeps drawing while a finger drags a UIScrollView; it also stores the frame's target time in `nk_frame_target`, `nk_frame_rate`.
