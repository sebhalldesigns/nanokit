/***************************************************************
**
** Nanokit Header File
**
** File         :  scroll.h
** Module       :  scroll
** Author       :  SH
** Created      :  2026-12-09 (YYYY-MM-DD)
** License      :  MIT
** Description  :  Per-element scroll state and the small bit of physics
**                 (1:1 drag, momentum) used by layout.c
**
***************************************************************/

#ifndef SCROLL_H
#define SCROLL_H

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

/* State of one element, indexed by DOM node. Offsets survive restyles (the Yoga tree is
   rebuilt from scratch), extents are refreshed by every layout pass. */
typedef struct
{
    float x, y;         /* scroll offset (scrollLeft/scrollTop) */
    float vw, vh;       /* client size: border box minus borders */
    float cw, ch;       /* content size, measured from the padding box origin */
    bool on;            /* overflow auto|scroll on some axis: a scroll container */
    bool ax, ay;        /* axes the user may scroll */
} scroll_t;

/***************************************************************
** MARK: FUNCTION DEFS
***************************************************************/

void scroll_reset_all(void);
void scroll_reset(nk_node_t n);
scroll_t *scroll_of(nk_node_t n);           /* NULL if out of range */

/* Layout pass: scroll_begin_pass() forgets all extents, scroll_set_extent() records one
   container and clamps its offset, scroll_end_pass() zeroes offsets of non-containers. */
void scroll_begin_pass(void);
void scroll_set_extent(nk_node_t n, bool ax, bool ay, float vw, float vh, float cw, float ch);
void scroll_end_pass(void);

float scroll_max_x(const scroll_t *s);
float scroll_max_y(const scroll_t *s);
/* Set the offset, clamped, bypassing physics (wheel, JS, native scroll views). True if it moved. */
bool scroll_set(nk_node_t n, float x, float y);
/* Same without clamping: a native scroll view may rubber-band past the edges. */
bool scroll_set_raw(nk_node_t n, float x, float y);
/* n is being driven through scroll_set_raw (NK_NODE_NONE: nothing is): relayouts leave its offset alone. */
void scroll_hold(nk_node_t n);

/* Monotonic milliseconds. */
double scroll_now_ms(void);

/* Touch drag on container n: content follows the pointer 1:1; release starts momentum. */
void scroll_drag_begin(nk_node_t n, float px, float py);
bool scroll_drag_move(float px, float py);
void scroll_drag_end(void);
bool scroll_dragging(void);
void scroll_stop(void);

/* Advance momentum to t (seconds). True while anything animates (momentum, indicator fade). */
bool scroll_tick(double t);

/* Opacity (0..1) of n's scrollbar indicator: shown briefly after it scrolled. */
float scroll_indicator_alpha(nk_node_t n);

#ifdef __cplusplus
}
#endif

#endif /* SCROLL_H */
