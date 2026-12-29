/***************************************************************
**
** Nanokit Header File
**
** File         :  svg.h
** Module       :  render
** Author       :  SH
** Created      :  2026-12-29 (YYYY-MM-DD)
** License      :  MIT
** Description  :  Small pictures: draws the content of an inline <svg> with NanoVG
**
***************************************************************/

#ifndef NK_SVG_H
#define NK_SVG_H

/***************************************************************
** MARK: INCLUDES
***************************************************************/

#include <stddef.h>
#include <stdint.h>
#include <nanovg.h>

#ifdef __cplusplus
extern "C" {
#endif

/***************************************************************
** MARK: CONSTANTS & MACROS
***************************************************************/

/***************************************************************
** MARK: TYPEDEFS
***************************************************************/

/***************************************************************
** MARK: FUNCTION DEFS
***************************************************************/

/* Draw `body` (what is between <svg ...> and </svg>) fitted and centred in the box x, y, w, h. view_box: the
   viewBox attribute, "" for 0 0 24 24. color: 0xRRGGBBAA for currentColor. Drawn: path, circle, ellipse, rect, line,
   polyline, polygon and g with fill, stroke, stroke-width, stroke-linecap/-linejoin, opacity, fill-/stroke-opacity
   and transform. Always the nonzero fill rule. No gradients, clips, text, <use> or style="". Parsed on
   every paint (a picture of 2 KB takes microseconds). */
void nk_svg_paint(NVGcontext *vg, const char *body, const char *view_box, uint32_t color, float x, float y, float w, float h);

#ifdef __cplusplus
}
#endif

#endif /* NK_SVG_H */
