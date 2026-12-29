/***************************************************************
**
** Nanokit Source File
**
** File         :  css.c
** Module       :  css
** Author       :  SH
** Created      :  2026-12-06 (YYYY-MM-DD)
** License      :  MIT
** Description  :  Nanokit CSS parser (subset, see docs/html-css-subset.md)
**
***************************************************************/

/***************************************************************
** MARK: INCLUDES
***************************************************************/

#include <css/css.h>

#include <math.h>
#include <stdlib.h>
#include <string.h>

/***************************************************************
** MARK: CONSTANTS & MACROS
***************************************************************/

/* Longer selector lists / declarations are dropped whole, which keeps
   every scratch buffer on the stack and the parser allocation-free. */
#define CSS_TEXT_MAX   512
#define CSS_NAME_MAX   32
#define CSS_MAX_TOKENS 8
#define CSS_MAX_EXPAND 8    /* longhands one declaration can expand to */

#define CSS_COUNT(a)   (sizeof(a) / sizeof((a)[0]))

#define CSS_MAX_CURVES 32       /* different cubic-bezier()s in one run */

/* Value acceptance flags for css_value(). */
#define CSS_F_LEN    (1u << 0)  /* px % rem em, or unitless 0 */
#define CSS_F_NEG    (1u << 1)  /* negative lengths allowed (margins only) */
#define CSS_F_AUTO   (1u << 2)
#define CSS_F_NUM    (1u << 3)  /* unitless non-negative number */
#define CSS_F_COLOR  (1u << 4)
#define CSS_F_KW     (1u << 5)  /* keyword from CSS_KW_TABLE for the property */
#define CSS_F_WEIGHT (1u << 6)  /* font-weight: unitless 100..900 */

/***************************************************************
** MARK: TYPEDEFS
***************************************************************/

typedef enum
{
    CSS_OK,
    CSS_SKIP,   /* invalid or unsupported: drop this item, keep parsing */
    CSS_FULL    /* fixed capacity exhausted: the whole parse fails */
} css_res_t;

typedef struct
{
    const char *p;
    const char *end;
} css_cur_t;

typedef struct
{
    const char *s;
    size_t n;
} css_tok_t;

/* Where declarations go: the sheet's decl array or a caller's out[]. */
typedef struct
{
    nk_decl_t *out;
    uint32_t *count;
    uint32_t max;
    nk_sheet_t *sheet;      /* set: out is its decls, which grow */
} css_emit_t;

typedef struct
{
    const char *name;
    nk_prop_t prop;
    nk_kw_t kw;
} css_kw_entry_t;

/* Width condition of the @media block being parsed (0 = unbounded). */
typedef struct
{
    float min_w, max_w;
} css_media_t;

typedef struct
{
    const char *name;
    nk_prop_t prop;
    uint32_t flags;
} css_longhand_t;

typedef struct
{
    const char *name;
    uint32_t rgba;
} css_color_entry_t;

/***************************************************************
** MARK: STATIC VARIABLES
***************************************************************/

static float g_curves[CSS_MAX_CURVES][4];   /* cubic-bezier()s met so far, kept for good */
static int g_ncurves;

static const css_kw_entry_t CSS_KW_TABLE[] =
{
    { "block",          NK_PROP_DISPLAY,         NK_KW_BLOCK },
    { "flex",           NK_PROP_DISPLAY,         NK_KW_FLEX },
    { "none",           NK_PROP_DISPLAY,         NK_KW_DISPLAY_NONE },
    { "row",            NK_PROP_FLEX_DIRECTION,  NK_KW_ROW },
    { "column",         NK_PROP_FLEX_DIRECTION,  NK_KW_COLUMN },
    { "row-reverse",    NK_PROP_FLEX_DIRECTION,  NK_KW_ROW_REVERSE },
    { "column-reverse", NK_PROP_FLEX_DIRECTION,  NK_KW_COLUMN_REVERSE },
    { "nowrap",         NK_PROP_FLEX_WRAP,       NK_KW_NOWRAP },
    { "wrap",           NK_PROP_FLEX_WRAP,       NK_KW_WRAP },
    { "flex-start",     NK_PROP_JUSTIFY_CONTENT, NK_KW_FLEX_START },
    { "start",          NK_PROP_JUSTIFY_CONTENT, NK_KW_FLEX_START },
    { "flex-end",       NK_PROP_JUSTIFY_CONTENT, NK_KW_FLEX_END },
    { "end",            NK_PROP_JUSTIFY_CONTENT, NK_KW_FLEX_END },
    { "center",         NK_PROP_JUSTIFY_CONTENT, NK_KW_CENTER },
    { "space-between",  NK_PROP_JUSTIFY_CONTENT, NK_KW_SPACE_BETWEEN },
    { "space-around",   NK_PROP_JUSTIFY_CONTENT, NK_KW_SPACE_AROUND },
    { "space-evenly",   NK_PROP_JUSTIFY_CONTENT, NK_KW_SPACE_EVENLY },
    { "flex-start",     NK_PROP_ALIGN_ITEMS,     NK_KW_FLEX_START },
    { "start",          NK_PROP_ALIGN_ITEMS,     NK_KW_FLEX_START },
    { "flex-end",       NK_PROP_ALIGN_ITEMS,     NK_KW_FLEX_END },
    { "end",            NK_PROP_ALIGN_ITEMS,     NK_KW_FLEX_END },
    { "center",         NK_PROP_ALIGN_ITEMS,     NK_KW_CENTER },
    { "stretch",        NK_PROP_ALIGN_ITEMS,     NK_KW_STRETCH },
    { "baseline",       NK_PROP_ALIGN_ITEMS,     NK_KW_BASELINE },
    { "flex-start",     NK_PROP_ALIGN_SELF,      NK_KW_FLEX_START },
    { "start",          NK_PROP_ALIGN_SELF,      NK_KW_FLEX_START },
    { "flex-end",       NK_PROP_ALIGN_SELF,      NK_KW_FLEX_END },
    { "end",            NK_PROP_ALIGN_SELF,      NK_KW_FLEX_END },
    { "center",         NK_PROP_ALIGN_SELF,      NK_KW_CENTER },
    { "stretch",        NK_PROP_ALIGN_SELF,      NK_KW_STRETCH },
    { "baseline",       NK_PROP_ALIGN_SELF,      NK_KW_BASELINE },
    { "visible",        NK_PROP_OVERFLOW,        NK_KW_VISIBLE },
    { "hidden",         NK_PROP_OVERFLOW,        NK_KW_HIDDEN },
    { "scroll",         NK_PROP_OVERFLOW,        NK_KW_SCROLL },
    { "normal",         NK_PROP_FONT_WEIGHT,     NK_KW_NORMAL },
    { "bold",           NK_PROP_FONT_WEIGHT,     NK_KW_BOLD },
    { "normal",         NK_PROP_LETTER_SPACING,  NK_KW_NORMAL },
    { "normal",         NK_PROP_WHITE_SPACE,     NK_KW_NORMAL },
    { "nowrap",         NK_PROP_WHITE_SPACE,     NK_KW_NOWRAP },
    { "clip",           NK_PROP_TEXT_OVERFLOW,   NK_KW_CLIP },
    { "ellipsis",       NK_PROP_TEXT_OVERFLOW,   NK_KW_ELLIPSIS },
    { "none",           NK_PROP_LINE_CLAMP,      NK_KW_CLAMP_NONE },
    { "left",           NK_PROP_TEXT_ALIGN,      NK_KW_LEFT },
    { "right",          NK_PROP_TEXT_ALIGN,      NK_KW_RIGHT },
    { "center",         NK_PROP_TEXT_ALIGN,      NK_KW_TEXT_CENTER },
    { "drag",           NK_PROP_APP_REGION,      NK_KW_DRAG },
    { "no-drag",        NK_PROP_APP_REGION,      NK_KW_NO_DRAG },
    { "min",            NK_PROP_NK_ICON,         NK_KW_ICON_MIN },
    { "max",            NK_PROP_NK_ICON,         NK_KW_ICON_MAX },
    { "restore",        NK_PROP_NK_ICON,         NK_KW_ICON_RESTORE },
    { "close",          NK_PROP_NK_ICON,         NK_KW_ICON_CLOSE },
    { "static",         NK_PROP_POSITION,        NK_KW_STATIC },
    { "relative",       NK_PROP_POSITION,        NK_KW_RELATIVE },
    { "absolute",       NK_PROP_POSITION,        NK_KW_ABSOLUTE },
    { "none",           NK_PROP_POINTER_EVENTS,  NK_KW_EVENTS_NONE },
    { "none",           NK_PROP_TOUCH_ACTION,    NK_KW_TOUCH_NONE },
};

/* Single-value properties. Shorthands are handled in css_expand(). */
static const css_longhand_t CSS_LONGHANDS[] =
{
    { "display",          NK_PROP_DISPLAY,          CSS_F_KW },
    { "flex-direction",   NK_PROP_FLEX_DIRECTION,   CSS_F_KW },
    { "flex-wrap",        NK_PROP_FLEX_WRAP,        CSS_F_KW },
    { "flex-grow",        NK_PROP_FLEX_GROW,        CSS_F_NUM },
    { "flex-shrink",      NK_PROP_FLEX_SHRINK,      CSS_F_NUM },
    { "flex-basis",       NK_PROP_FLEX_BASIS,       CSS_F_LEN | CSS_F_AUTO },
    { "justify-content",  NK_PROP_JUSTIFY_CONTENT,  CSS_F_KW },
    { "align-items",      NK_PROP_ALIGN_ITEMS,      CSS_F_KW },
    { "align-self",       NK_PROP_ALIGN_SELF,       CSS_F_KW | CSS_F_AUTO },
    { "row-gap",          NK_PROP_ROW_GAP,          CSS_F_LEN },
    { "column-gap",       NK_PROP_COLUMN_GAP,       CSS_F_LEN },
    { "width",            NK_PROP_WIDTH,            CSS_F_LEN | CSS_F_AUTO },
    { "height",           NK_PROP_HEIGHT,           CSS_F_LEN | CSS_F_AUTO },
    { "min-width",        NK_PROP_MIN_WIDTH,        CSS_F_LEN },
    { "min-height",       NK_PROP_MIN_HEIGHT,       CSS_F_LEN },
    { "max-width",        NK_PROP_MAX_WIDTH,        CSS_F_LEN },
    { "max-height",       NK_PROP_MAX_HEIGHT,       CSS_F_LEN },
    { "margin-top",       NK_PROP_MARGIN_TOP,       CSS_F_LEN | CSS_F_NEG | CSS_F_AUTO },
    { "margin-right",     NK_PROP_MARGIN_RIGHT,     CSS_F_LEN | CSS_F_NEG | CSS_F_AUTO },
    { "margin-bottom",    NK_PROP_MARGIN_BOTTOM,    CSS_F_LEN | CSS_F_NEG | CSS_F_AUTO },
    { "margin-left",      NK_PROP_MARGIN_LEFT,      CSS_F_LEN | CSS_F_NEG | CSS_F_AUTO },
    { "padding-top",      NK_PROP_PADDING_TOP,      CSS_F_LEN },
    { "padding-right",    NK_PROP_PADDING_RIGHT,    CSS_F_LEN },
    { "padding-bottom",   NK_PROP_PADDING_BOTTOM,   CSS_F_LEN },
    { "padding-left",     NK_PROP_PADDING_LEFT,     CSS_F_LEN },
    { "border-top-width",    NK_PROP_BORDER_TOP_WIDTH,    CSS_F_LEN },
    { "border-right-width",  NK_PROP_BORDER_RIGHT_WIDTH,  CSS_F_LEN },
    { "border-bottom-width", NK_PROP_BORDER_BOTTOM_WIDTH, CSS_F_LEN },
    { "border-left-width",   NK_PROP_BORDER_LEFT_WIDTH,   CSS_F_LEN },
    { "border-color",     NK_PROP_BORDER_COLOR,     CSS_F_COLOR },
    { "background-color", NK_PROP_BACKGROUND_COLOR, CSS_F_COLOR },
    { "color",            NK_PROP_COLOR,            CSS_F_COLOR },
    { "overflow",         NK_PROP_OVERFLOW,         CSS_F_KW | CSS_F_AUTO },
    { "overflow-x",       NK_PROP_OVERFLOW_X,       CSS_F_KW | CSS_F_AUTO },
    { "overflow-y",       NK_PROP_OVERFLOW_Y,       CSS_F_KW | CSS_F_AUTO },
    { "font-size",        NK_PROP_FONT_SIZE,        CSS_F_LEN },
    { "font-weight",      NK_PROP_FONT_WEIGHT,      CSS_F_KW | CSS_F_WEIGHT },
    { "line-height",      NK_PROP_LINE_HEIGHT,      CSS_F_NUM | CSS_F_LEN },
    { "letter-spacing",   NK_PROP_LETTER_SPACING,   CSS_F_KW | CSS_F_LEN | CSS_F_NEG },
    { "white-space",      NK_PROP_WHITE_SPACE,      CSS_F_KW },
    { "text-overflow",    NK_PROP_TEXT_OVERFLOW,    CSS_F_KW },
    { "opacity",          NK_PROP_OPACITY,          CSS_F_NUM },
    { "line-clamp",       NK_PROP_LINE_CLAMP,       CSS_F_KW | CSS_F_NUM },
    { "-webkit-line-clamp", NK_PROP_LINE_CLAMP,     CSS_F_KW | CSS_F_NUM },
    { "text-align",       NK_PROP_TEXT_ALIGN,       CSS_F_KW },
    { "app-region",       NK_PROP_APP_REGION,       CSS_F_KW },
    { "-webkit-app-region", NK_PROP_APP_REGION,     CSS_F_KW },
    { "-nk-icon",         NK_PROP_NK_ICON,          CSS_F_KW },
    { "position",         NK_PROP_POSITION,         CSS_F_KW },
    { "top",              NK_PROP_TOP,              CSS_F_LEN | CSS_F_NEG | CSS_F_AUTO },
    { "right",            NK_PROP_RIGHT,            CSS_F_LEN | CSS_F_NEG | CSS_F_AUTO },
    { "bottom",           NK_PROP_BOTTOM,           CSS_F_LEN | CSS_F_NEG | CSS_F_AUTO },
    { "left",             NK_PROP_LEFT,             CSS_F_LEN | CSS_F_NEG | CSS_F_AUTO },
    { "pointer-events",   NK_PROP_POINTER_EVENTS,   CSS_F_KW | CSS_F_AUTO },
    { "touch-action",     NK_PROP_TOUCH_ACTION,     CSS_F_KW | CSS_F_AUTO },
};

/* Named colours from the subset doc (CSS spec values). */
static const css_color_entry_t CSS_NAMED_COLORS[] =
{
    { "black",       0x000000FF },
    { "white",       0xFFFFFFFF },
    { "red",         0xFF0000FF },
    { "green",       0x008000FF },
    { "blue",        0x0000FFFF },
    { "yellow",      0xFFFF00FF },
    { "orange",      0xFFA500FF },
    { "purple",      0x800080FF },
    { "gray",        0x808080FF },
    { "grey",        0x808080FF },
    { "silver",      0xC0C0C0FF },
    { "cyan",        0x00FFFFFF },
    { "magenta",     0xFF00FFFF },
    { "transparent", 0x00000000 },
};

/***************************************************************
** MARK: STATIC FUNCTION DEFS
***************************************************************/

/* ASCII-only character classes: the locale must not change parsing. */
static bool css_is_space(char ch)
{
    return ch == ' ' || ch == '\t' || ch == '\n' || ch == '\r' || ch == '\f' || ch == '\v';
}

static bool css_is_digit(char ch)
{
    return ch >= '0' && ch <= '9';
}

static char css_lower(char ch)
{
    return (ch >= 'A' && ch <= 'Z') ? (char)(ch + ('a' - 'A')) : ch;
}

/* Bytes >= 0x80 are accepted so UTF-8 names do not break the parser. */
static bool css_ident_ch(char ch)
{
    return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || css_is_digit(ch)
        || ch == '-' || ch == '_' || (unsigned char)ch >= 0x80;
}

static int css_hexval(char ch)
{
    ch = css_lower(ch);
    if (ch >= '0' && ch <= '9')
    {
        return ch - '0';
    }
    if (ch >= 'a' && ch <= 'f')
    {
        return ch - 'a' + 10;
    }
    return -1;
}

/* Case-insensitive compare against a lowercase literal. */
static bool css_eqi(const char *s, size_t n, const char *lit)
{
    size_t m = strlen(lit);
    if (m != n)
    {
        return false;
    }
    for (size_t i = 0; i < n; i++)
    {
        if (css_lower(s[i]) != lit[i])
        {
            return false;
        }
    }
    return true;
}

static bool css_eqi_tok(const css_tok_t *t, const char *lit)
{
    return css_eqi(t->s, t->n, lit);
}

static size_t css_ident_end(const char *s, size_t n, size_t i)
{
    while (i < n && css_ident_ch(s[i]))
    {
        i++;
    }
    return i;
}

/* Skips one C-style comment at the cursor. An unterminated comment
   runs to the end, as in a browser. */
static bool css_skip_comment(css_cur_t *c)
{
    if (c->end - c->p < 2 || c->p[0] != '/' || c->p[1] != '*')
    {
        return false;
    }
    c->p += 2;
    while (c->end - c->p >= 2 && !(c->p[0] == '*' && c->p[1] == '/'))
    {
        c->p++;
    }
    c->p = (c->end - c->p >= 2) ? c->p + 2 : c->end;
    return true;
}

static void css_skip_ws(css_cur_t *c)
{
    while (c->p < c->end)
    {
        if (css_skip_comment(c))
        {
            continue;
        }
        if (!css_is_space(*c->p))
        {
            return;
        }
        c->p++;
    }
}

static bool css_in_set(char ch, const char *set)
{
    for (; *set; set++)
    {
        if (*set == ch)
        {
            return true;
        }
    }
    return false;
}

/* Appends to buf (always leaves room for the NUL) and flags overflow.
   A comment becomes one space so the tokens around it stay separate. */
static void css_put(char *buf, size_t cap, size_t *n, bool *trunc, char ch)
{
    if (*n + 1 < cap)
    {
        buf[*n] = ch;
        (*n)++;
    }
    else
    {
        *trunc = true;
    }
}

/* Copies comment-free text up to (not including) the first char in
   `stops`, which is returned in *stop ('\0' at end of input). */
static size_t css_read(css_cur_t *c, const char *stops, char *buf, size_t cap, bool *trunc, char *stop)
{
    size_t n = 0;
    *trunc = false;
    *stop = '\0';
    while (c->p < c->end)
    {
        if (css_skip_comment(c))
        {
            css_put(buf, cap, &n, trunc, ' ');
            continue;
        }
        if (css_in_set(*c->p, stops))
        {
            *stop = *c->p;
            break;
        }
        css_put(buf, cap, &n, trunc, *c->p);
        c->p++;
    }
    buf[n] = '\0';
    return n;
}

/* Cursor at '{': consumes through the matching '}'. Nested blocks
   (e.g. inside @media) are counted, so their contents never leak out. */
static void css_skip_block(css_cur_t *c)
{
    int depth = 0;
    while (c->p < c->end)
    {
        if (css_skip_comment(c))
        {
            continue;
        }
        char ch = *c->p++;
        if (ch == '{')
        {
            depth++;
        }
        else if (ch == '}' && --depth <= 0)
        {
            return;
        }
    }
}

/* Cursor at '@': skips to ';' or past the next balanced block. */
static void css_skip_at_rule(css_cur_t *c)
{
    while (c->p < c->end)
    {
        if (css_skip_comment(c))
        {
            continue;
        }
        char ch = *c->p;
        if (ch == ';')
        {
            c->p++;
            return;
        }
        if (ch == '{')
        {
            css_skip_block(c);
            return;
        }
        if (ch == '}')
        {
            return;
        }
        c->p++;
    }
}

/* Room for `need` elements in *p, which has *cap: doubles (from 64) until they fit. */
static bool css_grow(void **p, uint32_t *cap, size_t need, size_t elem)
{
    if (need <= *cap)
    {
        return true;
    }
    size_t n = *cap ? *cap : 64;
    while (n < need)
    {
        n *= 2;
    }
    void *q = n <= UINT32_MAX ? realloc(*p, n * elem) : NULL;
    if (!q)
    {
        return false;
    }
    *p = q;
    *cap = (uint32_t)n;
    return true;
}

static bool css_pool_put(nk_sheet_t *sheet, const char *s, size_t n, nk_str_t *out)
{
    if (!css_grow((void **)&sheet->pool, &sheet->pool_cap, (size_t)sheet->pool_used + n + 1, 1))
    {
        return false;
    }
    memcpy(sheet->pool + sheet->pool_used, s, n);
    sheet->pool[sheet->pool_used + n] = '\0';
    out->off = sheet->pool_used;
    out->len = (uint32_t)n;
    sheet->pool_used += (uint32_t)(n + 1);
    return true;
}

/* Unknown tag names become NK_TAG_UNKNOWN (they behave as div). */
static int8_t css_tag_of(const char *s, size_t n)
{
    if (css_eqi(s, n, "div"))
    {
        return (int8_t)NK_TAG_DIV;
    }
    if (css_eqi(s, n, "p"))
    {
        return (int8_t)NK_TAG_P;
    }
    if (css_eqi(s, n, "span"))
    {
        return (int8_t)NK_TAG_SPAN;
    }
    if (css_eqi(s, n, "button"))
    {
        return (int8_t)NK_TAG_BUTTON;
    }
    /* html/body are transparent in the DOM; styling them means styling the
       root, so rules like `body{color:...}` inherit down the tree. */
    if (css_eqi(s, n, "html") || css_eqi(s, n, "body"))
    {
        return (int8_t)NK_TAG_ROOT;
    }
    if (css_eqi(s, n, "style"))
    {
        return (int8_t)NK_TAG_STYLE;
    }
    if (css_eqi(s, n, "canvas"))
    {
        return (int8_t)NK_TAG_CANVAS;
    }
    if (css_eqi(s, n, "img"))
    {
        return (int8_t)NK_TAG_IMG;
    }
    if (css_eqi(s, n, "svg"))
    {
        return (int8_t)NK_TAG_SVG;
    }
    if (css_eqi(s, n, "input"))
    {
        return (int8_t)NK_TAG_INPUT;
    }
    if (css_eqi(s, n, "textarea"))
    {
        return (int8_t)NK_TAG_TEXTAREA;
    }
    return (int8_t)NK_TAG_UNKNOWN;
}

/* One compound selector starting at *pi, e.g. `div.a#b:hover`. */
static css_res_t css_compound(nk_sheet_t *sheet, const char *s, size_t n, size_t *pi, nk_compound_t *cp)
{
    size_t i = *pi;
    size_t e;
    bool any = false;

    memset(cp, 0, sizeof *cp);
    cp->tag = -1;
    if (i < n && s[i] == '*')
    {
        i++;
        any = true;
    }
    else if (i < n && css_ident_ch(s[i]))
    {
        e = css_ident_end(s, n, i);
        cp->tag = css_tag_of(s + i, e - i);
        i = e;
        any = true;
    }

    while (i < n)
    {
        char ch = s[i];
        if (ch == '.' || ch == '#')
        {
            i++;
            e = css_ident_end(s, n, i);
            if (e == i)
            {
                return CSS_SKIP;
            }
            if (ch == '.')
            {
                if (cp->class_count >= NK_CSS_MAX_CLASSES)
                {
                    return CSS_SKIP;
                }
                if (!css_pool_put(sheet, s + i, e - i, &cp->classes[cp->class_count]))
                {
                    return CSS_FULL;
                }
                cp->class_count++;
            }
            else
            {
                if (cp->id.len != 0)
                {
                    return CSS_SKIP;
                }
                if (!css_pool_put(sheet, s + i, e - i, &cp->id))
                {
                    return CSS_FULL;
                }
            }
            i = e;
            any = true;
        }
        else if (ch == ':')
        {
            i++;
            if (i < n && s[i] == ':')
            {
                return CSS_SKIP;    /* pseudo-elements are not supported */
            }
            e = css_ident_end(s, n, i);
            if (e == i)
            {
                return CSS_SKIP;
            }
            if (css_eqi(s + i, e - i, "hover"))
            {
                cp->hover = 1;
            }
            else if (css_eqi(s + i, e - i, "active"))
            {
                cp->active = 1;
            }
            else if (css_eqi(s + i, e - i, "focus"))
            {
                cp->focus = 1;
            }
            else
            {
                return CSS_SKIP;    /* other pseudo-classes: drop the selector */
            }
            i = e;
            any = true;
        }
        else
        {
            break;
        }
    }

    if (!any)
    {
        return CSS_SKIP;
    }
    *pi = i;
    return CSS_OK;
}

/* One complex selector (no commas): compounds joined by ' ' or '>'. */
static css_res_t css_complex(nk_sheet_t *sheet, const char *s, size_t n, nk_selector_t *sel)
{
    size_t i = 0;
    uint8_t pending = NK_COMB_NONE;
    nk_compound_t cp;
    css_res_t r;

    memset(sel, 0, sizeof *sel);
    for (;;)
    {
        size_t start = i;
        while (i < n && css_is_space(s[i]))
        {
            i++;
        }
        bool ws = i > start;
        if (i >= n)
        {
            break;
        }
        if (s[i] == '>')
        {
            if (sel->count == 0 || pending != NK_COMB_NONE)
            {
                return CSS_SKIP;
            }
            pending = NK_COMB_CHILD;
            i++;
            continue;
        }
        /* Two compounds must be separated by whitespace or '>'. */
        if (sel->count > 0 && pending == NK_COMB_NONE && !ws)
        {
            return CSS_SKIP;
        }
        if (sel->count >= NK_CSS_MAX_COMPOUNDS)
        {
            return CSS_SKIP;
        }
        r = css_compound(sheet, s, n, &i, &cp);
        if (r != CSS_OK)
        {
            return r;
        }
        if (sel->count == 0)
        {
            cp.comb = NK_COMB_NONE;
        }
        else
        {
            cp.comb = (pending != NK_COMB_NONE) ? pending : NK_COMB_DESCENDANT;
        }
        sel->parts[sel->count++] = cp;
        pending = NK_COMB_NONE;
    }

    if (sel->count == 0 || pending != NK_COMB_NONE)
    {
        return CSS_SKIP;    /* empty, or trailing '>' */
    }

    uint32_t ids = 0;
    uint32_t cls = 0;
    uint32_t tags = 0;
    for (uint32_t k = 0; k < sel->count; k++)
    {
        const nk_compound_t *p = &sel->parts[k];
        if (p->id.len != 0)
        {
            ids++;
        }
        cls += p->class_count + p->hover + p->active + p->focus;
        if (p->tag >= 0)
        {
            tags++;
        }
    }
    sel->specificity = (ids << 16) | (cls << 8) | tags;
    return CSS_OK;
}

/* Splits a selector list on commas. An invalid item is dropped on its
   own, so the valid items of the same rule still apply. */
static css_res_t css_selectors(nk_sheet_t *sheet, const char *s, size_t n, uint32_t rule, uint32_t *added)
{
    size_t start = 0;
    for (size_t k = 0; k <= n; k++)
    {
        if (k < n && s[k] != ',')
        {
            continue;
        }
        if (!css_grow((void **)&sheet->selectors, &sheet->selector_cap, (size_t)sheet->selector_count + 1, sizeof *sheet->selectors))
        {
            return CSS_FULL;
        }
        uint32_t mark = sheet->pool_used;
        nk_selector_t sel;
        css_res_t r = css_complex(sheet, s + start, k - start, &sel);
        if (r == CSS_FULL)
        {
            return CSS_FULL;
        }
        if (r == CSS_OK)
        {
            sel.rule = rule;
            sheet->selectors[sheet->selector_count++] = sel;
            (*added)++;
        }
        else
        {
            sheet->pool_used = mark;    /* roll back the dropped item's strings */
        }
        start = k + 1;
    }
    return CSS_OK;
}

/* Parses a number prefix; *unit_at is the index where the suffix starts. */
static bool css_num(const css_tok_t *t, float *out, size_t *unit_at)
{
    size_t i = 0;
    bool neg = false;
    bool any = false;
    float v = 0.0f;

    if (i < t->n && (t->s[i] == '+' || t->s[i] == '-'))
    {
        neg = t->s[i] == '-';
        i++;
    }
    while (i < t->n && css_is_digit(t->s[i]))
    {
        v = v * 10.0f + (float)(t->s[i] - '0');
        any = true;
        i++;
    }
    if (i < t->n && t->s[i] == '.')
    {
        float scale = 0.1f;
        i++;
        while (i < t->n && css_is_digit(t->s[i]))
        {
            v += (float)(t->s[i] - '0') * scale;
            scale *= 0.1f;
            any = true;
            i++;
        }
    }
    if (!any)
    {
        return false;
    }
    *out = neg ? -v : v;
    *unit_at = i;
    return true;
}

static nk_css_value_t css_mk(nk_unit_t unit, float num)
{
    nk_css_value_t v;
    memset(&v, 0, sizeof v);
    v.unit = (uint8_t)unit;
    v.num = num;
    return v;
}

static nk_css_value_t css_mk_color(uint32_t rgba)
{
    nk_css_value_t v = css_mk(NK_UNIT_COLOR, 0.0f);
    v.rgba = rgba;
    return v;
}

static bool css_kw(nk_prop_t prop, const css_tok_t *t, nk_kw_t *kw)
{
    /* overflow-x/-y share the keywords of overflow. */
    if (prop == NK_PROP_OVERFLOW_X || prop == NK_PROP_OVERFLOW_Y)
    {
        prop = NK_PROP_OVERFLOW;
    }
    for (size_t k = 0; k < CSS_COUNT(CSS_KW_TABLE); k++)
    {
        if (CSS_KW_TABLE[k].prop == prop && css_eqi(t->s, t->n, CSS_KW_TABLE[k].name))
        {
            *kw = CSS_KW_TABLE[k].kw;
            return true;
        }
    }
    return false;
}

static uint32_t css_chan(float c)
{
    if (c <= 0.0f)
    {
        return 0;
    }
    if (c >= 255.0f)
    {
        return 255;
    }
    return (uint32_t)(c + 0.5f);
}

static uint32_t css_alpha_u8(float a)
{
    if (a <= 0.0f)
    {
        return 0;
    }
    if (a >= 1.0f)
    {
        return 255;
    }
    return (uint32_t)(a * 255.0f + 0.5f);
}

/* #rgb #rgba #rrggbb #rrggbbaa, rgb()/rgba() with numbers or percents
   (space or comma separated, optional '/' before alpha), or a name. */
static bool css_color(const css_tok_t *t, uint32_t *rgba)
{
    if (t->n > 0 && t->s[0] == '#')
    {
        size_t k = t->n - 1;
        uint32_t d[8];
        uint32_t r;
        uint32_t g;
        uint32_t b;
        uint32_t a = 0xFF;

        if (k != 3 && k != 4 && k != 6 && k != 8)
        {
            return false;
        }
        for (size_t i = 0; i < k; i++)
        {
            int h = css_hexval(t->s[1 + i]);
            if (h < 0)
            {
                return false;
            }
            d[i] = (uint32_t)h;
        }
        if (k <= 4)
        {
            r = d[0] * 17;
            g = d[1] * 17;
            b = d[2] * 17;
            if (k == 4)
            {
                a = d[3] * 17;
            }
        }
        else
        {
            r = d[0] * 16 + d[1];
            g = d[2] * 16 + d[3];
            b = d[4] * 16 + d[5];
            if (k == 8)
            {
                a = d[6] * 16 + d[7];
            }
        }
        *rgba = (r << 24) | (g << 16) | (b << 8) | a;
        return true;
    }

    size_t p = 0;
    while (p < t->n && t->s[p] != '(')
    {
        p++;
    }
    if (p < t->n)
    {
        if (p == 0 || t->s[t->n - 1] != ')')
        {
            return false;
        }
        if (!css_eqi(t->s, p, "rgb") && !css_eqi(t->s, p, "rgba"))
        {
            return false;
        }
        const char *in = t->s + p + 1;
        size_t inn = t->n - p - 2;
        css_tok_t a[4];
        size_t na = 0;
        size_t i = 0;
        while (i < inn)
        {
            while (i < inn && (css_is_space(in[i]) || in[i] == ',' || in[i] == '/'))
            {
                i++;
            }
            if (i >= inn)
            {
                break;
            }
            size_t s = i;
            while (i < inn && !(css_is_space(in[i]) || in[i] == ',' || in[i] == '/'))
            {
                i++;
            }
            if (na == 4)
            {
                return false;
            }
            a[na].s = in + s;
            a[na].n = i - s;
            na++;
        }
        if (na != 3 && na != 4)
        {
            return false;
        }

        uint32_t ch[4] = { 0, 0, 0, 0xFF };
        for (size_t k = 0; k < na; k++)
        {
            float v;
            size_t ua;
            if (!css_num(&a[k], &v, &ua))
            {
                return false;
            }
            bool pct = (a[k].n - ua == 1) && a[k].s[ua] == '%';
            if (ua != a[k].n && !pct)
            {
                return false;
            }
            if (k < 3)
            {
                ch[k] = css_chan(pct ? v * 255.0f / 100.0f : v);
            }
            else
            {
                ch[3] = css_alpha_u8(pct ? v / 100.0f : v);
            }
        }
        *rgba = (ch[0] << 24) | (ch[1] << 16) | (ch[2] << 8) | ch[3];
        return true;
    }

    for (size_t k = 0; k < CSS_COUNT(CSS_NAMED_COLORS); k++)
    {
        if (css_eqi(t->s, t->n, CSS_NAMED_COLORS[k].name))
        {
            *rgba = CSS_NAMED_COLORS[k].rgba;
            return true;
        }
    }
    return false;
}

/* Parses one value token for a property with the given flags. */
static bool css_value(const css_tok_t *t, nk_prop_t prop, uint32_t flags, nk_css_value_t *v)
{
    float num;
    size_t u;
    nk_kw_t kw;
    uint32_t rgba = 0;

    if ((flags & CSS_F_AUTO) && css_eqi_tok(t, "auto"))
    {
        *v = css_mk(NK_UNIT_AUTO, 0.0f);
        return true;
    }
    if ((flags & CSS_F_KW) && css_kw(prop, t, &kw))
    {
        *v = css_mk(NK_UNIT_KEYWORD, 0.0f);
        v->kw = (uint8_t)kw;
        return true;
    }
    if ((flags & CSS_F_COLOR) && css_color(t, &rgba))
    {
        *v = css_mk_color(rgba);
        return true;
    }
    if (!(flags & (CSS_F_LEN | CSS_F_NUM | CSS_F_WEIGHT)))
    {
        return false;
    }
    if (!css_num(t, &num, &u))
    {
        return false;
    }
    if (num < 0.0f && !(flags & CSS_F_NEG))
    {
        return false;
    }
    if (u == t->n)
    {
        if (flags & CSS_F_WEIGHT)
        {
            if (num < 100.0f || num > 900.0f)
            {
                return false;
            }
            *v = css_mk(NK_UNIT_NUMBER, num);
            return true;
        }
        if (flags & CSS_F_NUM)
        {
            *v = css_mk(NK_UNIT_NUMBER, num);
            return true;
        }
        if ((flags & CSS_F_LEN) && num == 0.0f)
        {
            *v = css_mk(NK_UNIT_PX, 0.0f);
            return true;
        }
        return false;
    }
    if (!(flags & CSS_F_LEN))
    {
        return false;
    }

    size_t un = t->n - u;
    const char *s = t->s + u;
    nk_unit_t unit;
    if (un == 1 && s[0] == '%')
    {
        unit = NK_UNIT_PERCENT;
    }
    else if (css_eqi(s, un, "px"))
    {
        unit = NK_UNIT_PX;
    }
    else if (css_eqi(s, un, "em"))
    {
        unit = NK_UNIT_EM;
    }
    else if (css_eqi(s, un, "rem"))
    {
        unit = NK_UNIT_REM;
    }
    else
    {
        return false;
    }
    *v = css_mk(unit, num);
    return true;
}

/* Splits a value into whitespace/comma separated tokens. A parenthesised
   group (rgb(1, 2, 3)) stays inside one token. */
static bool css_tokenize(const char *v, size_t vn, css_tok_t *toks, size_t max, size_t *nt)
{
    size_t i = 0;
    *nt = 0;
    for (;;)
    {
        while (i < vn && (css_is_space(v[i]) || v[i] == ','))
        {
            i++;
        }
        if (i >= vn)
        {
            return true;
        }
        size_t s = i;
        while (i < vn && !css_is_space(v[i]) && v[i] != ',')
        {
            if (v[i] == '(')
            {
                int depth = 0;
                while (i < vn)
                {
                    if (v[i] == '(')
                    {
                        depth++;
                    }
                    else if (v[i] == ')' && --depth == 0)
                    {
                        i++;
                        break;
                    }
                    i++;
                }
                continue;
            }
            i++;
        }
        if (*nt >= max)
        {
            return false;
        }
        toks[*nt].s = v + s;
        toks[*nt].n = i - s;
        (*nt)++;
    }
}

static css_res_t css_push(css_emit_t *e, const nk_decl_t *d, uint32_t n)
{
    if (e->sheet)
    {
        nk_sheet_t *s = e->sheet;
        if (!css_grow((void **)&s->decls, &s->decl_cap, (size_t)s->decl_count + n, sizeof *s->decls))
        {
            return CSS_FULL;
        }
        e->out = s->decls;
    }
    else if (*e->count + n > e->max)
    {
        return CSS_FULL;
    }
    memcpy(e->out + *e->count, d, n * sizeof *d);
    *e->count += n;
    return CSS_OK;
}

/* margin / padding / border-width: 1-4 values, CSS order (top right bottom left). */
static css_res_t css_box4(nk_prop_t base, uint32_t flags, const css_tok_t *t, size_t nt, nk_decl_t *tmp, uint32_t *nout)
{
    nk_css_value_t v[4];
    if (nt < 1 || nt > 4)
    {
        return CSS_SKIP;
    }
    for (size_t i = 0; i < nt; i++)
    {
        if (!css_value(&t[i], base, flags, &v[i]))
        {
            return CSS_SKIP;
        }
    }
    size_t ri = (nt > 1) ? 1 : 0;
    size_t bi = (nt > 2) ? 2 : 0;
    size_t li = (nt > 3) ? 3 : ri;
    const nk_css_value_t *side[4] = { &v[0], &v[ri], &v[bi], &v[li] };
    for (uint32_t k = 0; k < 4; k++)
    {
        tmp[k].prop = (uint8_t)(base + k);
        tmp[k].value = *side[k];
    }
    *nout = 4;
    return CSS_OK;
}

/* border: <width> [solid|none] [<color>] in any order. Widths only
   come from the shorthand; styles other than solid/none are dropped. */
static css_res_t css_border(const css_tok_t *t, size_t nt, nk_decl_t *tmp, uint32_t *nout)
{
    nk_css_value_t w = css_mk(NK_UNIT_PX, 0.0f);
    nk_css_value_t v;
    uint32_t rgba = 0;
    bool have_w = false;
    bool have_c = false;
    bool solid = false;
    bool none = false;

    for (size_t i = 0; i < nt; i++)
    {
        if (css_eqi_tok(&t[i], "solid"))
        {
            solid = true;
        }
        else if (css_eqi_tok(&t[i], "none"))
        {
            none = true;
        }
        else if (!have_w && css_value(&t[i], NK_PROP_BORDER_TOP_WIDTH, CSS_F_LEN, &v))
        {
            w = v;
            have_w = true;
        }
        else if (!have_c && css_color(&t[i], &rgba))
        {
            have_c = true;
        }
        else
        {
            return CSS_SKIP;
        }
    }

    if (none)
    {
        w = css_mk(NK_UNIT_PX, 0.0f);
    }
    else if (!have_w && solid)
    {
        w = css_mk(NK_UNIT_PX, 3.0f);   /* browser default "medium" */
    }

    for (uint32_t k = 0; k < 4; k++)
    {
        tmp[k].prop = (uint8_t)(NK_PROP_BORDER_TOP_WIDTH + k);
        tmp[k].value = w;
    }
    *nout = 4;
    if (have_c)
    {
        tmp[4].prop = (uint8_t)NK_PROP_BORDER_COLOR;
        tmp[4].value = css_mk_color(rgba);
        *nout = 5;
    }
    return CSS_OK;
}

static css_res_t css_gap(const css_tok_t *t, size_t nt, nk_decl_t *tmp, uint32_t *nout)
{
    nk_css_value_t row;
    nk_css_value_t col;
    if (nt < 1 || nt > 2)
    {
        return CSS_SKIP;
    }
    if (!css_value(&t[0], NK_PROP_ROW_GAP, CSS_F_LEN, &row))
    {
        return CSS_SKIP;
    }
    col = row;
    if (nt == 2 && !css_value(&t[1], NK_PROP_COLUMN_GAP, CSS_F_LEN, &col))
    {
        return CSS_SKIP;
    }
    tmp[0].prop = (uint8_t)NK_PROP_ROW_GAP;
    tmp[0].value = row;
    tmp[1].prop = (uint8_t)NK_PROP_COLUMN_GAP;
    tmp[1].value = col;
    *nout = 2;
    return CSS_OK;
}

/* flex: none | auto | <grow> [<shrink>] [<basis>]. Basis defaults to 0 px
   (the subset's choice, not the browser's 0%). */
static css_res_t css_flex(const css_tok_t *t, size_t nt, nk_decl_t *tmp, uint32_t *nout)
{
    nk_css_value_t grow;
    nk_css_value_t shrink = css_mk(NK_UNIT_NUMBER, 1.0f);
    nk_css_value_t basis = css_mk(NK_UNIT_PX, 0.0f);
    nk_css_value_t v;

    if (nt == 1 && css_eqi_tok(&t[0], "none"))
    {
        grow = css_mk(NK_UNIT_NUMBER, 0.0f);
        shrink = css_mk(NK_UNIT_NUMBER, 0.0f);
        basis = css_mk(NK_UNIT_AUTO, 0.0f);
    }
    else if (nt == 1 && css_eqi_tok(&t[0], "auto"))
    {
        grow = css_mk(NK_UNIT_NUMBER, 1.0f);
        basis = css_mk(NK_UNIT_AUTO, 0.0f);
    }
    else
    {
        size_t k = 1;
        if (nt < 1 || nt > 3 || !css_value(&t[0], NK_PROP_FLEX_GROW, CSS_F_NUM, &grow))
        {
            return CSS_SKIP;
        }
        if (k < nt && css_value(&t[k], NK_PROP_FLEX_SHRINK, CSS_F_NUM, &v))
        {
            shrink = v;
            k++;
        }
        if (k < nt)
        {
            if (!css_value(&t[k], NK_PROP_FLEX_BASIS, CSS_F_LEN | CSS_F_AUTO, &basis))
            {
                return CSS_SKIP;
            }
            k++;
        }
        if (k != nt)
        {
            return CSS_SKIP;
        }
    }

    tmp[0].prop = (uint8_t)NK_PROP_FLEX_GROW;
    tmp[0].value = grow;
    tmp[1].prop = (uint8_t)NK_PROP_FLEX_SHRINK;
    tmp[1].value = shrink;
    tmp[2].prop = (uint8_t)NK_PROP_FLEX_BASIS;
    tmp[2].value = basis;
    *nout = 3;
    return CSS_OK;
}

/* Only a lone colour is accepted; images and gradients are unsupported. */
static css_res_t css_background(const css_tok_t *t, size_t nt, nk_decl_t *tmp, uint32_t *nout)
{
    uint32_t rgba = 0;
    if (nt != 1 || !css_color(&t[0], &rgba))
    {
        return CSS_SKIP;
    }
    tmp[0].prop = (uint8_t)NK_PROP_BACKGROUND_COLOR;
    tmp[0].value = css_mk_color(rgba);
    *nout = 1;
    return CSS_OK;
}

static nk_face_t g_faces[16];
static uint32_t g_face_count;

/* Turns one (name, value tokens) pair into longhand decls in tmp[].
   Nothing is emitted unless the whole declaration is valid. */
/* font-family: a comma list; the first name nanokit bundles wins, anything else (sans-serif,
   system-ui, ...) falls back to the default family. Names may be quoted. */
static css_res_t css_font_family(const char *v, size_t vn, nk_decl_t *tmp, uint32_t *nout)
{
    nk_kw_t kw = NK_KW_FAMILY_AUTO;
    size_t i = 0;
    while (i < vn)
    {
        char name[32];
        size_t n = 0;
        bool found = false;
        while (i < vn && v[i] != ',')
        {
            char ch = css_lower(v[i++]);
            if (ch == '"' || ch == '\'')
            {
                continue;
            }
            if (css_is_space(ch))
            {
                if (n == 0 || name[n - 1] == ' ')
                {
                    continue;
                }
                ch = ' ';
            }
            if (n < sizeof name - 1)
            {
                name[n++] = ch;
            }
        }
        i++;    /* the comma */
        while (n > 0 && name[n - 1] == ' ')
        {
            n--;
        }
        name[n] = '\0';
        if (strcmp(name, "inter display") == 0)
        {
            kw = NK_KW_FAMILY_DISPLAY;
            found = true;
        }
        else if (strcmp(name, "inter text") == 0)
        {
            kw = NK_KW_FAMILY_TEXT;
            found = true;
        }
        else if (strcmp(name, "phosphor") == 0 || strcmp(name, "phosphor light") == 0 || strcmp(name, "phosphor-light") == 0)
        {
            kw = NK_KW_FAMILY_ICON;
            found = true;
        }
        else if (strcmp(name, "phosphor fill") == 0 || strcmp(name, "phosphor-fill") == 0)
        {
            kw = NK_KW_FAMILY_ICON_FILL;
            found = true;
        }
        else if (strcmp(name, "inter") == 0)
        {
            found = true;
        }
        for (uint32_t f = 0; f < g_face_count && !found; f++)
        {
            if (strcmp(name, g_faces[f].family) == 0)
            {
                kw = g_faces[f].kw;
                found = true;
            }
        }
        if (found)
        {
            break;
        }
    }
    tmp[0].prop = (uint8_t)NK_PROP_FONT_FAMILY;
    tmp[0].value = css_mk(NK_UNIT_KEYWORD, 0.0f);
    tmp[0].value.kw = (uint8_t)kw;
    *nout = 1;
    return CSS_OK;
}

/* transform: none | translate(x[, y]) | translateX(x) | translateY(y), several functions allowed (the last
   one per axis wins). Lengths in px or %; other functions (scale, rotate) are skipped. */
static css_res_t css_transform(const css_tok_t *t, size_t nt, nk_decl_t *tmp, uint32_t *nout)
{
    nk_css_value_t x = css_mk(NK_UNIT_PX, 0.0f), y = css_mk(NK_UNIT_PX, 0.0f);
    for (size_t i = 0; i < nt; i++)
    {
        if (css_eqi_tok(&t[i], "none"))
        {
            continue;
        }
        const char *s = t[i].s;
        size_t n = t[i].n, p = 0;
        while (p < n && s[p] != '(')
        {
            p++;
        }
        if (p == n || s[n - 1] != ')')
        {
            return CSS_SKIP;
        }
        css_tok_t args[2];
        size_t na = 0;
        if (!css_tokenize(s + p + 1, n - p - 2, args, 2, &na) || na < 1)
        {
            return CSS_SKIP;
        }
        nk_css_value_t a, b = css_mk(NK_UNIT_PX, 0.0f);
        if (!css_value(&args[0], NK_PROP_TRANSLATE_X, CSS_F_LEN | CSS_F_NEG, &a) || (a.unit != NK_UNIT_PX && a.unit != NK_UNIT_PERCENT))
        {
            return CSS_SKIP;
        }
        if (na == 2 && (!css_value(&args[1], NK_PROP_TRANSLATE_Y, CSS_F_LEN | CSS_F_NEG, &b) || (b.unit != NK_UNIT_PX && b.unit != NK_UNIT_PERCENT)))
        {
            return CSS_SKIP;
        }
        if (css_eqi(s, p, "translate")) { x = a; y = b; }
        else if (css_eqi(s, p, "translatex") && na == 1) { x = a; }
        else if (css_eqi(s, p, "translatey") && na == 1) { y = a; }
        else { return CSS_SKIP; }
    }
    tmp[0].prop = (uint8_t)NK_PROP_TRANSLATE_X;
    tmp[0].value = x;
    tmp[1].prop = (uint8_t)NK_PROP_TRANSLATE_Y;
    tmp[1].value = y;
    *nout = 2;
    return CSS_OK;
}

/* The four numbers of a cubic-bezier(). Its index among the curves in use (equal ones share), or -1. */
static int css_curve(const char *s, size_t n)
{
    float c[4];
    size_t i = 0;
    for (int k = 0; k < 4; k++)
    {
        while (i < n && (s[i] == ' ' || s[i] == ',')) { i++; }
        css_tok_t t = { .s = s + i, .n = n - i };
        size_t u;
        if (!css_num(&t, &c[k], &u)) { return -1; }
        i += u;
    }
    if (c[0] < 0.0f || c[0] > 1.0f || c[2] < 0.0f || c[2] > 1.0f) { return -1; }
    for (int k = 0; k < g_ncurves; k++)
    {
        if (!memcmp(g_curves[k], c, sizeof c)) { return k; }
    }
    if (g_ncurves == CSS_MAX_CURVES) { return -1; }
    memcpy(g_curves[g_ncurves], c, sizeof c);
    return g_ncurves++;
}

/* transition: <property> <duration> [<timing-function>] [<delay>], properties opacity | transform | all
   (others are ignored). A comma list is merged: the first duration and timing function apply to all. */
static css_res_t css_transition(const css_tok_t *t, size_t nt, nk_decl_t *tmp, uint32_t *nout)
{
    float mask = 0.0f, ms = -1.0f, ease = (float)NK_EASE_EASE;
    bool have_ease = false;
    for (size_t i = 0; i < nt; i++)
    {
        float num;
        size_t u;
        if (css_eqi_tok(&t[i], "opacity")) { mask = (float)((int)mask | NK_TRANS_OPACITY); }
        else if (css_eqi_tok(&t[i], "transform")) { mask = (float)((int)mask | NK_TRANS_TRANSFORM); }
        else if (css_eqi_tok(&t[i], "all")) { mask = (float)((int)mask | NK_TRANS_OPACITY | NK_TRANS_TRANSFORM); }
        else if (!have_ease && css_eqi_tok(&t[i], "linear")) { ease = (float)NK_EASE_LINEAR; have_ease = true; }
        else if (!have_ease && css_eqi_tok(&t[i], "ease-in")) { ease = (float)NK_EASE_IN; have_ease = true; }
        else if (!have_ease && css_eqi_tok(&t[i], "ease-out")) { ease = (float)NK_EASE_OUT; have_ease = true; }
        else if (!have_ease && css_eqi_tok(&t[i], "ease-in-out")) { ease = (float)NK_EASE_IN_OUT; have_ease = true; }
        else if (css_eqi_tok(&t[i], "ease")) { have_ease = true; }
        else if (!have_ease && t[i].n > 13 && css_eqi(t[i].s, 13, "cubic-bezier("))
        {
            int k = css_curve(t[i].s + 13, t[i].n - 13);
            if (k >= 0) { ease = (float)(NK_EASE_CUSTOM + k); }
            have_ease = true;
        }
        else if (ms < 0.0f && css_num(&t[i], &num, &u) && u < t[i].n)
        {
            size_t un = t[i].n - u;
            if (css_eqi(t[i].s + u, un, "ms")) { ms = num; }
            else if (css_eqi(t[i].s + u, un, "s")) { ms = num * 1000.0f; }
        }
    }
    tmp[0].prop = (uint8_t)NK_PROP_TRANSITION_PROPS;
    tmp[0].value = css_mk(NK_UNIT_NUMBER, mask);
    tmp[1].prop = (uint8_t)NK_PROP_TRANSITION_MS;
    tmp[1].value = css_mk(NK_UNIT_NUMBER, ms < 0.0f ? 0.0f : ms);
    tmp[2].prop = (uint8_t)NK_PROP_TRANSITION_EASE;
    tmp[2].value = css_mk(NK_UNIT_NUMBER, ease);
    *nout = 3;
    return CSS_OK;
}

static css_res_t css_expand(const char *name, const css_tok_t *t, size_t nt, nk_decl_t *tmp, uint32_t *nout)
{
    nk_css_value_t v;

    if (nt == 0)
    {
        return CSS_SKIP;
    }
    if (strcmp(name, "margin") == 0)
    {
        return css_box4(NK_PROP_MARGIN_TOP, CSS_F_LEN | CSS_F_NEG | CSS_F_AUTO, t, nt, tmp, nout);
    }
    if (strcmp(name, "padding") == 0)
    {
        return css_box4(NK_PROP_PADDING_TOP, CSS_F_LEN, t, nt, tmp, nout);
    }
    if (strcmp(name, "inset") == 0)
    {
        return css_box4(NK_PROP_TOP, CSS_F_LEN | CSS_F_NEG | CSS_F_AUTO, t, nt, tmp, nout);
    }
    if (strcmp(name, "border-width") == 0)
    {
        return css_box4(NK_PROP_BORDER_TOP_WIDTH, CSS_F_LEN, t, nt, tmp, nout);
    }
    if (strcmp(name, "border") == 0)
    {
        return css_border(t, nt, tmp, nout);
    }
    if (strcmp(name, "transform") == 0)
    {
        return css_transform(t, nt, tmp, nout);
    }
    if (strcmp(name, "transition") == 0)
    {
        return css_transition(t, nt, tmp, nout);
    }
    if (strcmp(name, "gap") == 0)
    {
        return css_gap(t, nt, tmp, nout);
    }
    if (strcmp(name, "flex") == 0)
    {
        return css_flex(t, nt, tmp, nout);
    }
    if (strcmp(name, "background") == 0)
    {
        return css_background(t, nt, tmp, nout);
    }
    if (strcmp(name, "border-radius") == 0)
    {
        /* Multi-value radii are not supported: the first value is used. */
        if (!css_value(&t[0], NK_PROP_BORDER_RADIUS, CSS_F_LEN, &v))
        {
            return CSS_SKIP;
        }
        tmp[0].prop = (uint8_t)NK_PROP_BORDER_RADIUS;
        tmp[0].value = v;
        *nout = 1;
        return CSS_OK;
    }
    for (size_t k = 0; k < CSS_COUNT(CSS_LONGHANDS); k++)
    {
        if (strcmp(name, CSS_LONGHANDS[k].name) != 0)
        {
            continue;
        }
        if (nt != 1 || !css_value(&t[0], CSS_LONGHANDS[k].prop, CSS_LONGHANDS[k].flags, &v))
        {
            return CSS_SKIP;
        }
        tmp[0].prop = (uint8_t)CSS_LONGHANDS[k].prop;
        tmp[0].value = v;
        *nout = 1;
        return CSS_OK;
    }
    return CSS_SKIP;    /* unknown property */
}

/* One declaration's text (no ';'): `name: value [!important]`. */
static css_res_t css_decl(css_emit_t *e, const char *t, size_t n)
{
    size_t colon = 0;
    while (colon < n && t[colon] != ':')
    {
        colon++;
    }
    if (colon >= n)
    {
        return CSS_SKIP;
    }

    size_t a = 0;
    size_t b = colon;
    while (a < b && css_is_space(t[a]))
    {
        a++;
    }
    while (b > a && css_is_space(t[b - 1]))
    {
        b--;
    }
    if (b == a || b - a >= CSS_NAME_MAX)
    {
        return CSS_SKIP;
    }
    char name[CSS_NAME_MAX];
    for (size_t k = 0; k < b - a; k++)
    {
        name[k] = css_lower(t[a + k]);
    }
    name[b - a] = '\0';

    /* !important is stripped: this is not a cascade override. */
    const char *v = t + colon + 1;
    size_t vn = n - colon - 1;
    for (size_t k = 0; k < vn; k++)
    {
        if (v[k] == '!')
        {
            vn = k;
            break;
        }
    }

    css_tok_t toks[CSS_MAX_TOKENS];
    size_t nt = 0;
    if (!css_tokenize(v, vn, toks, CSS_MAX_TOKENS, &nt))
    {
        return CSS_SKIP;
    }
    nk_decl_t tmp[CSS_MAX_EXPAND];
    uint32_t nout = 0;
    if (strcmp(name, "font-family") == 0)
    {
        if (css_font_family(v, vn, tmp, &nout) != CSS_OK)
        {
            return CSS_SKIP;
        }
        return css_push(e, tmp, nout);
    }
    if (css_expand(name, toks, nt, tmp, &nout) != CSS_OK)
    {
        return CSS_SKIP;
    }
    return css_push(e, tmp, nout);
}

/* Cursor just past '{': reads declarations up to the matching '}'.
   A nested '{' (malformed input) is skipped as a block. e == NULL
   discards the declarations (used for rules whose selectors were all
   dropped). */
static css_res_t css_body(css_cur_t *c, css_emit_t *e)
{
    char buf[CSS_TEXT_MAX];
    for (;;)
    {
        bool trunc;
        char stop;
        size_t n = css_read(c, "{};", buf, sizeof buf, &trunc, &stop);
        if (e && !trunc && n > 0 && css_decl(e, buf, n) == CSS_FULL)
        {
            return CSS_FULL;
        }
        if (stop == '\0')
        {
            return CSS_OK;
        }
        if (stop == '{')
        {
            css_skip_block(c);
            continue;
        }
        c->p++;
        if (stop == '}')
        {
            return CSS_OK;
        }
    }
}

/* `@media` prelude (text up to '{'): `[only] [screen|all] [and] (min-width: Npx) [and (max-width: Npx)]`.
   Anything else (other media features, `or`, comma lists, `not`) is a query nanokit can't
   evaluate, so the block is dropped as a browser drops one it doesn't match. */
static bool css_media_query(const char *s, size_t n, css_media_t *m)
{
    css_tok_t t[16];
    size_t nt = 0, i = 0;
    m->min_w = m->max_w = 0.0f;
    /* Tokenise on spaces, keeping `(min-width:600px)` together even with spaces inside. */
    while (i < n)
    {
        while (i < n && css_is_space(s[i]))
        {
            i++;
        }
        if (i >= n)
        {
            break;
        }
        size_t a = i;
        int depth = 0;
        for (; i < n && (depth > 0 || !css_is_space(s[i])); i++)
        {
            if (s[i] == '(')
            {
                depth++;
            }
            else if (s[i] == ')')
            {
                depth--;
            }
        }
        if (nt >= 16)
        {
            return false;
        }
        t[nt].s = s + a;
        t[nt].n = i - a;
        nt++;
    }
    for (i = 0; i < nt; i++)
    {
        if (css_eqi_tok(&t[i], "only") || css_eqi_tok(&t[i], "screen") || css_eqi_tok(&t[i], "all") || css_eqi_tok(&t[i], "and"))
        {
            continue;
        }
        if (t[i].s[0] != '(' || t[i].s[t[i].n - 1] != ')')
        {
            return false;
        }
        /* (feature: value) */
        char f[48];
        size_t fn = 0, k = 1, end = t[i].n - 1;
        while (k < end && css_is_space(t[i].s[k]))
        {
            k++;
        }
        while (k < end && t[i].s[k] != ':' && !css_is_space(t[i].s[k]) && fn < sizeof f - 1)
        {
            f[fn++] = css_lower(t[i].s[k++]);
        }
        f[fn] = '\0';
        while (k < end && (css_is_space(t[i].s[k]) || t[i].s[k] == ':'))
        {
            k++;
        }
        size_t ve = end;
        while (ve > k && css_is_space(t[i].s[ve - 1]))
        {
            ve--;
        }
        css_tok_t v = { t[i].s + k, ve - k };
        nk_css_value_t val;
        if (ve <= k || !css_value(&v, NK_PROP_WIDTH, CSS_F_LEN, &val) || val.unit != NK_UNIT_PX)
        {
            return false;       /* em/rem would need a font size; only px */
        }
        if (strcmp(f, "min-width") == 0)
        {
            m->min_w = fmaxf(m->min_w, val.num);
        }
        else if (strcmp(f, "max-width") == 0)
        {
            /* max-width: 0 can't be told from "none"; use the smallest positive width instead */
            m->max_w = (m->max_w > 0.0f) ? fminf(m->max_w, fmaxf(val.num, 0.01f)) : fmaxf(val.num, 0.01f);
        }
        else
        {
            return false;
        }
    }
    return nt > 0;
}

static css_res_t css_rule(nk_sheet_t *sheet, css_cur_t *c, const css_media_t *media);

/* Cursor at '@media': parses the query, then the rules inside the block. */
static css_res_t css_media(nk_sheet_t *sheet, css_cur_t *c)
{
    char q[CSS_TEXT_MAX];
    bool trunc;
    char stop;
    css_media_t m;
    c->p += 6;      /* "@media" */
    size_t qn = css_read(c, "{};", q, sizeof q, &trunc, &stop);
    if (stop != '{')
    {
        if (stop != '\0')
        {
            c->p++;
        }
        return CSS_OK;
    }
    c->p++;
    if (trunc || !css_media_query(q, qn, &m))
    {
        css_cur_t d = { c->p - 1, c->end };
        css_skip_block(&d);
        c->p = d.p;
        return CSS_OK;
    }
    for (;;)
    {
        css_skip_ws(c);
        if (c->p >= c->end)
        {
            return CSS_OK;
        }
        if (*c->p == '}')
        {
            c->p++;
            return CSS_OK;
        }
        if (*c->p == '@')
        {
            css_skip_at_rule(c);    /* no nested at-rules */
            continue;
        }
        if (css_rule(sheet, c, &m) == CSS_FULL)
        {
            return CSS_FULL;
        }
    }
}

/* The value of `name` in the body of an at-rule, without quotes; false if it isn't there. */
static bool css_descriptor(const char *body, const char *end, const char *name, char *out, size_t size)
{
    size_t nn = strlen(name);
    for (const char *p = body; p < end;)
    {
        while (p < end && (css_is_space(*p) || *p == ';')) { p++; }
        const char *e = p;
        while (e < end && *e != ';') { e++; }
        const char *v = p + nn;
        while (v < e && css_is_space(*v)) { v++; }
        if ((size_t)(e - p) > nn && css_eqi(p, nn, name) && v < e && *v == ':')
        {
            size_t n = 0;
            for (v++; v < e; v++)
            {
                if (*v == '"' || *v == '\'' || (n == 0 && css_is_space(*v))) { continue; }
                if (n < size - 1) { out[n++] = *v; }
            }
            while (n > 0 && css_is_space(out[n - 1])) { n--; }
            out[n] = '\0';
            return n > 0;
        }
        p = e;
    }
    return false;
}

/* Cursor at '@font-face'. One that can't be used is skipped. */
static void css_font_face(css_cur_t *c)
{
    const char *body = c->p;
    char src[160], weight[16];
    nk_face_t f = { .weight = 400 };
    css_skip_at_rule(c);
    while (body < c->p && *body != '{') { body++; }
    const char *end = c->p - 1;
    if (body >= end || g_face_count >= sizeof g_faces / sizeof g_faces[0]
        || !css_descriptor(body + 1, end, "font-family", f.family, sizeof f.family) || !css_descriptor(body + 1, end, "src", src, sizeof src))
    {
        return;
    }
    for (char *p = f.family; *p; p++) { *p = css_lower(*p); }
    char *url = strstr(src, "url("), *close = url ? strchr(url, ')') : NULL;
    if (!close || (size_t)(close - url - 4) >= sizeof f.file) { return; }
    memcpy(f.file, url + 4, (size_t)(close - url - 4));
    if (css_descriptor(body + 1, end, "font-weight", weight, sizeof weight))
    {
        f.weight = strcmp(weight, "bold") == 0 ? 700 : strcmp(weight, "normal") == 0 ? 400 : atoi(weight);
    }
    int family = 0;
    for (uint32_t i = 0; i < g_face_count; i++)
    {
        int n = g_faces[i].kw - NK_KW_FAMILY_FACE;
        if (strcmp(g_faces[i].family, f.family) == 0) { family = n; break; }
        if (n >= family) { family = n + 1; }
    }
    if (family > NK_KW_FAMILY_FACE_LAST - NK_KW_FAMILY_FACE) { return; }
    f.kw = (uint8_t)(NK_KW_FAMILY_FACE + family);
    g_faces[g_face_count++] = f;
}

/* One style rule. Selector text is read up to '{'; stray ';' or '}'
   are consumed and ignored. */
static css_res_t css_rule(nk_sheet_t *sheet, css_cur_t *c, const css_media_t *media)
{
    char sel[CSS_TEXT_MAX];
    bool trunc;
    char stop;
    size_t sn = css_read(c, "{};", sel, sizeof sel, &trunc, &stop);
    if (stop == '\0')
    {
        return CSS_OK;
    }
    c->p++;
    if (stop != '{')
    {
        return CSS_OK;
    }
    if (trunc)
    {
        return css_body(c, NULL);
    }
    if (!css_grow((void **)&sheet->rules, &sheet->rule_cap, (size_t)sheet->rule_count + 1, sizeof *sheet->rules))
    {
        return CSS_FULL;
    }

    uint32_t rule = sheet->rule_count;
    uint32_t added = 0;
    css_res_t r = css_selectors(sheet, sel, sn, rule, &added);
    if (r != CSS_OK)
    {
        return r;
    }
    if (added == 0)
    {
        return css_body(c, NULL);
    }

    nk_rule_t *rl = &sheet->rules[rule];
    rl->decl_first = sheet->decl_count;
    rl->order = rule;           /* index doubles as source-order counter across calls */
    rl->media_min_w = media->min_w;
    rl->media_max_w = media->max_w;
    sheet->rule_count++;

    css_emit_t e = { .count = &sheet->decl_count, .sheet = sheet };
    r = css_body(c, &e);
    rl->decl_count = sheet->decl_count - rl->decl_first;
    return r;
}

/***************************************************************
** MARK: PUBLIC FUNCTIONS
***************************************************************/

const nk_face_t *nk_css_faces(uint32_t *count)
{
    *count = g_face_count;
    return g_faces;
}

void nk_css_faces_clear(void)
{
    g_face_count = 0;
}

void nk_sheet_init(nk_sheet_t *sheet)
{
    if (sheet)
    {
        sheet->rule_count = sheet->selector_count = sheet->decl_count = sheet->pool_used = 0;
    }
}

bool nk_css_parse(nk_sheet_t *sheet, const char *src, size_t len)
{
    css_cur_t c;
    if (!sheet)
    {
        return false;
    }
    if (!src)
    {
        return true;
    }
    css_media_t no_media = { 0.0f, 0.0f };
    c.p = src;
    c.end = src + len;
    for (;;)
    {
        css_skip_ws(&c);
        if (c.p >= c.end)
        {
            break;
        }
        if (*c.p == '}')
        {
            c.p++;
            continue;
        }
        if (*c.p == '@')
        {
            if (css_eqi(c.p, (size_t)(c.end - c.p) < 6 ? (size_t)(c.end - c.p) : 6, "@media"))
            {
                if (css_media(sheet, &c) == CSS_FULL)
                {
                    return false;
                }
                continue;
            }
            if (css_eqi(c.p, (size_t)(c.end - c.p) < 10 ? (size_t)(c.end - c.p) : 10, "@font-face")) { css_font_face(&c); }
            else { css_skip_at_rule(&c); }
            continue;
        }
        if (css_rule(sheet, &c, &no_media) == CSS_FULL)
        {
            return false;
        }
    }
    return true;
}

uint32_t nk_css_parse_inline(const char *src, size_t len, nk_decl_t *out, uint32_t max)
{
    uint32_t count = 0;
    css_cur_t c;
    css_emit_t e;
    if (!src || !out)
    {
        return 0;
    }
    c.p = src;
    c.end = src + len;
    e.out = out;
    e.count = &count;
    e.max = max;
    e.sheet = NULL;
    while (c.p < c.end)
    {
        char buf[CSS_TEXT_MAX];
        bool trunc;
        char stop;
        size_t n = css_read(&c, ";", buf, sizeof buf, &trunc, &stop);
        if (!trunc && n > 0 && css_decl(&e, buf, n) == CSS_FULL)
        {
            break;
        }
        if (stop == ';')
        {
            c.p++;
        }
    }
    return count;
}

const char *nk_sheet_str(const nk_sheet_t *sheet, nk_str_t s)
{
    if (!sheet || s.len == 0 || (size_t)s.off + s.len >= sheet->pool_used)
    {
        return "";
    }
    return sheet->pool + s.off;
}

const float *nk_css_curve(int i)
{
    return i >= 0 && i < g_ncurves ? g_curves[i] : NULL;
}
