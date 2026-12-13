/***************************************************************
**
** Nanokit Header File
**
** File         :  style.h
** Module       :  style
** Author       :  SH
** Created      :  2026-12-06 (YYYY-MM-DD)
** License      :  MIT
** Description  :  Selector matching, cascade and inheritance
**
***************************************************************/

#ifndef STYLE_H
#define STYLE_H

#ifdef __cplusplus
extern "C" {
#endif

/***************************************************************
** MARK: INCLUDES
***************************************************************/

#include <css/css.h>

/***************************************************************
** MARK: TYPEDEFS
***************************************************************/

/* Computed style of one node: one value per property. unit == NK_UNIT_NONE
   means "not set" (use the property's initial value at layout time).
   Lengths stay in their original unit (px/%/rem/em) except FONT_SIZE, which
   is always resolved to NK_UNIT_PX. */
typedef struct
{
    nk_css_value_t v[NK_PROP_COUNT];
} nk_style_t;

/***************************************************************
** MARK: FUNCTION DEFS
***************************************************************/

/* The UA stylesheet source (div/p/button defaults etc). */
extern const char *const nk_ua_css;

/* Compute styles for every node in dom into out[0..dom->node_count).
   sheet: UA rules first, then author rules in document order; the first
   `ua_rule_count` rules are UA origin and lose to ANY author rule regardless
   of specificity. Cascade order within an origin: specificity, then source
   order; inline style="" attribute beats all author rules.
   hover/active: node under the pointer / pressed (NK_NODE_NONE if none);
   `:hover` matches that node and its ancestors.
   Inherited props: COLOR, FONT_SIZE, FONT_WEIGHT, FONT_FAMILY, LETTER_SPACING (px), WHITE_SPACE, LINE_HEIGHT, TEXT_ALIGN.
   Root: font-size 16px, color 0x000000FF, line-height/font-weight unset.
   FONT_SIZE em/% resolve against the parent's font size, rem against 16px.
   TEXT nodes get the inherited properties of their parent, all others unset. */
void nk_style_resolve(const nk_dom_t *dom, const nk_sheet_t *sheet, uint32_t ua_rule_count,
                      nk_node_t hover, nk_node_t active, nk_style_t *out);

/* The element :focus matches in later nk_style_resolve calls (NK_NODE_NONE: none). */
void nk_style_set_focus(nk_node_t n);

/* Viewport width in px for @media (min-width / max-width) rules; rules outside their range are
   skipped by nk_style_resolve. nk_style_media_state() is a hash of which media rules are on:
   when it changes after a resize, the styles must be resolved again. */
void nk_style_set_viewport(float width);
uint32_t nk_style_media_state(const nk_sheet_t *sheet);

/* True if `sel` (from a sheet parsed by nk_css_parse) matches `node`; no :hover/:active state.
   Used by the JS bridge for querySelector. */
bool nk_style_selector_match(const nk_dom_t *dom, const nk_sheet_t *sheet, const nk_selector_t *sel, nk_node_t node);

#ifdef __cplusplus
}
#endif

#endif /* STYLE_H */
