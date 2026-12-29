/***************************************************************
**
** Nanokit Header File
**
** File         :  js.h
** Module       :  js
** Author       :  SH
** Created      :  2026-12-06 (YYYY-MM-DD)
** License      :  MIT
** Description  :  Internal hooks of the JS bridge (QuickJS-ng) used by layout.c
**
***************************************************************/

#ifndef JS_H
#define JS_H

#ifdef __cplusplus
extern "C" {
#endif

/***************************************************************
** MARK: INCLUDES
***************************************************************/

#include <dom/dom.h>
#include <stdbool.h>
#include <stdint.h>

/***************************************************************
** MARK: CONSTANTS & MACROS
***************************************************************/

/* Event types, in the order of the prelude's TYPES table. */
enum { EV_POINTERDOWN, EV_POINTERUP, EV_POINTERMOVE, EV_CLICK, EV_INPUT, EV_CHANGE, EV_FOCUS, EV_BLUR, EV_KEYDOWN, EV_TRANSITIONEND, EV_POINTERCANCEL, EV_COUNT };

/***************************************************************
** MARK: TYPEDEFS
***************************************************************/

/***************************************************************
** MARK: FUNCTION DEFS
***************************************************************/

/* A new document is being loaded: drop the JS context of the old one. */
void nk_js_page_reset(void);

/* A page has been loaded: tells it what the host said before it was there (safearea). */
void nk_js_page_shown(void);

/* Run the document's <script> elements in order (inline, or src= via nk_resource).
   Creates the JS context on demand; does nothing for pages without scripts. */
void nk_js_run_page_scripts(void);

/* True once if JS changed the DOM since the last call. */
bool nk_js_take_dirty(void);

/* Pointer events, called after layout.c updated hover/active. `n` is the element
   under the pointer (or NK_NODE_NONE). Each returns true if the page changed. */
bool nk_js_pointer_down(nk_node_t n, float x, float y);
bool nk_js_pointer_move(nk_node_t n, float x, float y);
bool nk_js_pointer_up(nk_node_t pressed, nk_node_t at, float x, float y);
bool nk_js_pointer_cancel(nk_node_t n);
/* The other fingers: EV_POINTERDOWN, EV_POINTERMOVE, EV_POINTERUP or EV_POINTERCANCEL with a pointerId of their own. */
bool nk_js_finger(int type, nk_node_t n, int id, float x, float y);

/* Fire one of the EV_* events at target (focus/blur don't bubble). key/mods for keydown (key may be NULL).
   *prevented (may be NULL) is set if a handler called preventDefault. True if any listener could run. */
bool nk_js_fire(int type, nk_node_t target, const char *key, unsigned mods, bool *prevented);

/* Node reclamation: true if JS detached nodes since the last collection. nk_js_gc_roots sets
   keep[n] for every node a live JS wrapper refers to; with `full` it first lets wrappers of
   detached nodes become collectable and runs the JS GC. */
bool nk_js_gc_wanted(void);
void nk_js_gc_roots(uint8_t *keep, bool full);

#ifdef __cplusplus
}
#endif

#endif /* JS_H */
