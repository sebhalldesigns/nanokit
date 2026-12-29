/***************************************************************
**
** Nanokit Header File
**
** File         :  css.h
** Module       :  css
** Author       :  SH
** Created      :  2026-12-06 (YYYY-MM-DD)
** License      :  MIT
** Description  :  Nanokit CSS parser interface (subset, see docs/html-css-subset.md)
**
***************************************************************/

#ifndef CSS_H
#define CSS_H

#ifdef __cplusplus
extern "C" {
#endif

/***************************************************************
** MARK: INCLUDES
***************************************************************/

#include <dom/dom.h>

/***************************************************************
** MARK: CONSTANTS & MACROS
***************************************************************/

#define NK_CSS_MAX_COMPOUNDS 4      /* parts in one complex selector */
#define NK_CSS_MAX_CLASSES   4      /* classes in one compound */

/***************************************************************
** MARK: TYPEDEFS
***************************************************************/

typedef enum
{
    NK_PROP_NONE,
    NK_PROP_DISPLAY, NK_PROP_FLEX_DIRECTION, NK_PROP_FLEX_WRAP,
    NK_PROP_FLEX_GROW, NK_PROP_FLEX_SHRINK, NK_PROP_FLEX_BASIS,
    NK_PROP_JUSTIFY_CONTENT, NK_PROP_ALIGN_ITEMS, NK_PROP_ALIGN_SELF,
    NK_PROP_ROW_GAP, NK_PROP_COLUMN_GAP,
    NK_PROP_WIDTH, NK_PROP_HEIGHT,
    NK_PROP_MIN_WIDTH, NK_PROP_MIN_HEIGHT, NK_PROP_MAX_WIDTH, NK_PROP_MAX_HEIGHT,
    NK_PROP_MARGIN_TOP, NK_PROP_MARGIN_RIGHT, NK_PROP_MARGIN_BOTTOM, NK_PROP_MARGIN_LEFT,
    NK_PROP_PADDING_TOP, NK_PROP_PADDING_RIGHT, NK_PROP_PADDING_BOTTOM, NK_PROP_PADDING_LEFT,
    NK_PROP_BORDER_TOP_WIDTH, NK_PROP_BORDER_RIGHT_WIDTH,
    NK_PROP_BORDER_BOTTOM_WIDTH, NK_PROP_BORDER_LEFT_WIDTH,
    NK_PROP_BORDER_COLOR, NK_PROP_BORDER_RADIUS,
    NK_PROP_BACKGROUND_COLOR, NK_PROP_COLOR, NK_PROP_OVERFLOW,
    NK_PROP_FONT_SIZE, NK_PROP_FONT_WEIGHT, NK_PROP_LINE_HEIGHT, NK_PROP_TEXT_ALIGN,
    NK_PROP_APP_REGION,  /* drag | no-drag: window dragging area (inherited) */
    NK_PROP_NK_ICON,     /* -nk-icon: built-in crisp glyph drawn in `color` (not inherited) */
    NK_PROP_OVERFLOW_X, NK_PROP_OVERFLOW_Y,  /* override `overflow` per axis when set */
    NK_PROP_FONT_FAMILY, /* keyword NK_KW_FAMILY_* (inherited) */
    NK_PROP_LETTER_SPACING, /* length (px after style resolve), or keyword normal (inherited) */
    NK_PROP_WHITE_SPACE,    /* normal | nowrap (inherited) */
    NK_PROP_TEXT_OVERFLOW,  /* clip | ellipsis */
    NK_PROP_LINE_CLAMP,     /* number of lines, or keyword none (-webkit-line-clamp) */
    NK_PROP_OPACITY,        /* number 0..1 (not inherited) */
    NK_PROP_TRANSLATE_X, NK_PROP_TRANSLATE_Y,   /* from `transform`: px or % of the element's own size */
    NK_PROP_TRANSITION_PROPS,   /* number: bit 1 = opacity, bit 2 = transform */
    NK_PROP_TRANSITION_MS,      /* number: duration in ms */
    NK_PROP_TRANSITION_EASE,    /* number: NK_EASE_* */
    NK_PROP_POSITION,       /* static | relative | absolute */
    NK_PROP_TOP, NK_PROP_RIGHT, NK_PROP_BOTTOM, NK_PROP_LEFT,
    NK_PROP_POINTER_EVENTS, /* auto | none (inherited) */
    NK_PROP_TOUCH_ACTION,   /* auto | none */
    NK_PROP_COUNT
} nk_prop_t;

typedef enum
{
    NK_UNIT_NONE,     /* decl invalid / unset */
    NK_UNIT_PX, NK_UNIT_PERCENT, NK_UNIT_REM, NK_UNIT_EM,
    NK_UNIT_NUMBER,   /* unitless (flex-grow, line-height, font-weight 700) */
    NK_UNIT_AUTO,
    NK_UNIT_KEYWORD,  /* .kw */
    NK_UNIT_COLOR     /* .rgba = 0xRRGGBBAA */
} nk_unit_t;

typedef enum
{
    NK_KW_NONE,
    NK_KW_BLOCK, NK_KW_FLEX, NK_KW_DISPLAY_NONE,
    NK_KW_ROW, NK_KW_COLUMN, NK_KW_ROW_REVERSE, NK_KW_COLUMN_REVERSE,
    NK_KW_NOWRAP, NK_KW_WRAP,
    NK_KW_FLEX_START, NK_KW_FLEX_END, NK_KW_CENTER,
    NK_KW_SPACE_BETWEEN, NK_KW_SPACE_AROUND, NK_KW_SPACE_EVENLY,
    NK_KW_STRETCH, NK_KW_BASELINE,
    NK_KW_VISIBLE, NK_KW_HIDDEN, NK_KW_SCROLL,
    NK_KW_NORMAL, NK_KW_BOLD,
    NK_KW_LEFT, NK_KW_RIGHT, NK_KW_TEXT_CENTER,
    NK_KW_DRAG, NK_KW_NO_DRAG,
    NK_KW_ICON_MIN, NK_KW_ICON_MAX, NK_KW_ICON_RESTORE, NK_KW_ICON_CLOSE,
    NK_KW_FAMILY_AUTO, NK_KW_FAMILY_TEXT, NK_KW_FAMILY_DISPLAY,  /* font-family: Inter (auto cut) | Inter Text | Inter Display */
    NK_KW_CLIP, NK_KW_ELLIPSIS, NK_KW_CLAMP_NONE,
    NK_KW_FAMILY_FACE, NK_KW_FAMILY_FACE_LAST = NK_KW_FAMILY_FACE + 3,  /* families of the page's own, see nk_css_faces */
    NK_KW_FAMILY_ICON, NK_KW_FAMILY_ICON_FILL, /* font-family: Phosphor | Phosphor Fill */
    NK_KW_STATIC, NK_KW_RELATIVE, NK_KW_ABSOLUTE, NK_KW_EVENTS_NONE, NK_KW_TOUCH_NONE
} nk_kw_t;

enum { NK_TRANS_OPACITY = 1, NK_TRANS_TRANSFORM = 2 };
enum { NK_EASE_EASE, NK_EASE_LINEAR, NK_EASE_IN, NK_EASE_OUT, NK_EASE_IN_OUT, NK_EASE_CUSTOM /* + i: nk_css_curve(i) */ };

typedef struct
{
    uint8_t unit;   /* nk_unit_t */
    uint8_t kw;     /* nk_kw_t */
    float num;
    uint32_t rgba;
} nk_css_value_t;

typedef struct
{
    uint8_t prop;   /* nk_prop_t (shorthands already expanded to longhands) */
    nk_css_value_t value;
} nk_decl_t;

typedef enum { NK_COMB_NONE, NK_COMB_DESCENDANT, NK_COMB_CHILD } nk_comb_t;

/* One compound selector, e.g. `div.a.b#c:hover`. `comb` says how this
   compound relates to the PREVIOUS (left) one; first compound uses NONE. */
typedef struct
{
    uint8_t comb;                   /* nk_comb_t */
    int8_t tag;                     /* nk_tag_t, or -1 for any (`*` / omitted) */
    nk_str_t id;                    /* len 0 = none; into sheet pool */
    uint8_t class_count;
    nk_str_t classes[NK_CSS_MAX_CLASSES];
    uint8_t hover;                  /* :hover */
    uint8_t active;                 /* :active */
    uint8_t focus;                  /* :focus (the focused element itself) */
} nk_compound_t;

typedef struct
{
    uint8_t count;
    nk_compound_t parts[NK_CSS_MAX_COMPOUNDS]; /* left to right; subject is last */
    uint32_t specificity;           /* (ids<<16)|(classes+pseudos<<8)|tags */
    uint32_t rule;                  /* index into sheet->rules */
} nk_selector_t;

typedef struct
{
    uint32_t decl_first;
    uint32_t decl_count;
    uint32_t order;                 /* source order, for cascade ties */
    float media_min_w;              /* @media (min-width): rule applies from this viewport width; 0 = none */
    float media_max_w;              /* @media (max-width): up to this width; 0 = none */
} nk_rule_t;

/* The arrays grow by doubling as rules are added, so a sheet has no fixed size: a pointer into one is only
   good until the next nk_css_parse. */
typedef struct
{
    nk_rule_t *rules;
    uint32_t rule_count, rule_cap;
    nk_selector_t *selectors;       /* complex selectors (one per comma item) */
    uint32_t selector_count, selector_cap;
    nk_decl_t *decls;
    uint32_t decl_count, decl_cap;
    char *pool;                     /* ids/classes, NUL terminated */
    uint32_t pool_used, pool_cap;
} nk_sheet_t;

/***************************************************************
** MARK: FUNCTION DEFS
***************************************************************/

/* Empty the sheet (all zero, or used before: it keeps its memory for the next rules). */
void nk_sheet_init(nk_sheet_t *sheet);

/* @font-face { font-family: Name; src: url(file.ttf); font-weight: 400 }: at most 4 families, each used only by rules that come after it. */
typedef struct
{
    char family[32];                /* lower-cased */
    char file[96];                  /* a resource, TrueType */
    int weight;                     /* 100..900 */
    uint8_t kw;                     /* NK_KW_FAMILY_FACE + the family's number */
} nk_face_t;
const nk_face_t *nk_css_faces(uint32_t *count);
void nk_css_faces_clear(void);      /* before a page's own sheets */

/* Append rules parsed from CSS source. Unknown properties/values and
   at-rules are skipped silently, like a browser. Returns false only when
   out of memory. */
bool nk_css_parse(nk_sheet_t *sheet, const char *src, size_t len);

/* Parse a `style=""` attribute body into out[] (up to max). Returns count. */
uint32_t nk_css_parse_inline(const char *src, size_t len, nk_decl_t *out, uint32_t max);

const char *nk_sheet_str(const nk_sheet_t *sheet, nk_str_t s);

/* The four numbers of the cubic-bezier() behind NK_EASE_CUSTOM + i, or NULL. */
const float *nk_css_curve(int i);

#ifdef __cplusplus
}
#endif

#endif /* CSS_H */
