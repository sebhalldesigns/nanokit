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

/* Content box {x, y, w, h} of a laid-out element in page units (false if it has no box). */
bool nk_node_rect(nk_node_t n, float out[4]);

/* If JS changed the DOM since the last call: restyle + relayout. True if it did. */
bool nk_layout_refresh(void);

#ifdef __cplusplus
}
#endif

#endif /* LAYOUT_H */
