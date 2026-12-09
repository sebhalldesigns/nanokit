/***************************************************************
**
** Nanokit Header File
**
** File         :  nanokit.h
** Module       :  nanokit
** Author       :  SH
** Created      :  2026-12-06 (YYYY-MM-DD)
** License      :  MIT
** Description  :  Nanokit public C API (HTML/CSS UI toolkit)
**
***************************************************************/

#ifndef NANOKIT_H
#define NANOKIT_H

#ifdef __cplusplus
extern "C" {
#endif

/***************************************************************
** MARK: INCLUDES
***************************************************************/

#include <stdbool.h>
#include <stddef.h>
#include <nanovg.h>
#include <nk_app.h>

/***************************************************************
** MARK: FUNCTION DEFS
***************************************************************/

/* Embedded resources (files compiled into the executable by nk_embed_resources). */
typedef struct
{
    const char *name;               /* path relative to the embedded dir, '/' separated */
    const unsigned char *data;      /* NUL-terminated for convenience */
    size_t size;                    /* without the NUL */
} nk_resource_t;

/* Register the generated table (terminated by a {0,0,0} entry). */
void nk_set_resources(const nk_resource_t *table, size_t count);
const unsigned char *nk_resource(const char *name, size_t *size);

/* One-time init. vg: the NanoVG context the host draws with (e.g. from
   nvg_wgpu_create). font_regular/font_bold: TTF paths, or NULL, NULL for the built-in
   Inter (SIL OFL 1.1, thirdparty/inter) that is compiled into the library. */
bool nk_init(NVGcontext *vg, const char *font_regular, const char *font_bold);

/* Replace the document: parse HTML (+ its <style> elements), resolve styles,
   build the layout tree. Extra author CSS (linked files) via nk_add_css()
   BEFORE nk_load_html is not supported; call nk_add_css() then nk_reload(). */
bool nk_load_html(const char *html, size_t len);
/* Load a page from the embedded resources; <link rel=stylesheet href=...> is
   resolved against them too. */
bool nk_load_resource(const char *name);
bool nk_add_css(const char *css, size_t len);   /* appended after UA, before <style> */

/* Lay out for a viewport of width x height logical pixels. Cheap on resize. */
void nk_layout(float width, float height);

/* ---- Pointer input. Coordinates are in the same logical pixels as nk_layout(). ----
   The pointer functions return true when the page's appearance changed (hover/active
   styles): the host should then redraw. */
bool nk_pointer_move(float x, float y);
bool nk_pointer_down(float x, float y);
bool nk_pointer_up(float x, float y);   /* press+release on the same data-action element fires the handler */
bool nk_pointer_leave(void);

/* ---- Scrolling. Elements with overflow auto|scroll (overflow-x/-y too) clip their content,
   which keeps its natural size, and paint/hit-test it shifted by their scroll offset. ---- */
/* Mouse wheel / trackpad at (x,y): scrolls the innermost scrollable under the point. dx,dy in page units. Returns true if a redraw is needed. */
bool nk_wheel(float x, float y, float dx, float dy);
/* Touch mode: when on, a pointer drag of more than ~8 px that starts inside a scrollable scrolls it
   (and cancels the press: no :active, no click), with momentum on release. Off by default (desktop mouse). */
void nk_set_touch_input(bool on);
/* Advance animations (scroll momentum) to time t (seconds). Returns true while still animating: keep calling each frame. */
bool nk_tick(double t);

/* For hosts that drive scrolling natively (e.g. a UIScrollView): a scrollable is identified by an
   int handle (valid until the element is removed or the page reloads). */
typedef struct { float x, y, w, h; } nk_rect_t;
/* Handle of the innermost scrollable under the point whose content overflows, or -1. */
int nk_scrollable_at(float x, float y);
/* Its client box (viewport) in page units, content size and current offset (any out pointer may be NULL). */
bool nk_scroll_info(int h, nk_rect_t *viewport, float *content_w, float *content_h, float *off_x, float *off_y);
/* Set the offset directly, bypassing physics. NOT clamped, so a native scroll view can rubber-band
   (content simply shifts inside the clip); the next relayout clamps it. Returns true if a redraw is needed. */
bool nk_scroll_set(int h, float off_x, float off_y);

/* Clicking an element (or a descendant) that has a data-action="name" attribute calls this
   with "name". Hosts implement window-minimize / window-maximize / window-close etc. */
typedef void (*nk_action_fn)(const char *action, void *user);
void nk_set_action_handler(nk_action_fn fn, void *user);

/* What lies under a point, for window chrome: CSS `app-region: drag` (inherited,
   `no-drag` opts out) marks areas that should drag the window. */
/* NK_REGION_MAXIMIZE: the element whose data-action is "window-maximize" (hosts report it to the OS
   so Windows 11 shows its snap-layouts flyout on hover). */
typedef enum { NK_REGION_CLIENT, NK_REGION_DRAG, NK_REGION_MAXIMIZE } nk_region_t;
nk_region_t nk_region_at(float x, float y);

/* <canvas id="..."> is a host-rendered viewport. nk_canvas_rect gives its content box in page
   units after nk_layout (false if absent/not laid out); the host renders it however it likes
   (WebGPU, offscreen) and hands the result back as a NanoVG image, which nk_paint then draws
   inside the box (honouring border-radius). Pass image 0 to clear. */
bool nk_canvas_rect(const char *id, nk_rect_t *out);
void nk_canvas_set_image(const char *id, int image);
const char *nk_canvas_at(float x, float y);     /* id of the canvas under a point (valid until the next load), or NULL */

/* Issue NanoVG drawing calls for the laid-out page. Call between nvgBeginFrame/EndFrame. */
void nk_paint(void);

/* ---- JS bridge (QuickJS-ng). Page <script> elements (inline, or src= from the embedded
   resources) run inside nk_load_html, after the DOM is built and before the first style pass;
   pages without scripts never create a JS context. JS sees a small DOM subset (document.
   querySelector/querySelectorAll/getElementById/createElement; element textContent, classList, get/setAttribute,
   style, appendChild/insertBefore/removeChild/remove/children/innerHTML=, scrollTop/scrollLeft,
   addEventListener for click/pointerdown/pointerup/pointermove; see docs/app-guide.md), console.log, and the
   nanokit bridge: nanokit.call(name, argsJson) -> value, nanokit.on(event, cb) -> unsubscribe.
   argsJson is JSON text (a string) or any JSON-able value; the result is the handler's JSON, parsed. ---- */

/* A command handler: args_json is the JSON text of the argument (or "null"). Return JSON text valid
   until the next call, or NULL for "undefined". */
typedef const char *(*nk_js_command_fn)(const char *args_json, void *user);

bool nk_js_init(void);                                  /* optional: scripts/eval create the context on demand */
bool nk_js_register(const char *name, nk_js_command_fn fn, void *user);   /* works before and after init */
bool nk_js_eval(const char *src, const char *name);     /* false if it threw (message goes to stderr) */
bool nk_js_emit(const char *event, const char *json);   /* C -> JS: calls nanokit.on(event) callbacks; true if the page changed */
/* After nk_js_eval (or anything else that ran JS): if the DOM changed, restyle + relayout and
   return true: the host should then redraw. The pointer functions and nk_js_emit do this themselves. */
bool nk_js_refresh(void);

#ifdef __cplusplus
}
#endif

#endif /* NANOKIT_H */
