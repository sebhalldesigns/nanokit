/***************************************************************
**
** Nanokit Header File
**
** File         :  canvas2d.h
** Module       :  canvas
** Author       :  SH
** Created      :  2026-12-13 (YYYY-MM-DD)
** License      :  MIT
** Description  :  Canvas2D subset: per-<canvas> command lists recorded from JS, replayed with NanoVG
**
***************************************************************/

#ifndef CANVAS2D_H
#define CANVAS2D_H

#ifdef __cplusplus
extern "C" {
#endif

/***************************************************************
** MARK: INCLUDES
***************************************************************/

#include <dom/dom.h>
#include <nanovg.h>
#include <stdbool.h>

/***************************************************************
** MARK: CONSTANTS & MACROS
***************************************************************/

/***************************************************************
** MARK: TYPEDEFS
***************************************************************/

/* Opcodes shared with the JS prelude (js.c): keep the two lists in the same order. */
typedef enum
{
    NK_C2D_RESET,        /* clearRect over the whole canvas: drops the list */
    NK_C2D_SAVE, NK_C2D_RESTORE,
    NK_C2D_TRANSLATE, NK_C2D_SCALE, NK_C2D_ROTATE,
    NK_C2D_SET_TRANSFORM,    /* a b c d e f */
    NK_C2D_BEGIN_PATH, NK_C2D_CLOSE_PATH,
    NK_C2D_MOVE_TO, NK_C2D_LINE_TO,
    NK_C2D_ARC,              /* x y r a0 a1 anticlockwise */
    NK_C2D_RECT,
    NK_C2D_STROKE, NK_C2D_FILL,
    NK_C2D_FILL_RECT, NK_C2D_STROKE_RECT,
    NK_C2D_FILL_TEXT,        /* x y + string */
    NK_C2D_SET_FILL, NK_C2D_SET_STROKE,   /* r g b a (0..255) */
    NK_C2D_SET_LINE_WIDTH, NK_C2D_SET_FONT_SIZE, NK_C2D_SET_ALPHA,
    NK_C2D_SET_TEXT_ALIGN    /* NanoVG align flags */
} nk_c2d_op_t;

/***************************************************************
** MARK: FUNCTION DEFS
***************************************************************/

/* A new page is loading: forget every canvas. */
void nk_c2d_reset(void);

/* Append one op to the canvas's list (silently dropped when the list is full). */
void nk_c2d_record(nk_node_t canvas, int op, const double *a, int n, const char *str);

/* Replay the canvas's list clipped to the content box (x, y, w, h), using `font` for text. */
void nk_c2d_paint(NVGcontext *vg, int font, nk_node_t canvas, float x, float y, float w, float h);

/* True if anything was recorded (or a redraw was requested) since the last call. */
bool nk_c2d_take_dirty(void);
void nk_c2d_mark_dirty(void);

#ifdef __cplusplus
}
#endif

#endif /* CANVAS2D_H */
