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
#include <stdint.h>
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

/* Optional on-disk overlay: with a non-NULL dir, nk_resource() (so the entry page, linked CSS and
   script src=) tries <dir>/<name> first and falls back to the embedded copy. NULL turns it off; the
   string is copied. Paths that are absolute or contain ".." are never read from disk. Call it before
   the page loads (an app's init hook runs before). The pointer nk_resource() returns for a disk file is owned by nanokit and valid only until the next
   lookup of the same path. No-op on the web target. */
void nk_resources_set_dir(const char *dir);
const char *nk_resources_dir(void);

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
bool nk_pointer_cancel(void);           /* the system took the touch away: like leave, and JS gets `pointercancel` */
/* The fingers after the first, for pages that pinch: only JS hears of them, as pointer events with this pointerId
   (2..NK_FINGERS) at the element they came down on. No click, :active or scrolling. */
enum { NK_FINGERS = 5 };
bool nk_finger_down(int id, float x, float y);
bool nk_finger_move(int id, float x, float y);
bool nk_finger_up(int id, float x, float y, bool cancelled);

/* ---- Scrolling. Elements with overflow auto|scroll (overflow-x/-y too) clip their content,
   which keeps its natural size, and paint/hit-test it shifted by their scroll offset. ---- */
/* Mouse wheel / trackpad at (x,y): scrolls the innermost scrollable under the point. dx,dy in page units. Returns true if a redraw is needed. */
bool nk_wheel(float x, float y, float dx, float dy);
/* Touch mode: when on, a pointer drag of more than ~8 px that starts inside a scrollable scrolls it
   (and cancels the press: no :active, no click), with momentum on release. Off by default (desktop mouse). */
void nk_set_touch_input(bool on);
/* The pointer is a finger, and the host does the scrolling (iOS): nothing hovers, and :active shows only once the
   finger has rested a moment, so that starting to scroll doesn't flash the row under it. */
void nk_set_finger_input(bool on);
/* Advance animations (scroll momentum) to time t (seconds). Returns true while still animating: keep calling each frame. */
bool nk_tick(double t);

/* For hosts that drive scrolling natively (e.g. a UIScrollView): a scrollable is identified by an
   int handle (valid until the element is removed or the page reloads). */
typedef struct { float x, y, w, h; } nk_rect_t;
/* CSS `touch-action: none` is on the element under the point or one round it: a touch there never scrolls. */
bool nk_touch_action_none_at(float x, float y);
/* Handle of the innermost scrollable under the point whose content overflows, or -1. */
int nk_scrollable_at(float x, float y);
/* The scrollable a pan along one axis moves: the innermost that overflows that way. Vertically, when none does,
   the innermost vertical one all the same (a list always bounces, as on iOS). -1: none. */
int nk_scrollable_axis_at(float x, float y, bool horizontal);
/* While a native scroll view drives h, relayouts don't clamp its offset (it may be bouncing). -1: done. */
void nk_scroll_hold(int h);
/* Its client box (viewport) in page units, content size and current offset (any out pointer may be NULL). */
bool nk_scroll_info(int h, nk_rect_t *viewport, float *content_w, float *content_h, float *off_x, float *off_y);
/* Set the offset directly, bypassing physics. NOT clamped, so a native scroll view can rubber-band
   (content simply shifts inside the clip); the next relayout clamps it. Returns true if a redraw is needed. */
bool nk_scroll_set(int h, float off_x, float off_y);

/* ---- Text input: <input type=text|password> and <textarea>. A press on one focuses it (anything else
   blurs); the focused field takes keys and text. Hosts start the platform's text input while
   nk_focus_info() reports a field. ---- */
typedef enum
{
    NK_KEY_NONE, NK_KEY_ENTER, NK_KEY_ESCAPE, NK_KEY_BACKSPACE, NK_KEY_DELETE, NK_KEY_TAB,
    NK_KEY_LEFT, NK_KEY_RIGHT, NK_KEY_UP, NK_KEY_DOWN, NK_KEY_HOME, NK_KEY_END,
    NK_KEY_PAGE_UP, NK_KEY_PAGE_DOWN, NK_KEY_A, NK_KEY_C, NK_KEY_V, NK_KEY_X, NK_KEY_Z, NK_KEY_COUNT
} nk_key_t;
enum { NK_MOD_SHIFT = 1, NK_MOD_CTRL = 2, NK_MOD_ALT = 4, NK_MOD_GUI = 8 /* Cmd / Windows key: app hooks only */ };

/* A key press: fires JS keydown (event.key = nk_key_name) at the focused element (else the body), then,
   unless a handler called preventDefault (*prevented, may be NULL), edits the focused field: caret moves,
   shift selects, Ctrl+arrows/Backspace/Delete by word, Ctrl+A selects all, Enter adds a newline in a
   textarea. Clipboard keys are the host's job (nk_selection_text + nk_text_input). True: redraw. */
bool nk_key_down(nk_key_t key, unsigned mods, bool *prevented);
/* Committed text (UTF-8) from the platform: replaces the selection of the focused field, fires `input`. */
bool nk_text_input(const char *utf8);
const char *nk_key_name(nk_key_t key);              /* DOM KeyboardEvent.key: "Enter", "ArrowLeft", "a"... */
nk_key_t nk_key_from_name(const char *name);         /* inverse, also accepts "Left", "Up"...; NONE if unknown */
/* Selected text of the focused field (not NUL-terminated; valid until the next edit), or NULL. Passwords: NULL. */
const char *nk_selection_text(size_t *len);

typedef enum { NK_FIELD_NONE, NK_FIELD_TEXT, NK_FIELD_PASSWORD, NK_FIELD_TEXTAREA } nk_field_kind_t;
typedef struct
{
    nk_field_kind_t kind;
    nk_rect_t content;          /* content box in page units, after ancestors' scroll offsets */
    float font_size, line_height;
    uint32_t color;             /* text colour 0xRRGGBBAA */
    const char *value;          /* valid until the next edit */
    size_t len;
    uint32_t version;           /* changes whenever the value changes (typing, JS, nk_focus_set_value) */
    const char *placeholder;    /* or NULL */
    /* What a native editor needs to look exactly like nanokit's own text: */
    const char *font_file;      /* bundled font resource name, e.g. "Inter-Medium.ttf" */
    float letter_spacing;       /* px between glyphs */
    float baseline;             /* content box top to the first line's baseline, px (nanokit's placement) */
    float pad_l, pad_t, pad_r, pad_b;   /* padding: text is drawn (and clipped) under it */
    float scroll_x, scroll_y;   /* the text's scroll inside the content box */
    uint32_t caret, anchor;     /* selection as byte offsets into value (equal: no selection) */
} nk_focus_info_t;
/* The focused field, if any (kind NONE and false otherwise). */
bool nk_focus_info(nk_focus_info_t *out);
/* A native editor (iOS overlay) changed the focused field's text: store it and fire `input`. Returns true
   if the page needs a redraw (JS changed it, or the placeholder shows/hides); the native editor draws the text. */
bool nk_focus_set_value(const char *utf8);
bool nk_blur(void);                                  /* blur the focused field (fires change/blur) */
/* On: the host shows a native editor over the focused field, so nanokit draws neither its text nor a caret. */
void nk_set_native_text_editing(bool on);
/* Milliseconds until nanokit needs another frame without any input (the caret blink), or -1 for never.
   Hosts that sleep in their event loop wait at most this long. */
int nk_wake_ms(void);

/* Clicking an element (or a descendant) that has a data-action="name" attribute calls this
   with "name". Hosts implement window-minimize / window-maximize / window-close etc. */
typedef void (*nk_action_fn)(const char *action, void *user);
void nk_set_action_handler(nk_action_fn fn, void *user);
/* Whether the page has an element with this data-action (hosts: a page with its own window-close button draws the
   window's titlebar itself). */
bool nk_has_action(const char *action);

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
const char *nk_canvas_at(float x, float y);     /* id of the canvas under a point (valid until the next load), or NULL (another element covers it) */

/* Where an element is on screen, for hosts that place a native view over it (a map, a video): call it
   each frame after nk_layout and move the view to match, so it follows scrolling.
   box: the border box in page units, after ancestors' scroll offsets.
   clip: the visible part of box: clipped by every ancestor with overflow other than visible and by the
   viewport, exactly as nk_paint clips (w or h is 0 when scrolled fully out of view).
   radius: the element's border-radius in page units.
   False (all zero) if no rendered element has this id: none, or display:none on it or an ancestor. */
typedef struct
{
    nk_rect_t box;
    nk_rect_t clip;
    float radius;
} nk_element_rect_t;
bool nk_element_rect(const char *id, nk_element_rect_t *out);

/* The host draws the page over something else (nk_app_def_t.draw): what the page leaves transparent has to stay so. */
void nk_set_page_transparent(bool on);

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
/* Told about every uncaught error in the page's scripts (message, stack; "" if none), also while the page loads. */
typedef void (*nk_js_error_fn)(const char *message, const char *stack, void *user);
void nk_js_set_error_handler(nk_js_error_fn fn, void *user);
bool nk_js_eval(const char *src, const char *name);     /* false if it threw (message goes to stderr) */
bool nk_js_emit(const char *event, const char *json);   /* C -> JS: calls nanokit.on(event) callbacks; true if the page changed */
/* After nk_js_eval (or anything else that ran JS): if the DOM changed, restyle + relayout and
   return true: the host should then redraw. The pointer functions and nk_js_emit do this themselves. */
bool nk_js_refresh(void);

#ifdef __cplusplus
}
#endif

#endif /* NANOKIT_H */
