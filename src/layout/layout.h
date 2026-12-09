/***************************************************************
**
** Nanokit Header File
**
** File         :  layout.h
** Module       :  layout
** Author       :  SH
** Created      :  2026-12-06 (YYYY-MM-DD)
** License      :  MIT
** Description  :  Internal hooks of the layout module for the JS bridge
**
***************************************************************/

#ifndef LAYOUT_H
#define LAYOUT_H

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

/* The live document. */
nk_dom_t *nk_layout_dom(void);

/* If JS changed the DOM since the last call: restyle + relayout. True if it did. */
bool nk_layout_refresh(void);

/* Free detached nodes nobody holds (JS wrappers, hover/active/touch state) and compact the DOM.
   full: also run the JS garbage collector first (not from inside a JS native call). */
void nk_layout_gc(bool full);

#ifdef __cplusplus
}
#endif

#endif /* LAYOUT_H */
