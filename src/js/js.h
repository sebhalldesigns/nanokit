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

/***************************************************************
** MARK: CONSTANTS & MACROS
***************************************************************/

/***************************************************************
** MARK: TYPEDEFS
***************************************************************/

/***************************************************************
** MARK: FUNCTION DEFS
***************************************************************/

/* A new document is being loaded: drop the JS context of the old one. */
void nk_js_page_reset(void);

/* Run the document's <script> elements in order (inline, or src= via nk_resource).
   Creates the JS context on demand; does nothing for pages without scripts. */
void nk_js_run_page_scripts(void);

/* True once if JS changed the DOM since the last call. */
bool nk_js_take_dirty(void);

/* Pointer events, called after layout.c updated hover/active. `n` is the element
   under the pointer (or NK_NODE_NONE). Each returns true if the page changed. */
bool nk_js_pointer_down(nk_node_t n, float x, float y, int button);
bool nk_js_pointer_move(nk_node_t n, float x, float y);
bool nk_js_pointer_up(nk_node_t pressed, nk_node_t at, float x, float y, int button);
bool nk_js_wheel(nk_node_t n, float x, float y, float dy);
bool nk_js_key(const char *key, bool down);   /* DOM KeyboardEvent.key names; goes to document listeners */

/* Called by nk_paint after layout, before drawing: runs requestAnimationFrame callbacks and
   resize listeners, so pages draw their canvases at the right size. */
void nk_js_frame(float w, float h);

#ifdef __cplusplus
}
#endif

#endif /* JS_H */
