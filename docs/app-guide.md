# Writing a nanokit app UI

One codebase runs in a normal browser (web build) and in nanokit (desktop). Write plain HTML/CSS/vanilla JS, but stay inside the subset in [html-css-subset.md](html-css-subset.md). If it looks right in Chrome AND uses only listed features, it will look right in nanokit.

## Layout of the UI folder (`UI` in `nanokit_add_app`)
- `index.html` - the entry page (or whatever `ENTRY` names). Link CSS with `<link rel="stylesheet" href="style.css">` (paths relative to the UI folder, no `..`); inline `<style>` also works.
- Everything under the UI folder is compiled into the executable at build time (`cmake/embed.cmake`, `nk_embed_resources`): the exe reads no UI files at runtime. After adding or removing files re-run the cmake build (edits to existing files rebuild automatically).
- `style.css`, `main.js` – split by feature later (`panels.css`, ...). No build step, no bundler, no framework, no npm.

## HTML rules
- Only `div p span button` (+ text). Use classes for everything; ids only for JS hooks.
- No `<img>`, `<input>`, `<svg>` yet (`<canvas>` below) (viewport element and icons are planned; use a placeholder `div.viewport`).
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
- Sizes in `px`, `rem`, `%`. Colours as `#rrggbb`/`rgb()`/`rgba()`. No gradients, shadows, transitions, animations, media queries, `calc()`, `position`, grid, `float`, pseudo-elements, `var()` (var() coming).
- State styling only via `:hover` and `:active` (and classes you toggle from JS, e.g. `.selected`).
- Text: one bundled font. `font-size`, `font-weight` (normal|bold), `line-height`, `text-align` only.

## JS rules (nanokit embeds QuickJS-ng)
- `<script>` (inline or `src="x.js"`, path relative to the UI folder) runs when the page loads, after the DOM is built; place it at the end of `<body>`. Scripts are classic (not modules), synchronous.
- DOM available: `document.getElementById/querySelector/querySelectorAll` (selectors from the CSS subset, no :hover), `document.body`; elements: `textContent` (get/set), `id`, `className`, `tagName`, `parentElement`, `classList.add/remove/toggle/contains`, `getAttribute/setAttribute/removeAttribute/hasAttribute`, `style.<prop> = ...` / `style.setProperty` (writes the inline `style` attribute), `querySelector(All)` scoped to the element, `addEventListener/removeEventListener` for `click`, `pointerdown`, `pointerup`, `pointermove` (events bubble; event has `target`, `currentTarget`, `clientX/Y`, `stopPropagation()`). `console.log/warn/error`.
- Not available (yet): `createElement/appendChild/remove`, `innerHTML`, `fetch`, `setTimeout/requestAnimationFrame`, `localStorage`. Changing the DOM restyles and relayouts the page after the current event; no manual redraw.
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

## Viewport (`<canvas>`)
`examples/pages/viewport.html` has a `<canvas id="view">`. nanokit lays it out like any box (border, radius, flex); the host renders into it and hands back a texture: `nk_canvas_rect("view", &r)` for the size, render offscreen with WebGPU, wrap the view with `nvg_wgpu_wrap_view`, then `nk_canvas_set_image("view", img)` (see `examples/cube.c`, a spinning MSAA cube). On the web `examples/pages/cube.js` draws the same cube into the real canvas with WebGPU (skipped where `navigator.gpu` is absent, i.e. on nanokit).
- Native: `build\win-clangcl\bin\nk_demo.exe --page viewport.html` (renders continuously while the page has a canvas; drag on the cube to orbit)
- Web: `python -m http.server 8099 -d examples/pages`, open `http://127.0.0.1:8099/viewport.html`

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
`cmake --preset win-clangcl` builds `myapp.exe` (UI embedded; flags `--page`, `--shot out.bmp [--size WxH] [--click X,Y]`); `cmake --preset web` builds `www/`. Optional hooks: `gpu_init`, `frame` (render `<canvas>` content each frame; return true to animate) and `canvas_drag` (desktop). `examples/demo_app.c` is a complete example.

## Canvas2D subset (`getContext('2d')`)
A `<canvas>` also takes plain 2D drawing from page scripts, the same code as in a browser. Calls are recorded per canvas and replayed with NanoVG, clipped to the content box, when the page paints (`src/canvas/canvas2d.c`). Supported: `beginPath moveTo lineTo arc rect closePath stroke fill fillRect strokeRect fillText save restore translate scale rotate setTransform`, `clearRect` (full-canvas clear resets the list; partial clears are ignored), and the properties `fillStyle strokeStyle lineWidth font` (size only) `textAlign textBaseline globalAlpha`. Not supported: dashes, gradients, `measureText` (rough estimate), `lineCap/lineJoin`, curves.
Also provided for it: `canvas.clientWidth/clientHeight/width/height`, `getBoundingClientRect`, `requestAnimationFrame` (runs just before the next paint, after layout, so sizes are valid), `window.addEventListener('resize')`, pointer events with `offsetX/offsetY/button/buttons` (a press on a canvas captures the drag), `wheel` (`deltaY`) and `document` `keydown/keyup` (`key`). Headless checks: `--drag X0,Y0,X1,Y1` next to `--click`.
