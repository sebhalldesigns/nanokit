# Writing a nanokit app UI

One codebase runs in a normal browser (web build) and in nanokit (desktop). Write plain HTML/CSS/vanilla JS, but stay inside the subset in [html-css-subset.md](html-css-subset.md). If it looks right in Chrome AND uses only listed features, it will look right in nanokit.

## Layout of the UI folder (`UI` in `nanokit_add_app`)
- `index.html` - the entry page (or whatever `ENTRY` names). Link CSS with `<link rel="stylesheet" href="style.css">` (paths relative to the UI folder, no `..`); inline `<style>` also works.
- Everything under the UI folder is compiled into the executable at build time (`cmake/embed.cmake`, `nk_embed_resources`): the exe reads no UI files at runtime. After adding or removing files re-run the cmake build (edits to existing files rebuild automatically).
  Optional overlay: `nk_resources_set_dir(dir)` (call from `init`, before the page loads) makes every resource lookup (entry page, linked CSS, script `src`) try `<dir>/<path>` on disk first and fall back to the embedded copy; `NULL` disables it, `nk_resources_dir()` reads it back. Absolute paths and `..` segments are never read from disk, and the overlay is a no-op on the web target. Nanokit has no page-reload call; the overlay applies to whatever loads after it is set.
- `style.css`, `main.js` – split by feature later (`panels.css`, ...). No build step, no bundler, no framework, no npm.

## HTML rules
- Only `div p span button input textarea` (+ text). Use classes for everything; ids only for JS hooks.
- No `<img>`, `<select>`, checkbox/radio inputs yet (`<canvas>` is a host-rendered viewport, see below; `<svg>`: simple shapes, html-css-subset.md).
- Text fields: `<input type="text|password" value="..." placeholder="...">` and `<textarea placeholder="...">initial text</textarea>`; style them like boxes (see "Text input" below).
- `span` is for text styling only (colour/weight); don't give it padding, borders or backgrounds.

## CSS rules
- Start every stylesheet with this reset (nanokit has no margin collapsing and always uses border-box):
  ```css
  *{box-sizing:border-box;margin:0;padding:0}
  html,body{width:100%;height:100%}
  body{font-size:14px;color:#e6e6ea;background-color:#1b1c20}
  ```
- Layout is flexbox only. Every container that has several children should say `display:flex` and a `flex-direction`. `display:block` stacks children vertically at full width (like a column flex container).
- Use `flex:1` to fill space, `gap` for spacing, fixed `width/height` in px for bars and sidebars. The page root fills the window (`html,body{height:100%}` and a root `div` with `height:100%`).
- Width breakpoints: `@media (min-width: 600px) {...}` / `(max-width: ...)` (see html-css-subset.md); re-evaluated on resize.
- Sizes in `px`, `rem`, `%`. Colours as `#rrggbb`/`rgb()`/`rgba()`. No gradients, shadows, keyframe animations, `calc()`, grid, `float`, pseudo-elements, `var()` (var() coming).
- Scrolling: `overflow:auto|scroll` (or `overflow-y`/`overflow-x`) on a box with a bounded size (fixed `height`, or `flex:1` inside a sized column) makes it a scroll container: its children keep their natural size, are clipped, and scroll by mouse wheel (touch drag on touch hosts). A thin overlay scrollbar shows while scrolling. JS: `el.scrollTop/scrollLeft` (get/set).
- State styling only via `:hover`, `:active` and `:focus` (text fields) (and classes you toggle from JS, e.g. `.selected`).
- Text: bundled Inter (weights 300-700, Inter Display from 28px, tabular digits). `font-size`, `font-weight`, `font-family`, `line-height`, `text-align`; see html-css-subset.md.

## JS rules (nanokit embeds QuickJS-ng)
- `<script>` (inline or `src="x.js"`, path relative to the UI folder) runs when the page loads, after the DOM is built; place it at the end of `<body>`. Scripts are classic (not modules), synchronous.
- DOM available: `document.getElementById/querySelector/querySelectorAll` (selectors from the CSS subset, no :hover), `document.body`; elements: `textContent` (get/set), `id`, `className`, `tagName`, `parentElement`, `classList.add/remove/toggle/contains`, `getAttribute/setAttribute/removeAttribute/hasAttribute`, `style.<prop> = ...` / `style.setProperty` (writes the inline `style` attribute), `querySelector(All)` scoped to the element, `addEventListener/removeEventListener` for `click`, `pointerdown`, `pointerup`, `pointermove`, `pointercancel` (events bubble; event has `target`, `currentTarget`, `clientX/Y`, `pointerId`, `isPrimary`, `stopPropagation()`). Every finger has its own `pointerId` (up to 5): the first behaves as a mouse does; the others send only pointer events, to the element they came down on, which is what a pinch needs. Dragging: `el.setPointerCapture(e.pointerId)` in `pointerdown` sends that pointer's events to `el` wherever it goes, until it is released; give `el` `touch-action: none` so that a finger drags instead of scrolling. `el.getBoundingClientRect()` is from the last layout (changes made since don't count yet). `console.log/warn/error`.
- Text fields: `el.value` (get/set; setting does not fire `input`, as in browsers), `el.focus()`, `el.blur()`, `el.placeholder`, `el.type`, `document.activeElement` (the focused field, else the body). Events: `input` (every user change), `change` (on blur, if the user changed the value), `focus`/`blur` (don't bubble), `keydown` with `event.key` (`'Enter'`, `'Escape'`, `'Backspace'`, `'Delete'`, `'Tab'`, `'ArrowLeft'`..., `'Home'`, `'End'`, `'PageUp'`, `'PageDown'`; letters only with Ctrl), `ctrlKey`, `shiftKey`, `altKey` and `preventDefault()` (stops the field's own handling, e.g. Enter in an `<input>` to submit). keydown goes to the focused field, else the body (`document.body.addEventListener('keydown', ...)`).
- Building the DOM: `document.createElement(tag)`, `appendChild`, `insertBefore(node, ref|null)`, `append(...)`, `removeChild`, `remove()`, `replaceChildren(...)`, `innerHTML = '...'` (setter only: parses the subset HTML and replaces the children; `''` clears; scripts in it do not run), `children` (array snapshot), `childElementCount`, `firstElementChild/lastElementChild`, `nextElementSibling/previousElementSibling`, `parentNode`, `isConnected`, `contains`. Elements only (no text-node objects: use `textContent`). Removed elements can be kept and re-inserted; their listeners stay. Scroll: `scrollTop/scrollLeft` (setter clamps at the next layout), `scrollHeight/scrollWidth/clientHeight/clientWidth` (from the last layout).
- Motion: `opacity`, `transform: translate`, `transition` on those (html-css-subset.md); `transitionend` listeners. Not available (yet): `innerHTML` getter, `fetch`, `setTimeout/requestAnimationFrame`, `localStorage`. Changing the DOM restyles and relayouts the page after the current event; no manual redraw.
- Capacity: a page holds up to 4096 nodes at once (an element plus one per text run). Removed nodes are reclaimed automatically once nothing references them, so rebuilding a 200-row list repeatedly is fine; a list of thousands of rows is not (page it, or virtualize).
- Bridge to the core (identical on desktop and web): `nanokit.call(name, args)` runs a command registered in C (`nk_js_register`) and returns its result; `args` is JSON text (a string) or any JSON-able value; throws if the command is unknown. `nanokit.on(event, fn)` subscribes to events the core emits (`nk_js_emit`); it returns an unsubscribe function. Handler results and event payloads are JSON.
- Keep scripts small; edits should be fast (<100 ms).

## Checking your work
1. Open the entry page in Chrome. That is the reference rendering.
2. Render it in nanokit (headless, no window): rebuild, then `build/win-clangcl/bin/nk_demo.exe --shot out.bmp --size 900x600` (any nanokit app exe has `--shot`), then `powershell -NoProfile -File tools/bmp2png.ps1 out.bmp out.png`. `nk_demo.exe` opens it in a live-resizable window.
3. Differences between the two are bugs in nanokit or a use of something outside the subset; tell the nanokit side which.

## Web build
`cmake --preset web` then `cmake --build --preset web` (needs an installed emsdk: `-DNK_EMSDK=<dir>`, `$EMSDK`, or `~/emsdk`) produces `build/web/www/`: the UI as a static site plus `nanokit-web.js` (the `nanokit.call/on` glue and a stub `nanokit.createViewport(canvas)` WebGPU viewport) and the WASM core (`nanokit_app.js/.wasm`). Serve it with any static server, e.g. `python -m http.server` inside `www/`. The entry page is rewritten so its `<script>`s run after the core is ready; write them as plain scripts that call `nanokit.call` synchronously, exactly as on desktop. Register commands in your app's `init` hook (below); it runs on desktop and web.

## Gallery (native vs web comparison)
`examples/pages/gallery.html` shows common controls (buttons, switches, checkboxes, radios, segmented, badges, alerts, list, text, flex layouts) built from the supported subset, plus a "Native inputs" tab listing real form controls nanokit does not support yet.
- Native: `build\win-clangcl\bin\nk_demo.exe --page gallery.html`
- Web (any browser, plain static files): `python -m http.server 8099 -d examples/pages` then open `http://127.0.0.1:8099/gallery.html`
- Headless native shot: `nk_demo --shot out.bmp --size 900x600 --page gallery.html [--click X,Y]...` (clicks run the page's JS, e.g. tab switches).

## Scrolling list (dynamic DOM)
`examples/pages/list.html`: a fixed header and a scrollable list of 200 rows created with `createElement`; clicking a row updates the header, "Rebuild list" recreates it with `innerHTML`.
- Native: `build\win-clangcl\bin\nk_demo.exe --page list.html` (add `--touch` to drag-scroll with the mouse, with momentum)
- Headless: `nk_demo --shot out.bmp --size 600x500 --page list.html --wheel 300,300,1500 --click 300,200` (`--wheel X,Y,DY` scrolls by DY page units; `--drag X,Y,DY` with `--touch` drags)

## iPhone / iPad and rotation (iOS)
Apps are universal by default: iPhone portrait, iPad all four orientations, full screen (`UIRequiresFullScreen`: iPadOS letterboxes it in a resized window; set `NK_IOS_RESIZABLE` to `ON` for an app that fills whatever window it gets, which then needs all four iPad orientations). Set before `nanokit_add_app` (cache or normal variables): `NK_IOS_DEVICE_FAMILY` (`"1,2"` default, `"1"` iPhone only, `"2"` iPad only), `NK_IOS_ORIENTATIONS` (iPhone, default `portrait`) and `NK_IOS_ORIENTATIONS_IPAD` (default `all`); each a list of `portrait`, `upside-down`, `landscape-left`, `landscape-right`, or `all`. On rotation the host reconfigures the surface, re-lays the page out at the new window size and re-sends `safearea`, so pages must be fluid (use `max-width` with `margin: 0 auto` for a centred column on wide screens). The iOS host takes `--orientation portrait|upside-down|landscape-left|landscape-right` as a launch argument (simulator testing: it asks UIKit for that orientation after start-up).

## macOS
`nanokit_add_app` makes an ad-hoc signed `.app` in `build/mac/bin` (Apple silicon, macOS 13+). `BUNDLE_ID` (or `NK_MAC_BUNDLE_ID`), `DISPLAY_NAME`, `VERSION` and `PLIST_EXTRA` work as on iOS. The executable inside (`myapp.app/Contents/MacOS/myapp`) takes the same flags as on Windows (`--shot` opens no window).
- Titlebar: a page with its own window buttons (an element with `data-action="window-close"`) gets a borderless window and draws the titlebar itself, as on Windows (`app-region: drag` moves the window). Any other page gets the system titlebar with the traffic lights.
- Text fields take the Mac shortcuts: Cmd+A/C/X/V, Option+arrows/Backspace by word, Cmd+arrows to the ends. JS `keydown` reports Cmd+letter as `ctrlKey`, so one shortcut handler serves both systems.
- Live resize draws each frame in step with the window. While the window is covered or minimised nothing is drawn.

## Safe area (iOS)
On iOS the page covers the whole screen (like `viewport-fit=cover` on the web), so backgrounds run under the status bar and home indicator. The host sends the insets in points as an event, on load and whenever they change: `nanokit.on('safearea', function (i) { ... })` with `i = {top, right, bottom, left, cornerLeft, cornerRight}` (the last two: left and right for a bar along the top, which on iPad must also clear the window's own buttons). Pad your header and bottom bar with them, e.g. `tabbar.style.paddingBottom = Math.max(12, i.bottom) + 'px'`. Desktop hosts don't send it, so default to zero insets.

## Text input (`<input>`, `<textarea>`)
`examples/pages/inputs.html`: a name field submitted with Enter (keydown + `preventDefault`), a password, a notes textarea with a character count, a "Fill 20 KB" button, and an event log.
- Desktop: nanokit edits itself. A press focuses (anything else blurs) and places the caret at the glyph; drag selects; arrows, Home/End (Ctrl: whole text), Ctrl+arrows/Backspace/Delete by word, Shift selects, Ctrl+A, Ctrl+C/X/V (SDL clipboard), PageUp/PageDown; Enter adds a newline in a textarea. Typing goes through SDL text input (IME works). The caret blinks without continuous rendering (the host wakes at each blink, `nk_wake_ms`).
- iOS: a native `UITextField`/`UITextView` (Inter, the field's font size and colour, transparent) sits over the focused field's content box and does the editing (keyboard, autocorrect, selection, dictation); nanokit keeps drawing the box and placeholder. A tap focuses (a pan that scrolls does not), tapping elsewhere or `blur()` removes the editor. Return fires keydown Enter and, in an `<input>`, blurs unless prevented; in a textarea it inserts a newline unless prevented. The keyboard sends `nanokit.on('keyboard', k => ...)` with `k.height` in points (0 when hidden): pad your page with it.
- Cost: a keystroke edits that field's own buffer and re-wraps only that element; there is no restyle or relayout unless an `input` handler changes the DOM. Measured on the 20 KB notes: about 1.3 ms per key including the frame.
- Headless: `nk_demo --shot out.bmp --size 430x760 --page inputs.html --click 150,95 --type "Seb" --key Enter --key Shift+Left` (`--type` uses the same path as SDL text input and prints the time per key; `--key [Ctrl+][Shift+]Name` presses one key).
- Host API (C): `nk_key_down`, `nk_text_input`, `nk_selection_text`, `nk_focus_info`, `nk_focus_set_value`, `nk_blur`, `nk_set_native_text_editing`, `nk_wake_ms` (see `nanokit.h`).

## Viewport (`<canvas>`)
`examples/pages/viewport.html` has a `<canvas id="view">`. nanokit lays it out like any box (border, radius, flex); the host renders into it and hands back a texture: `nk_canvas_rect("view", &r)` for the size, render offscreen with WebGPU, wrap the view with `nvg_wgpu_wrap_view`, then `nk_canvas_set_image("view", img)` (see `examples/cube.c`, a spinning MSAA cube). On the web `examples/pages/cube.js` draws the same cube into the real canvas with WebGPU (skipped where `navigator.gpu` is absent, i.e. on nanokit).
- Native: `build\win-clangcl\bin\nk_demo.exe --page viewport.html` (renders continuously while the page has a canvas; drag on the cube to orbit)
- Web: `python -m http.server 8099 -d examples/pages`, open `http://127.0.0.1:8099/viewport.html`

## Native views over an element (maps, video)
A platform view the page can't draw (e.g. an iOS `MKMapView`) can sit over a placeholder element, the way the iOS text editor sits over the focused field. Give the placeholder an id and a size (a `<div>` or a `<canvas>` that desktop draws a fallback into), then in the app's `frame` hook (it runs after layout on every rendered frame, including each scroll step) call `nk_element_rect("map", &r)`: `r.box` is its border box in page units after scrolling, `r.clip` the part not clipped by `overflow` ancestors or the window (empty when scrolled out), `r.radius` its border-radius. Put the native view in a clipping container at `r.clip`, offset by `r.box - r.clip`, with the radius on the view itself. It returns false when the element is gone or `display:none` (another tab or view): remove the native view then. On iOS page units are window points. Native views are always above the page, so nothing the page draws can cover them; set `userInteractionEnabled = NO` to let touches (and scrolling) reach the page.

## Hosting an app (desktop + web in a few lines)
An app is some C sources that define `nk_app_def()` (see `include/nk_app.h`) plus a UI folder:
```c
#include <nanokit.h>
static void init(void *u) { nk_js_register("hello", hello_cmd, NULL); }
const nk_app_def_t *nk_app_def(void)
{
    static const nk_app_def_t def = { .title = "my app", .width = 900, .height = 600, .init = init };
    return &def;
}
```
```cmake
add_subdirectory(libs/nanokit)
nanokit_add_app(myapp UI ui ENTRY index.html SOURCES src/app.c)
```
`cmake --preset win-clangcl` builds `myapp.exe`, `cmake --preset mac` builds `myapp.app` (UI embedded; flags `--page`, `--touch`, `--shot out.bmp [--size WxH] [--click X,Y] [--wheel X,Y,DY] [--drag X,Y,DY] [--type TEXT] [--key NAME] [--wait MS]`; `--wait` runs `nk_app_post` callbacks from background threads for MS milliseconds, e.g. to shoot the page after a worker reported back); `cmake --preset web` builds `www/`. `--scale N` shoots at N device pixels per page unit and `--finger down|move|up|cancel,ID,X,Y` is one step of one finger. Optional hooks: `gpu_init`, `frame` (render `<canvas>` content each frame; return true to animate), `canvas_drag` (desktop), and those of the next section. `examples/demo_app.c` is a complete example.

## Games and other apps that draw their own content
`examples/scene.c` + `examples/scene/` (target `nk_scene`) uses everything here: a lit 3D scene drawn into the window with an HTML panel over it. `SCENE_TRACE=1` logs its input. The declarations in `include/nk_app.h` have the details.

**Drawing (`draw`, `gpu_want`; desktop and iOS).** `draw` gets the window's own texture each frame: encode and submit your passes, then nanokit draws the page over it. There is no texture in between and no copy. Leave `html`, `body` and the elements over the scene without a background; `rgba()` backgrounds blend with it.
- `gpu_want` lists device features and limits to raise, a depth format and a sample count. It asks, it doesn't require: what the GPU lacks is left out and limits stop at what it has, so check in `gpu_init` with `wgpuDeviceHasFeature` and `wgpuDeviceGetLimits`. The adapter is the high-performance one (`gpu->adapter`; `wgpuAdapterGetInfo` for its name).
- Your pipelines need `gpu->format`, `gpu_want.samples` and `gpu_want.depth_format`. The format is never sRGB (CSS blends in gamma space): encode colours at the end of your shader. For HDR or post-processing draw into textures of your own and only the last pass into the target.
- The multisampled and depth buffers follow the window's size. wgpu-native has no memoryless textures, so on Apple GPUs they take real memory: store with `Discard` all the same.
- Return true to animate: one frame per display refresh, 120 Hz on ProMotion devices included. Return false and a frame is drawn only when the page or an input hook asks, or on `nk_app_redraw()`.

**Page over the scene.** Put a full-size `<canvas>` first in a `position:relative` root and the interface over it in a `position:absolute; inset:0; pointer-events:none` layer whose panels have `pointer-events:auto`. The canvas draws nothing: it marks what belongs to the app.

**Input.** A press belongs to what is on top where it starts, until it ends: elements over the canvas get theirs, the canvas the rest, at the same time with different fingers. Hooks return true to have a frame drawn.
- `canvas_touch`: each finger with an id, began/moved/ended/cancelled, page units, time in seconds on the clock of `t` in `draw`.
- `canvas_mouse`: buttons, movement, wheel, trackpad pinch. `nk_app_capture_mouse(true)` hides the pointer and sends only movement, unaccelerated on Windows (mouse look); let go on Escape.
- `key`: physical keys (`NK_CODE_*`, USB HID codes), down and up, except while a text field has the focus.
- `gamepad`: controllers, with `nk_app_pad_rumble`. Build with `-DNANOKIT_GAMEPAD=ON`; off by default so other apps stay small.
- iPad: mouse and trackpad arrive as touches unless the Info.plist (`PLIST_EXTRA`) has `UIApplicationSupportsIndirectInputEvents`; `GCSupportsControllerUserInteraction` declares controller support. See `examples/scene-Info.plist.in`.

**Window and frame rate (desktop).**
- `nk_app_set_present`: vsync (the default), newest frame without tearing, or at once; a limit in frames per second; how many frames may queue. Ask `nk_app_can_present` what to offer in a settings page. For a G-Sync or FreeSync display use `NK_PRESENT_NOW` with `max_fps` about 3 % under `nk_app_refresh_rate()`.
- `nk_app_set_fullscreen` or `data-action="window-fullscreen"`: borderless full screen. The page gets `nanokit.on('fullscreen', on => ...)`, e.g. to hide its titlebar.
- Windows: `scale_page` makes a page unit follow the monitor's scaling (150 % and so on), also when the window moves to another monitor. `gpu_want.window_swapchain` lets full-screen frames skip the compositor. Both are off by default, and apps without them behave as before.

**Sound.** `-DNANOKIT_AUDIO=ON` builds SDL's audio in: `#include <SDL3/SDL_audio.h>`, `SDL_InitSubSystem(SDL_INIT_AUDIO)`, `SDL_OpenAudioDeviceStream`. nanokit has no mixer. Set both options before `add_subdirectory(libs/nanokit)`.
