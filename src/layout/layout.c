/***************************************************************
**
** Nanokit Source File
**
** File         :  layout.c
** Module       :  layout
** Author       :  SH
** Created      :  2026-12-06 (YYYY-MM-DD)
** License      :  MIT
** Description  :  DOM + styles -> Yoga tree; text measuring; painting
**
** Each element becomes a Yoga node. Runs of inline content (text, span)
** inside an element become one anonymous text leaf styled by the element.
***************************************************************/

/***************************************************************
** MARK: INCLUDES
***************************************************************/

#include <nanokit.h>
#include <trace.h>

#include <css/css.h>
#include <dom/dom.h>
#include <style/style.h>
#include <layout/layout.h>
#include <js/js.h>
#include <scroll/scroll.h>
#include <edit/edit.h>
#include <render/svg.h>

#include <yoga/Yoga.h>

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/***************************************************************
** MARK: CONSTANTS & MACROS
***************************************************************/

#define MAX_BOXES    (NK_DOM_MAX_NODES * 2)
#define TEXT_POOL    (64 * 1024)
#define MAX_ROWS     256
#define ROOT_FONT_PX 16.0f
#define TOUCH_SLOP   8.0f      /* px a touch may move before it becomes a scroll */
#define TOUCH_ARM_MS 100.0     /* a touch shows :active only after resting this long */
#define BLINK_MS     530.0     /* caret on/off half-period */

/***************************************************************
** MARK: TYPEDEFS
***************************************************************/

typedef struct
{
    YGNodeRef y;
    nk_node_t owner;     /* element whose style applies */
    bool is_text;
    bool scroll;         /* overflow auto|scroll: children are offset by the scroll position */
    uint32_t text_off, text_len;
} box_t;

/***************************************************************
** MARK: STATIC VARIABLES
***************************************************************/

static nk_action_fn g_action_fn;
static void *g_action_user;
static nk_node_t g_hover = NK_NODE_NONE, g_active = NK_NODE_NONE;
static float g_vw, g_vh;
static uint32_t g_media_state;  /* nk_style_media_state() at the last style pass */
static bool g_laid_out;     /* the tree has a layout for g_vw x g_vh */
static const nk_resource_t *g_res;
static size_t g_res_count;
static NVGcontext *g_vg;
/* Bundled fonts: [family][weight 300 400 500 600 700]; -1 = not loaded (nearest weight is used). */
enum { FAM_TEXT, FAM_DISPLAY, FAM_ICON, FAM_ICON_FILL, FAM_FACE, FAM_COUNT = FAM_FACE + 4 };   /* FAM_FACE on: the page's @font-face */
enum { WGT_COUNT = 5 };
static int g_font[FAM_COUNT][WGT_COUNT];

static struct { nk_node_t node; int image; } g_canvas[8];
static int g_ncanvas;
static struct { char *src; int image; } g_pictures[32];     /* <img>, as they were first painted; image 0: there is none */
static int g_npictures;
static struct { char *file; size_t size; int font; } g_page_fonts[16];     /* NanoVG keeps fonts for good, and their bytes with them */
static int g_npage_fonts;
static bool g_transparent;      /* nk_set_page_transparent */

static nk_dom_t g_dom;
static nk_sheet_t g_sheet;
static uint32_t g_ua_rules;
static struct { uint32_t rules, sels, decls, pool; } g_base; /* sheet state before document <style>s */
static nk_style_t g_style[NK_DOM_MAX_NODES];

static box_t g_box[MAX_BOXES];
static uint32_t g_nbox;
static char g_text[TEXT_POOL];
static uint32_t g_text_used;
static YGConfigRef g_config;
static YGNodeRef g_root;

/* Text fields: the focused <input>/<textarea>, caret blink epoch, mouse-drag selection. */
static nk_node_t g_focus = NK_NODE_NONE;
static nk_node_t g_capture = NK_NODE_NONE;  /* setPointerCapture */
static bool g_pointer_down;
static double g_blink_ms;
static bool g_edit_drag;
static bool g_finger;           /* the pointer is a finger and the host scrolls (nk_set_finger_input) */
static nk_node_t g_press = NK_NODE_NONE;    /* g_finger: touched, but not shown as :active yet */
static double g_press_ms;
static bool g_native_edit;      /* a native editor draws the focused field's text (iOS) */

/* Touch input (nk_set_touch_input): a press becomes either a tap or a drag-scroll. */
static bool g_touch;
static struct
{
    bool down, armed, dragging;
    float x, y;
    double ms;
    nk_node_t node, scroller;
} g_tp = { .node = NK_NODE_NONE, .scroller = NK_NODE_NONE };

/***************************************************************
** MARK: STATIC FUNCTION DEFS
***************************************************************/

static bool is_inline_node(nk_node_t n)
{
    nk_tag_t t = g_dom.nodes[n].tag;
    return t == NK_TAG_TEXT || t == NK_TAG_SPAN;
}

static float font_px(nk_node_t el)
{
    const nk_css_value_t *v = &g_style[el].v[NK_PROP_FONT_SIZE];
    return v->unit == NK_UNIT_PX ? v->num : ROOT_FONT_PX;
}

/* Resolve a length to px, or return false for auto/none/percent. */
static float to_px(const nk_css_value_t *v, float em)
{
    switch (v->unit)
    {
    case NK_UNIT_PX: return v->num;
    case NK_UNIT_REM: return v->num * ROOT_FONT_PX;
    case NK_UNIT_EM: return v->num * em;
    case NK_UNIT_NUMBER: return v->num;
    default: return 0.0f;
    }
}

typedef void (*set_px_fn)(YGNodeRef, float);

static void apply_size(YGNodeRef n, const nk_css_value_t *v, float em,
                       set_px_fn px, set_px_fn pct, void (*autof)(YGNodeRef))
{
    switch (v->unit)
    {
    case NK_UNIT_PX: case NK_UNIT_REM: case NK_UNIT_EM: px(n, to_px(v, em)); break;
    case NK_UNIT_PERCENT: if (pct) { pct(n, v->num); } break;
    case NK_UNIT_AUTO: if (autof) { autof(n); } break;
    default: break;
    }
}

static void apply_edge(YGNodeRef n, YGEdge e, const nk_css_value_t *v, float em, int kind)
{
    /* kind 0 margin, 1 padding, 2 border, 3 position (top, right, ...) */
    switch (v->unit)
    {
    case NK_UNIT_PX: case NK_UNIT_REM: case NK_UNIT_EM:
    {
        float px = to_px(v, em);
        if (kind == 0) { YGNodeStyleSetMargin(n, e, px); }
        else if (kind == 1) { YGNodeStyleSetPadding(n, e, px); }
        else if (kind == 2) { YGNodeStyleSetBorder(n, e, px); }
        else { YGNodeStyleSetPosition(n, e, px); }
        break;
    }
    case NK_UNIT_PERCENT:
        if (kind == 0) { YGNodeStyleSetMarginPercent(n, e, v->num); }
        else if (kind == 1) { YGNodeStyleSetPaddingPercent(n, e, v->num); }
        else if (kind == 3) { YGNodeStyleSetPositionPercent(n, e, v->num); }
        break;
    case NK_UNIT_AUTO:
        if (kind == 0) { YGNodeStyleSetMarginAuto(n, e); }
        break;
    default: break;
    }
}

static YGJustify justify_of(uint8_t kw)
{
    switch (kw)
    {
    case NK_KW_FLEX_END: return YGJustifyFlexEnd;
    case NK_KW_CENTER: return YGJustifyCenter;
    case NK_KW_SPACE_BETWEEN: return YGJustifySpaceBetween;
    case NK_KW_SPACE_AROUND: return YGJustifySpaceAround;
    case NK_KW_SPACE_EVENLY: return YGJustifySpaceEvenly;
    default: return YGJustifyFlexStart;
    }
}

static YGAlign align_of(uint8_t kw)
{
    switch (kw)
    {
    case NK_KW_FLEX_START: return YGAlignFlexStart;
    case NK_KW_FLEX_END: return YGAlignFlexEnd;
    case NK_KW_CENTER: return YGAlignCenter;
    case NK_KW_BASELINE: return YGAlignBaseline;
    default: return YGAlignStretch;
    }
}

static bool ov_scrolls(const nk_css_value_t *v)
{
    return v->unit == NK_UNIT_AUTO || (v->unit == NK_UNIT_KEYWORD && v->kw == NK_KW_SCROLL);
}

static bool ov_visible(const nk_css_value_t *v)
{
    return v->unit == NK_UNIT_NONE || (v->unit == NK_UNIT_KEYWORD && v->kw == NK_KW_VISIBLE);
}

/* Per-axis overflow of an element. As in CSS, a `visible` axis next to a non-visible one
   computes to auto. clip: content is clipped; sx/sy: the axis scrolls. */
static void overflow_axes(nk_node_t el, bool *clip, bool *sx, bool *sy)
{
    const nk_css_value_t *v = g_style[el].v;
    const nk_css_value_t *ox = v[NK_PROP_OVERFLOW_X].unit != NK_UNIT_NONE ? &v[NK_PROP_OVERFLOW_X] : &v[NK_PROP_OVERFLOW];
    const nk_css_value_t *oy = v[NK_PROP_OVERFLOW_Y].unit != NK_UNIT_NONE ? &v[NK_PROP_OVERFLOW_Y] : &v[NK_PROP_OVERFLOW];
    bool any_scroll = ov_scrolls(ox) || ov_scrolls(oy);
    *clip = !ov_visible(ox) || !ov_visible(oy);
    *sx = ov_scrolls(ox) || (any_scroll && ov_visible(ox));
    *sy = ov_scrolls(oy) || (any_scroll && ov_visible(oy));
}

static void apply_style(YGNodeRef n, nk_node_t el)
{
    const nk_style_t *s = &g_style[el];
    const nk_css_value_t *v = s->v;
    float em = font_px(el);

    bool block = !(v[NK_PROP_DISPLAY].unit == NK_UNIT_KEYWORD && v[NK_PROP_DISPLAY].kw == NK_KW_FLEX);
    if (v[NK_PROP_DISPLAY].unit == NK_UNIT_KEYWORD && v[NK_PROP_DISPLAY].kw == NK_KW_DISPLAY_NONE)
    {
        YGNodeStyleSetDisplay(n, YGDisplayNone);
    }
    YGNodeStyleSetFlexDirection(n, block ? YGFlexDirectionColumn : YGFlexDirectionRow);
    if (v[NK_PROP_FLEX_DIRECTION].unit == NK_UNIT_KEYWORD)
    {
        switch (v[NK_PROP_FLEX_DIRECTION].kw)
        {
        case NK_KW_ROW: YGNodeStyleSetFlexDirection(n, YGFlexDirectionRow); break;
        case NK_KW_COLUMN: YGNodeStyleSetFlexDirection(n, YGFlexDirectionColumn); break;
        case NK_KW_ROW_REVERSE: YGNodeStyleSetFlexDirection(n, YGFlexDirectionRowReverse); break;
        case NK_KW_COLUMN_REVERSE: YGNodeStyleSetFlexDirection(n, YGFlexDirectionColumnReverse); break;
        default: break;
        }
    }
    if (v[NK_PROP_FLEX_WRAP].unit == NK_UNIT_KEYWORD && v[NK_PROP_FLEX_WRAP].kw == NK_KW_WRAP)
    {
        YGNodeStyleSetFlexWrap(n, YGWrapWrap);
    }
    if (v[NK_PROP_JUSTIFY_CONTENT].unit == NK_UNIT_KEYWORD)
    {
        YGNodeStyleSetJustifyContent(n, justify_of(v[NK_PROP_JUSTIFY_CONTENT].kw));
    }
    if (v[NK_PROP_ALIGN_ITEMS].unit == NK_UNIT_KEYWORD)
    {
        YGNodeStyleSetAlignItems(n, align_of(v[NK_PROP_ALIGN_ITEMS].kw));
    }
    if (v[NK_PROP_ALIGN_SELF].unit == NK_UNIT_KEYWORD)
    {
        YGNodeStyleSetAlignSelf(n, align_of(v[NK_PROP_ALIGN_SELF].kw));
    }
    if (v[NK_PROP_FLEX_GROW].unit == NK_UNIT_NUMBER) { YGNodeStyleSetFlexGrow(n, v[NK_PROP_FLEX_GROW].num); }
    if (v[NK_PROP_FLEX_SHRINK].unit == NK_UNIT_NUMBER) { YGNodeStyleSetFlexShrink(n, v[NK_PROP_FLEX_SHRINK].num); }
    apply_size(n, &v[NK_PROP_FLEX_BASIS], em, YGNodeStyleSetFlexBasis, YGNodeStyleSetFlexBasisPercent, YGNodeStyleSetFlexBasisAuto);
    if (v[NK_PROP_ROW_GAP].unit != NK_UNIT_NONE) { YGNodeStyleSetGap(n, YGGutterRow, to_px(&v[NK_PROP_ROW_GAP], em)); }
    if (v[NK_PROP_COLUMN_GAP].unit != NK_UNIT_NONE) { YGNodeStyleSetGap(n, YGGutterColumn, to_px(&v[NK_PROP_COLUMN_GAP], em)); }

    apply_size(n, &v[NK_PROP_WIDTH], em, YGNodeStyleSetWidth, YGNodeStyleSetWidthPercent, YGNodeStyleSetWidthAuto);
    apply_size(n, &v[NK_PROP_HEIGHT], em, YGNodeStyleSetHeight, YGNodeStyleSetHeightPercent, YGNodeStyleSetHeightAuto);
    apply_size(n, &v[NK_PROP_MIN_WIDTH], em, YGNodeStyleSetMinWidth, YGNodeStyleSetMinWidthPercent, NULL);
    apply_size(n, &v[NK_PROP_MIN_HEIGHT], em, YGNodeStyleSetMinHeight, YGNodeStyleSetMinHeightPercent, NULL);
    apply_size(n, &v[NK_PROP_MAX_WIDTH], em, YGNodeStyleSetMaxWidth, YGNodeStyleSetMaxWidthPercent, NULL);
    apply_size(n, &v[NK_PROP_MAX_HEIGHT], em, YGNodeStyleSetMaxHeight, YGNodeStyleSetMaxHeightPercent, NULL);

    static const YGEdge edges[4] = { YGEdgeTop, YGEdgeRight, YGEdgeBottom, YGEdgeLeft };
    for (int i = 0; i < 4; i++)
    {
        apply_edge(n, edges[i], &v[NK_PROP_MARGIN_TOP + i], em, 0);
        apply_edge(n, edges[i], &v[NK_PROP_PADDING_TOP + i], em, 1);
        apply_edge(n, edges[i], &v[NK_PROP_BORDER_TOP_WIDTH + i], em, 2);
        apply_edge(n, edges[i], &v[NK_PROP_TOP + i], em, 3);
    }
    /* Static, not Yoga's default of relative: an absolute element is placed against its nearest positioned ancestor. */
    const nk_css_value_t *pos = &v[NK_PROP_POSITION];
    YGNodeStyleSetPositionType(n, pos->unit != NK_UNIT_KEYWORD || pos->kw == NK_KW_STATIC ? YGPositionTypeStatic
                                  : (pos->kw == NK_KW_ABSOLUTE ? YGPositionTypeAbsolute : YGPositionTypeRelative));
    bool clip, sx, sy;
    overflow_axes(el, &clip, &sx, &sy);
    if (sx || sy)
    {
        YGNodeStyleSetOverflow(n, YGOverflowScroll);
    }
    else if (clip)
    {
        YGNodeStyleSetOverflow(n, YGOverflowHidden);
    }
}

static float line_height_px(nk_node_t el)
{
    const nk_css_value_t *lh = &g_style[el].v[NK_PROP_LINE_HEIGHT];
    float fs = font_px(el);
    if (lh->unit == NK_UNIT_NUMBER) { return lh->num * fs; }
    if (lh->unit == NK_UNIT_PX || lh->unit == NK_UNIT_REM || lh->unit == NK_UNIT_EM) { return to_px(lh, fs); }
    if (lh->unit == NK_UNIT_PERCENT) { return lh->num * fs / 100.0f; }
    return fs * 1.25f;
}

/* Inter Display (optical size for big type) takes over from this size up, unless the
   family is forced with `font-family: "Inter Text"` / `"Inter Display"`. */
#define DISPLAY_MIN_PX 28.0f

/* font-weight snapped to the bundled 300/400/500/600/700; unset and `normal` are 400. */
static int weight_index(nk_node_t el)
{
    const nk_css_value_t *w = &g_style[el].v[NK_PROP_FONT_WEIGHT];
    float n = 400.0f;
    if (w->unit == NK_UNIT_KEYWORD)
    {
        n = (w->kw == NK_KW_BOLD) ? 700.0f : 400.0f;
    }
    else if (w->unit == NK_UNIT_NUMBER)
    {
        n = w->num;
    }
    return n < 350.0f ? 0 : n < 450.0f ? 1 : n < 550.0f ? 2 : n < 650.0f ? 3 : 4;
}

/* NanoVG font id for the element's family, weight and size. Missing weights/families fall
   back to the nearest loaded weight, then to the text family. */
static int font_id(nk_node_t el)
{
    int kw = g_style[el].v[NK_PROP_FONT_FAMILY].kw;
    int fam = FAM_TEXT;
    if (kw == NK_KW_FAMILY_ICON || kw == NK_KW_FAMILY_ICON_FILL)
    {
        fam = (kw == NK_KW_FAMILY_ICON) ? FAM_ICON : FAM_ICON_FILL;
    }
    else if (kw >= NK_KW_FAMILY_FACE && kw <= NK_KW_FAMILY_FACE_LAST)
    {
        fam = FAM_FACE + kw - NK_KW_FAMILY_FACE;
    }
    else if (kw == NK_KW_FAMILY_DISPLAY || (kw != NK_KW_FAMILY_TEXT && font_px(el) >= DISPLAY_MIN_PX))
    {
        fam = FAM_DISPLAY;
    }
    int w = weight_index(el);
    for (;;)
    {
        for (int d = 0; d < WGT_COUNT; d++)
        {
            if (w - d >= 0 && g_font[fam][w - d] >= 0)
            {
                return g_font[fam][w - d];
            }
            if (w + d < WGT_COUNT && g_font[fam][w + d] >= 0)
            {
                return g_font[fam][w + d];
            }
        }
        if (fam == FAM_TEXT)
        {
            return -1;
        }
        fam = FAM_TEXT;
    }
}

/* Resource name of the bundled font a NanoVG id belongs to, or NULL. */
static const char *font_file_of(int id)
{
    static const char *const FILES[FAM_ICON][WGT_COUNT] =
    {
        { "Inter-Light.ttf", "Inter-Regular.ttf", "Inter-Medium.ttf", "Inter-SemiBold.ttf", "Inter-Bold.ttf" },
        { "InterDisplay-Light.ttf", "InterDisplay-Regular.ttf", "InterDisplay-Medium.ttf", "InterDisplay-SemiBold.ttf", "InterDisplay-Bold.ttf" },
    };
    for (int f = 0; f < FAM_ICON; f++)
    {
        for (int w = 0; w < WGT_COUNT; w++)
        {
            if (g_font[f][w] == id)
            {
                return FILES[f][w];
            }
        }
    }
    return NULL;
}

static float letter_spacing_px(nk_node_t el)
{
    const nk_css_value_t *v = &g_style[el].v[NK_PROP_LETTER_SPACING];
    return v->unit == NK_UNIT_PX ? v->num : 0.0f;
}

static void set_font(nk_node_t el)
{
    nvgFontFaceId(g_vg, font_id(el));
    nvgFontSize(g_vg, font_px(el));
    nvgTextLetterSpacing(g_vg, letter_spacing_px(el));
}

/* Rows of one text box, honouring white-space: nowrap (one row) and line-clamp (at most N rows).
   *cut is set when the text continues past the last row returned (clamped); then the last row
   must be drawn ellipsized from its start to the end of the text. */
static int text_rows(nk_node_t el, const char *t, const char *e, float avail, NVGtextRow *rows, bool *cut)
{
    const nk_style_t *s = &g_style[el];
    const nk_css_value_t *ws = &s->v[NK_PROP_WHITE_SPACE];
    const nk_css_value_t *lc = &s->v[NK_PROP_LINE_CLAMP];
    int clamp = (lc->unit == NK_UNIT_NUMBER && lc->num >= 1.0f) ? (int)lc->num : 0;
    *cut = false;
    if (ws->unit == NK_UNIT_KEYWORD && ws->kw == NK_KW_NOWRAP)
    {
        if (t == e)
        {
            return 0;
        }
        memset(&rows[0], 0, sizeof rows[0]);
        rows[0].start = t;
        rows[0].end = e;
        rows[0].next = e;
        rows[0].width = nvgTextBounds(g_vg, 0, 0, t, e, NULL);
        return 1;
    }
    if (clamp > 0 && clamp < MAX_ROWS)
    {
        int n = nvgTextBreakLines(g_vg, t, e, avail, rows, clamp + 1);
        if (n > clamp)
        {
            n = clamp;
            *cut = true;
        }
        return n;
    }
    return nvgTextBreakLines(g_vg, t, e, avail, rows, MAX_ROWS);
}

/* Longest prefix of [s, e) that fits in `w` together with an ellipsis; returns its end and
   writes the width of prefix + ellipsis. Trailing spaces before the ellipsis are dropped. */
#define ELLIPSIS "\xE2\x80\xA6"
static const char *fit_ellipsis(const char *s, const char *e, float w, float *out_w)
{
    static NVGglyphPosition pos[1024];
    float ell = nvgTextBounds(g_vg, 0, 0, ELLIPSIS, NULL, NULL);
    int n = nvgTextGlyphPositions(g_vg, 0, 0, s, e, pos, 1024);
    const char *cut = s;
    float cut_w = 0.0f;
    for (int i = 0; i < n; i++)
    {
        if (pos[i].maxx + ell > w)
        {
            break;
        }
        cut = (i + 1 < n) ? pos[i + 1].str : e;
        cut_w = pos[i].maxx;
    }
    while (cut > s && cut[-1] == ' ')
    {
        cut--;
        cut_w = nvgTextBounds(g_vg, 0, 0, s, cut, NULL);
    }
    *out_w = cut_w + ell;
    return cut;
}

static YGSize measure_text(YGNodeConstRef node, float width, YGMeasureMode wm, float height, YGMeasureMode hm)
{
    const box_t *b = YGNodeGetContext(node);
    NVGtextRow rows[MAX_ROWS];
    YGSize out = { 0, 0 };
    (void)height; (void)hm;
    set_font(b->owner);
    const char *t = &g_text[b->text_off];
    float avail = (wm == YGMeasureModeUndefined) ? 1e9f : width;
    bool cut;
    int n = text_rows(b->owner, t, t + b->text_len, avail, rows, &cut);
    float maxw = 0;
    for (int i = 0; i < n; i++)
    {
        if (rows[i].width > maxw) { maxw = rows[i].width; }
    }
    if (cut) { maxw = avail; }
    out.width = (wm == YGMeasureModeExactly) ? width : ceilf(maxw);
    if (wm == YGMeasureModeAtMost && out.width > width) { out.width = width; }
    out.height = (float)n * line_height_px(b->owner);
    return out;
}

/* Append the (already whitespace-collapsed) text under `n` to the pool. */
static void collect_text(nk_node_t n)
{
    const nk_dnode_t *d = &g_dom.nodes[n];
    if (d->tag == NK_TAG_TEXT)
    {
        const char *s = nk_dom_str(&g_dom, d->text);
        uint32_t len = d->text.len;
        if (g_text_used + len + 1 < TEXT_POOL)
        {
            memcpy(&g_text[g_text_used], s, len);
            g_text_used += len;
        }
        return;
    }
    for (nk_node_t c = d->first_child; c != NK_NODE_NONE; c = g_dom.nodes[c].next_sibling)
    {
        collect_text(c);
    }
}

static box_t *new_box(YGNodeRef y, nk_node_t owner)
{
    if (g_nbox >= MAX_BOXES)
    {
        return NULL;
    }
    box_t *b = &g_box[g_nbox++];
    memset(b, 0, sizeof(*b));
    b->y = y;
    b->owner = owner;
    YGNodeSetContext(y, b);
    return b;
}

/* Phosphor icons by name: the sorted `name codepoint` lines of the embedded icons.txt, parsed
   once into (offset, length, codepoint) triples. The weight (Light/Fill) comes from the family. */
extern const nk_resource_t nk_icon_res[];
extern const size_t nk_icon_res_count;

#define ICON_MAX 2048
static struct { uint32_t off; uint8_t len; uint16_t cp; } g_icons[ICON_MAX];
static const char *g_icon_txt;
static int g_nicons = -1;

static void icons_load(void)
{
    g_nicons = 0;
    for (size_t i = 0; i < nk_icon_res_count; i++)
    {
        if (strcmp(nk_icon_res[i].name, "icons.txt") != 0) { continue; }
        const char *p = (const char *)nk_icon_res[i].data, *end = p + nk_icon_res[i].size;
        g_icon_txt = p;
        while (p < end && g_nicons < ICON_MAX)
        {
            const char *sp = p;
            while (p < end && *p != ' ' && *p != '\n') { p++; }
            if (p >= end || *p != ' ') { break; }
            int len = (int)(p - sp);
            uint32_t cp = 0;
            for (p++; p < end && *p != '\n' && *p != '\r'; p++)
            {
                cp = cp * 16 + (uint32_t)((*p <= '9') ? *p - '0' : *p - 'a' + 10);
            }
            while (p < end && (*p == '\n' || *p == '\r')) { p++; }
            g_icons[g_nicons].off = (uint32_t)(sp - g_icon_txt);
            g_icons[g_nicons].len = (uint8_t)len;
            g_icons[g_nicons].cp = (uint16_t)cp;
            g_nicons++;
        }
    }
}

static int icon_lookup(const char *name, size_t n)
{
    int lo = 0, hi = g_nicons - 1;
    while (lo <= hi)
    {
        int mid = (lo + hi) / 2;
        size_t ml = g_icons[mid].len;
        int c = memcmp(name, g_icon_txt + g_icons[mid].off, n < ml ? n : ml);
        if (c == 0) { c = (n > ml) - (n < ml); }
        if (c == 0) { return g_icons[mid].cp; }
        if (c < 0) { hi = mid - 1; } else { lo = mid + 1; }
    }
    return -1;
}

/* An icon-family run that is exactly an icon name (`caret-right`, or the web font's ligature
   spelling `caret-right-light` / `caret-right-fill`) becomes its glyph. Anything else is left
   as is (and draws nothing: the icon fonts have no letters). Returns the new end. */
static uint32_t icon_substitute(uint32_t start, uint32_t end)
{
    if (g_nicons < 0) { icons_load(); }
    size_t n = end - start;
    int cp = icon_lookup(&g_text[start], n);
    if (cp < 0 && n > 6 && !memcmp(&g_text[end - 6], "-light", 6)) { cp = icon_lookup(&g_text[start], n - 6); }
    if (cp < 0 && n > 5 && !memcmp(&g_text[end - 5], "-fill", 5)) { cp = icon_lookup(&g_text[start], n - 5); }
    if (cp < 0 || start + 4 >= TEXT_POOL) { return end; }
    g_text[start] = (char)(0xE0 | (cp >> 12));
    g_text[start + 1] = (char)(0x80 | ((cp >> 6) & 63));
    g_text[start + 2] = (char)(0x80 | (cp & 63));
    return start + 3;
}

static void emit_text_leaf(YGNodeRef parent, nk_node_t el, nk_node_t first, nk_node_t last_excl)
{
    /* A run that is exactly one span (plus blank text) takes the span's style. */
    nk_node_t span = NK_NODE_NONE;
    uint32_t nspan = 0, nreal = 0;
    for (nk_node_t c = first; c != last_excl; c = g_dom.nodes[c].next_sibling)
    {
        if (g_dom.nodes[c].tag == NK_TAG_SPAN) { span = c; nspan++; }
        else if (g_dom.nodes[c].text.len > 1 || nk_dom_str(&g_dom, g_dom.nodes[c].text)[0] != ' ') { nreal++; }
    }
    if (nspan == 1 && nreal == 0) { el = span; }
    uint32_t start = g_text_used;
    for (nk_node_t c = first; c != last_excl; c = g_dom.nodes[c].next_sibling)
    {
        collect_text(c);
    }
    /* trim */
    while (start < g_text_used && g_text[start] == ' ') { start++; }
    uint32_t end = g_text_used;
    while (end > start && g_text[end - 1] == ' ') { end--; }
    if (end == start)
    {
        g_text_used = start;
        return;
    }
    int fam = g_style[el].v[NK_PROP_FONT_FAMILY].kw;
    if (fam == NK_KW_FAMILY_ICON || fam == NK_KW_FAMILY_ICON_FILL)
    {
        end = icon_substitute(start, end);
    }
    g_text[end] = '\0';
    g_text_used = end + 1;
    YGNodeRef y = YGNodeNewWithConfig(g_config);
    box_t *b = new_box(y, el);
    if (!b)
    {
        YGNodeFree(y);
        return;
    }
    b->is_text = true;
    b->text_off = start;
    b->text_len = end - start;
    YGNodeSetMeasureFunc(y, measure_text);
    YGNodeInsertChild(parent, y, YGNodeGetChildCount(parent));
}

static bool name_eqi(const char *a, const char *b)
{
    for (; *a && *b; a++, b++)
    {
        char x = (*a >= 'A' && *a <= 'Z') ? (char)(*a + 32) : *a, y = (*b >= 'A' && *b <= 'Z') ? (char)(*b + 32) : *b;
        if (x != y) { return false; }
    }
    return *a == *b;
}

/* <textarea>, or an <input> of a text-like type (others, e.g. checkbox, are plain empty boxes for now). */
static bool is_field(nk_node_t n)
{
    static const char *const text_types[] = { "text", "password", "search", "email", "url", "tel", "number" };
    if (n >= g_dom.node_count)
    {
        return false;
    }
    if (g_dom.nodes[n].tag == NK_TAG_TEXTAREA)
    {
        return true;
    }
    if (g_dom.nodes[n].tag != NK_TAG_INPUT)
    {
        return false;
    }
    const char *t = nk_dom_attr(&g_dom, n, "type");
    for (size_t i = 0; t && i < sizeof text_types / sizeof text_types[0]; i++)
    {
        if (name_eqi(t, text_types[i])) { return true; }
    }
    return !t || !t[0];
}

static int attr_int(nk_node_t n, const char *name, int def)
{
    const char *a = nk_dom_attr(&g_dom, n, name);
    int v = a ? atoi(a) : 0;
    return v > 0 ? v : def;
}

/* Intrinsic content size of a field, as browsers: `size`/`cols` characters wide, `rows` lines high. */
static YGSize measure_field(YGNodeConstRef node, float width, YGMeasureMode wm, float height, YGMeasureMode hm)
{
    const box_t *b = YGNodeGetContext(node);
    bool ta = g_dom.nodes[b->owner].tag == NK_TAG_TEXTAREA;
    float fs = font_px(b->owner), lh = line_height_px(b->owner);
    YGSize out;
    out.width = (float)attr_int(b->owner, ta ? "cols" : "size", 20) * fs * 0.5f;
    out.height = (float)(ta ? attr_int(b->owner, "rows", 2) : 1) * lh;
    if (wm == YGMeasureModeExactly || (wm == YGMeasureModeAtMost && out.width > width)) { out.width = width; }
    if (hm == YGMeasureModeExactly || (hm == YGMeasureModeAtMost && out.height > height)) { out.height = height; }
    return out;
}

static YGNodeRef build_element(nk_node_t el)
{
    const nk_css_value_t *disp = &g_style[el].v[NK_PROP_DISPLAY];
    if (g_dom.nodes[el].tag == NK_TAG_STYLE || g_dom.nodes[el].tag == NK_TAG_LINK ||
        g_dom.nodes[el].tag == NK_TAG_SCRIPT || g_dom.nodes[el].tag == NK_TAG_TITLE ||
        (disp->unit == NK_UNIT_KEYWORD && disp->kw == NK_KW_DISPLAY_NONE))
    {
        return NULL;
    }
    YGNodeRef y = YGNodeNewWithConfig(g_config);
    box_t *box = new_box(y, el);
    if (!box)
    {
        YGNodeFree(y);
        return NULL;
    }
    apply_style(y, el);
    if (is_field(el))
    {
        /* A leaf: its text is painted by the edit module and never changes its size. */
        YGNodeStyleSetOverflow(y, YGOverflowVisible);
        YGNodeSetMeasureFunc(y, measure_field);
        return y;
    }
    box->scroll = YGNodeStyleGetOverflow(y) == YGOverflowScroll;

    nk_node_t c = g_dom.nodes[el].first_child;
    while (c != NK_NODE_NONE)
    {
        if (is_inline_node(c))
        {
            nk_node_t run_end = c;
            while (run_end != NK_NODE_NONE && is_inline_node(run_end))
            {
                run_end = g_dom.nodes[run_end].next_sibling;
            }
            emit_text_leaf(y, el, c, run_end);
            c = run_end;
        }
        else
        {
            YGNodeRef cy = build_element(c);
            if (cy)
            {
                YGNodeInsertChild(y, cy, YGNodeGetChildCount(y));
            }
            c = g_dom.nodes[c].next_sibling;
        }
    }
    if (box->scroll)
    {
        /* Content keeps its natural size and overflows (browsers get this from min-size:auto,
           which Yoga lacks): no shrinking unless the author asked for it. */
        for (size_t i = 0; i < YGNodeGetChildCount(y); i++)
        {
            YGNodeRef cy = YGNodeGetChild(y, i);
            const box_t *cb = YGNodeGetContext(cy);
            if (cb->is_text || g_style[cb->owner].v[NK_PROP_FLEX_SHRINK].unit == NK_UNIT_NONE)
            {
                YGNodeStyleSetFlexShrink(cy, 0.0f);
            }
        }
    }
    return y;
}

/* After a layout pass: record every scroll container's client and content size. */
static void update_scroll_extents(void)
{
    scroll_begin_pass();
    for (uint32_t i = 0; i < g_nbox; i++)
    {
        const box_t *b = &g_box[i];
        if (!b->scroll || YGNodeStyleGetDisplay(b->y) == YGDisplayNone)
        {
            continue;
        }
        YGNodeRef y = b->y;
        float bl = YGNodeLayoutGetBorder(y, YGEdgeLeft), bt = YGNodeLayoutGetBorder(y, YGEdgeTop);
        float vw = YGNodeLayoutGetWidth(y) - bl - YGNodeLayoutGetBorder(y, YGEdgeRight);
        float vh = YGNodeLayoutGetHeight(y) - bt - YGNodeLayoutGetBorder(y, YGEdgeBottom);
        float right = 0.0f, bottom = 0.0f;
        for (size_t k = 0; k < YGNodeGetChildCount(y); k++)
        {
            YGNodeRef c = YGNodeGetChild(y, k);
            if (YGNodeStyleGetDisplay(c) == YGDisplayNone)
            {
                continue;
            }
            right = fmaxf(right, YGNodeLayoutGetLeft(c) + YGNodeLayoutGetWidth(c) + YGNodeLayoutGetMargin(c, YGEdgeRight));
            bottom = fmaxf(bottom, YGNodeLayoutGetTop(c) + YGNodeLayoutGetHeight(c) + YGNodeLayoutGetMargin(c, YGEdgeBottom));
        }
        float cw = right - bl + YGNodeLayoutGetPadding(y, YGEdgeRight);
        float ch = bottom - bt + YGNodeLayoutGetPadding(y, YGEdgeBottom);
        bool clip, sx, sy;
        overflow_axes(b->owner, &clip, &sx, &sy);
        scroll_set_extent(b->owner, sx, sy, vw, vh, fmaxf(cw, vw), fmaxf(ch, vh));
    }
    scroll_end_pass();
}

static void calc_layout(void)
{
    YGNodeStyleSetWidth(g_root, g_vw);
    YGNodeStyleSetHeight(g_root, g_vh);
    YGNodeCalculateLayout(g_root, g_vw, g_vh, YGDirectionLTR);
    update_scroll_extents();
    g_laid_out = true;
}

static void reset_tree(void)
{
    if (g_root)
    {
        YGNodeFreeRecursive(g_root);
        g_root = NULL;
    }
    g_nbox = 0;
    g_text_used = 0;
}

static void snapshot_sheet(void)
{
    g_base.rules = g_sheet.rule_count;
    g_base.sels = g_sheet.selector_count;
    g_base.decls = g_sheet.decl_count;
    g_base.pool = g_sheet.pool_used;
}

/* Fonts compiled into the library by nk_embed_resources (see libs/nanokit/CMakeLists.txt). */
extern const nk_resource_t nk_font_res[];
extern const size_t nk_font_res_count;

static const unsigned char *builtin_font(const char *name, size_t *size)
{
    for (size_t i = 0; i < nk_font_res_count; i++)
    {
        if (!strcmp(nk_font_res[i].name, name))
        {
            *size = nk_font_res[i].size;
            return nk_font_res[i].data;
        }
    }
    return NULL;
}

static NVGcolor color_of(uint32_t rgba)
{
    return nvgRGBA((rgba >> 24) & 255, (rgba >> 16) & 255, (rgba >> 8) & 255, rgba & 255);
}

/* Content-box offset (from the border box) and edit view of a laid-out field box. */
static void field_view(const box_t *b, edit_view_t *v, float *cx, float *cy)
{
    YGNodeRef y = b->y;
    float l = YGNodeLayoutGetBorder(y, YGEdgeLeft) + YGNodeLayoutGetPadding(y, YGEdgeLeft);
    float t = YGNodeLayoutGetBorder(y, YGEdgeTop) + YGNodeLayoutGetPadding(y, YGEdgeTop);
    float r = YGNodeLayoutGetBorder(y, YGEdgeRight) + YGNodeLayoutGetPadding(y, YGEdgeRight);
    float bt = YGNodeLayoutGetBorder(y, YGEdgeBottom) + YGNodeLayoutGetPadding(y, YGEdgeBottom);
    v->vg = g_vg;
    v->w = fmaxf(0.0f, YGNodeLayoutGetWidth(y) - l - r);
    v->h = fmaxf(0.0f, YGNodeLayoutGetHeight(y) - t - bt);
    v->font = font_id(b->owner);
    v->size = font_px(b->owner);
    v->spacing = letter_spacing_px(b->owner);
    v->lh = line_height_px(b->owner);
    v->pl = YGNodeLayoutGetPadding(y, YGEdgeLeft);
    v->pt = YGNodeLayoutGetPadding(y, YGEdgeTop);
    v->pr = YGNodeLayoutGetPadding(y, YGEdgeRight);
    v->pb = YGNodeLayoutGetPadding(y, YGEdgeBottom);
    *cx = l;
    *cy = t;
}

/* The NanoVG image of a resource, read the first time it is painted; 0 if it can't be */
static int picture(const char *src)
{
    if (!src || !src[0]) { return 0; }
    for (int i = 0; i < g_npictures; i++)
    {
        if (!strcmp(g_pictures[i].src, src)) { return g_pictures[i].image; }
    }
    char *key = g_npictures < (int)(sizeof g_pictures / sizeof g_pictures[0]) ? (char *)malloc(strlen(src) + 1) : NULL;
    if (!key) { return 0; }
    size_t size = 0;
    const unsigned char *data = nk_resource(src, &size);
    strcpy(key, src);
    g_pictures[g_npictures].src = key;
    g_pictures[g_npictures].image = data ? nvgCreateImageMem(g_vg, 0, (unsigned char *)data, (int)size) : 0;
    return g_pictures[g_npictures++].image;
}

static uint32_t text_rgba(nk_node_t el)
{
    const nk_css_value_t *c = &g_style[el].v[NK_PROP_COLOR];
    return c->unit == NK_UNIT_COLOR ? c->rgba : 0x000000FF;
}

static bool caret_phase_on(void)
{
    return fmod(scroll_now_ms() - g_blink_ms, 2.0 * BLINK_MS) < BLINK_MS;
}

static void paint_field(const box_t *b, float x, float y)
{
    edit_view_t v;
    float cx, cy;
    field_view(b, &v, &cx, &cy);
    edit_field_t *f = edit_field(b->owner, true);
    if (!f)
    {
        return;
    }
    bool focused = b->owner == g_focus;
    bool native = focused && g_native_edit;
    edit_paint(f, &v, x + cx, y + cy, color_of(text_rgba(b->owner)), nk_dom_attr(&g_dom, b->owner, "placeholder"),
               focused, caret_phase_on(), !native);
}

/* Thin rounded scrollbar thumb, shown briefly after the container scrolled (overlay style). */
static void paint_indicator(nk_node_t n, float x, float y)
{
    const scroll_t *s = scroll_of(n);
    float a = scroll_indicator_alpha(n);
    if (a <= 0.0f)
    {
        return;
    }
    NVGcolor col = nvgRGBAf(0.5f, 0.5f, 0.5f, 0.75f * a);
    float my = scroll_max_y(s), mx = scroll_max_x(s);
    if (my > 0.0f)
    {
        float th = fmaxf(24.0f, s->vh * s->vh / s->ch) - 4.0f;
        float ty = y + 2.0f + (s->vh - 4.0f - th) * (s->y / my);
        nvgBeginPath(g_vg);
        nvgRoundedRect(g_vg, x + s->vw - 6.0f, ty, 4.0f, th, 2.0f);
        nvgFillColor(g_vg, col);
        nvgFill(g_vg);
    }
    if (mx > 0.0f)
    {
        float tw = fmaxf(24.0f, s->vw * s->vw / s->cw) - 4.0f;
        float tx = x + 2.0f + (s->vw - 4.0f - tw) * (s->x / mx);
        nvgBeginPath(g_vg);
        nvgRoundedRect(g_vg, tx, y + s->vh - 6.0f, tw, 4.0f, 2.0f);
        nvgFillColor(g_vg, col);
        nvgFill(g_vg);
    }
}

/* ---- Motion: opacity, translate and their transitions ---------------------------------------------
   Every element keeps the values it is currently drawn with (g_anim). restyle() compares them with the
   freshly resolved style and, when `transition` covers the change, eases towards the new value over
   real time; otherwise they snap. Painting and hit-testing read the current values only, so layout
   is never touched (as in CSS). Opacity is applied as NanoVG global alpha per element, multiplied
   down the tree: overlapping children of a translucent parent show through each other (no group
   compositing; that would need an offscreen pass per element). */

typedef struct
{
    bool init, active;
    float cur[3], from[3], to[3];   /* opacity, translate-x, translate-y */
    uint8_t cu[2], tu[2];           /* units of translate x/y: current, target (PX | PERCENT) */
    uint8_t props;                  /* what is easing (NK_TRANS_*), for transitionend */
    double t0;
    float ms;
    uint8_t ease;
} anim_t;

static anim_t g_anim[NK_DOM_MAX_NODES];
static uint32_t g_nactive;
static float g_alpha = 1.0f;

/* The transitions' own clock, in ms. It runs with the frames (nk_tick), not with the wall: a transition starts at the
   first frame that draws it, so the time it takes to build and lay out the new page isn't cut off its beginning, and
   a late frame slows it by a moment instead of making it jump. */
#define ANIM_MAX_STEP_MS 34.0
static double g_anim_now, g_tick_ms = -1.0, g_wall_ms = -1.0;
static bool g_ticked;       /* this frame's nk_tick has advanced the clock */

static float ease_eval(int kind, float x)
{
    static const float P[5][4] = { { 0.25f, 0.1f, 0.25f, 1.0f }, { 0, 0, 1, 1 }, { 0.42f, 0, 1, 1 }, { 0, 0, 0.58f, 1 }, { 0.42f, 0, 0.58f, 1 } };
    const float *p = kind >= NK_EASE_CUSTOM ? nk_css_curve(kind - NK_EASE_CUSTOM) : kind >= 0 ? P[kind] : NULL;
    if (kind == NK_EASE_LINEAR || !p)
    {
        return x;
    }
    float lo = 0.0f, hi = 1.0f, t = x;
    for (int i = 0; i < 24; i++)
    {
        t = (lo + hi) * 0.5f;
        float u = 1.0f - t;
        float bx = 3.0f * u * u * t * p[0] + 3.0f * u * t * t * p[2] + t * t * t;
        if (bx < x) { lo = t; } else { hi = t; }
    }
    float u = 1.0f - t;
    return 3.0f * u * u * t * p[1] + 3.0f * u * t * t * p[3] + t * t * t;
}

static void anim_target(nk_node_t n, float to[3], uint8_t tu[2])
{
    const nk_style_t *s = &g_style[n];
    const nk_css_value_t *o = &s->v[NK_PROP_OPACITY];
    to[0] = o->unit == NK_UNIT_NUMBER ? fminf(o->num, 1.0f) : 1.0f;
    for (int a = 0; a < 2; a++)
    {
        const nk_css_value_t *v = &s->v[NK_PROP_TRANSLATE_X + a];
        bool ok = v->unit == NK_UNIT_PX || v->unit == NK_UNIT_PERCENT;
        to[1 + a] = ok ? v->num : 0.0f;
        tu[a] = ok ? v->unit : NK_UNIT_PX;
    }
}

/* After a style pass: start, redirect or snap each element's motion. */
static void anim_retarget(void)
{
    g_nactive = 0;
    for (nk_node_t n = 0; n < g_dom.node_count; n++)
    {
        anim_t *a = &g_anim[n];
        if (n != 0 && !nk_dom_attached(&g_dom, n))
        {
            a->init = a->active = false;    /* detached (its id may be reused): forget */
            continue;
        }
        float to[3];
        uint8_t tu[2];
        anim_target(n, to, tu);
        if (!a->init)
        {
            memset(a, 0, sizeof *a);
            a->init = true;
            memcpy(a->cur, to, sizeof to);
            memcpy(a->to, to, sizeof to);
            memcpy(a->cu, tu, sizeof tu);
            memcpy(a->tu, tu, sizeof tu);
            continue;
        }
        if (a->tu[0] != tu[0] || a->tu[1] != tu[1] || memcmp(a->to, to, sizeof to))
        {
            const nk_style_t *s = &g_style[n];
            int mask = (int)s->v[NK_PROP_TRANSITION_PROPS].num;
            float ms = s->v[NK_PROP_TRANSITION_MS].num;
            memcpy(a->from, a->cur, sizeof to);
            uint8_t fu[2] = { a->cu[0], a->cu[1] };
            memcpy(a->to, to, sizeof to);
            memcpy(a->tu, tu, sizeof tu);
            a->props = 0;
            /* a component eases only if its property is listed and the units agree; else it snaps */
            if (a->from[0] != to[0])
            {
                if ((mask & NK_TRANS_OPACITY) && ms > 0.0f) { a->props |= NK_TRANS_OPACITY; } else { a->cur[0] = to[0]; }
            }
            for (int k = 0; k < 2; k++)
            {
                if (a->from[1 + k] == to[1 + k] && fu[k] == tu[k]) { continue; }
                if ((mask & NK_TRANS_TRANSFORM) && ms > 0.0f && fu[k] == tu[k]) { a->props |= NK_TRANS_TRANSFORM; }
                else { a->cur[1 + k] = to[1 + k]; a->cu[k] = tu[k]; }
            }
            a->active = a->props != 0;
            a->t0 = -1.0;       /* from the next frame */
            a->ms = ms;
            a->ease = (uint8_t)s->v[NK_PROP_TRANSITION_EASE].num;
        }
        g_nactive += a->active;
    }
}

/* Bring the running transitions to g_anim_now; fires transitionend for the finished ones. True while any runs. */
static bool anim_step(void)
{
    if (!g_nactive)
    {
        return false;
    }
    struct { nk_node_t n; uint8_t props; } done[32];
    int nd = 0;
    for (nk_node_t n = 0; n < g_dom.node_count; n++)
    {
        anim_t *a = &g_anim[n];
        if (!a->active)
        {
            continue;
        }
        if (a->t0 < 0.0) { a->t0 = g_anim_now; }
        float p = (float)((g_anim_now - a->t0) / a->ms);
        if (p >= 1.0f)
        {
            memcpy(a->cur, a->to, sizeof a->cur);
            memcpy(a->cu, a->tu, sizeof a->cu);
            a->active = false;
            g_nactive--;
            if (nd < 32) { done[nd].n = n; done[nd++].props = a->props; }
            continue;
        }
        float e = ease_eval(a->ease, p < 0.0f ? 0.0f : p);
        for (int k = 0; k < 3; k++)
        {
            a->cur[k] = a->from[k] + (a->to[k] - a->from[k]) * e;
        }
    }
    for (int i = 0; i < nd; i++)
    {
        if (done[i].props & NK_TRANS_OPACITY) { nk_js_fire(EV_TRANSITIONEND, done[i].n, "opacity", 0, NULL); }
        if (done[i].props & NK_TRANS_TRANSFORM) { nk_js_fire(EV_TRANSITIONEND, done[i].n, "transform", 0, NULL); }
    }
    if (nd)
    {
        nk_layout_refresh();
    }
    return g_nactive > 0;
}

/* Where a box is drawn relative to its layout position (translate), in px. */
static void box_shift(const box_t *b, YGNodeRef y, float *dx, float *dy)
{
    *dx = *dy = 0.0f;
    if (b->is_text)
    {
        return;
    }
    const anim_t *a = &g_anim[b->owner];
    if (!a->init)
    {
        return;
    }
    *dx = a->cu[0] == NK_UNIT_PERCENT ? a->cur[1] * YGNodeLayoutGetWidth(y) * 0.01f : a->cur[1];
    *dy = a->cu[1] == NK_UNIT_PERCENT ? a->cur[2] * YGNodeLayoutGetHeight(y) * 0.01f : a->cur[2];
}

static bool box_moves(const box_t *b)
{
    const anim_t *a = &g_anim[b->owner];
    return !b->is_text && a->init && (a->cur[1] != 0.0f || a->cur[2] != 0.0f || a->active);
}


/* position other than static: drawn over (and hit before) its siblings that aren't, as in CSS. */
static bool positioned(YGNodeRef y)
{
    const box_t *b = YGNodeGetContext(y);
    return !b->is_text && YGNodeStyleGetPositionType(y) != YGPositionTypeStatic;
}

static void paint_box_inner(YGNodeRef y, float ox, float oy);

static void paint_box(YGNodeRef y, float ox, float oy)
{
    const box_t *b = YGNodeGetContext(y);
    float dx, dy;
    box_shift(b, y, &dx, &dy);
    float alpha = g_alpha;
    if (!b->is_text)
    {
        g_alpha *= g_anim[b->owner].init ? g_anim[b->owner].cur[0] : 1.0f;
    }
    if (g_alpha > 0.002f)
    {
        nvgGlobalAlpha(g_vg, g_alpha);
        paint_box_inner(y, ox + dx, oy + dy);
    }
    g_alpha = alpha;
    nvgGlobalAlpha(g_vg, g_alpha);
}

static void paint_box_inner(YGNodeRef y, float ox, float oy)
{
    const box_t *b = YGNodeGetContext(y);
    if (YGNodeStyleGetDisplay(y) == YGDisplayNone)
    {
        return;
    }
    float x = ox + YGNodeLayoutGetLeft(y);
    float yy = oy + YGNodeLayoutGetTop(y);
    float w = YGNodeLayoutGetWidth(y);
    float h = YGNodeLayoutGetHeight(y);

    if (b->is_text)
    {
        const nk_style_t *s = &g_style[b->owner];
        NVGtextRow rows[MAX_ROWS];
        const char *t = &g_text[b->text_off];
        set_font(b->owner);
        float lh = line_height_px(b->owner);
        float asc, desc, lineh;
        nvgTextMetrics(g_vg, &asc, &desc, &lineh);
        bool cut;
        int n = text_rows(b->owner, t, t + b->text_len, w + 0.5f, rows, &cut);
        const nk_css_value_t *to = &s->v[NK_PROP_TEXT_OVERFLOW];
        bool ellipsis = to->unit == NK_UNIT_KEYWORD && to->kw == NK_KW_ELLIPSIS;
        const nk_css_value_t *ta = &s->v[NK_PROP_TEXT_ALIGN];
        nvgFillColor(g_vg, color_of(s->v[NK_PROP_COLOR].unit == NK_UNIT_COLOR ? s->v[NK_PROP_COLOR].rgba : 0x000000FF));
        nvgTextAlign(g_vg, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE);
        for (int i = 0; i < n; i++)
        {
            float tx = x;
            if (ta->unit == NK_UNIT_KEYWORD && ta->kw == NK_KW_TEXT_CENTER) { tx = x + (w - rows[i].width) * 0.5f; }
            else if (ta->unit == NK_UNIT_KEYWORD && ta->kw == NK_KW_RIGHT) { tx = x + (w - rows[i].width); }
            float base = yy + (float)i * lh + (lh - lineh) * 0.5f + asc;
            const char *end = rows[i].end;
            bool ell = (cut && i == n - 1) || (ellipsis && rows[i].width > w + 0.5f && n == 1);
            if (ell)
            {
                /* the clamped last row continues to the end of the text; fit it with the ellipsis */
                float fw;
                end = fit_ellipsis(rows[i].start, (cut && i == n - 1) ? t + b->text_len : rows[i].end, w, &fw);
                nvgText(g_vg, tx, base, rows[i].start, end);
                nvgText(g_vg, tx + nvgTextBounds(g_vg, 0, 0, rows[i].start, end, NULL), base, ELLIPSIS, NULL);
                continue;
            }
            nvgText(g_vg, tx, base, rows[i].start, end);
        }
        return;
    }

    const nk_style_t *s = &g_style[b->owner];
    const nk_css_value_t *bg = &s->v[NK_PROP_BACKGROUND_COLOR];
    const nk_css_value_t *rad = &s->v[NK_PROP_BORDER_RADIUS];
    float r = (rad->unit == NK_UNIT_PX || rad->unit == NK_UNIT_REM || rad->unit == NK_UNIT_EM) ? to_px(rad, font_px(b->owner)) : 0.0f;
    if (r > fminf(w, h) * 0.5f) { r = fminf(w, h) * 0.5f; }

    if (bg->unit == NK_UNIT_COLOR && (bg->rgba & 255))
    {
        nvgBeginPath(g_vg);
        nvgRoundedRect(g_vg, x, yy, w, h, r);
        nvgFillColor(g_vg, color_of(bg->rgba));
        nvgFill(g_vg);
    }
    float bt = YGNodeLayoutGetBorder(y, YGEdgeTop), br = YGNodeLayoutGetBorder(y, YGEdgeRight);
    float bb = YGNodeLayoutGetBorder(y, YGEdgeBottom), bl = YGNodeLayoutGetBorder(y, YGEdgeLeft);
    const nk_css_value_t *bc = &s->v[NK_PROP_BORDER_COLOR];
    uint32_t bcol = bc->unit == NK_UNIT_COLOR ? bc->rgba : (s->v[NK_PROP_COLOR].unit == NK_UNIT_COLOR ? s->v[NK_PROP_COLOR].rgba : 0x000000FF);
    if (bt > 0 && bt == br && br == bb && bb == bl)
    {
        nvgBeginPath(g_vg);
        nvgRoundedRect(g_vg, x + bt * 0.5f, yy + bt * 0.5f, w - bt, h - bt, fmaxf(r - bt * 0.5f, 0.0f));
        nvgStrokeColor(g_vg, color_of(bcol));
        nvgStrokeWidth(g_vg, bt);
        nvgStroke(g_vg);
    }
    else if (bt > 0 || br > 0 || bb > 0 || bl > 0)
    {
        nvgBeginPath(g_vg);
        if (bt > 0) { nvgRect(g_vg, x, yy, w, bt); }
        if (bb > 0) { nvgRect(g_vg, x, yy + h - bb, w, bb); }
        if (bl > 0) { nvgRect(g_vg, x, yy + bt, bl, h - bt - bb); }
        if (br > 0) { nvgRect(g_vg, x + w - br, yy + bt, br, h - bt - bb); }
        nvgFillColor(g_vg, color_of(bcol));
        nvgFill(g_vg);
    }

    if (g_dom.nodes[b->owner].tag == NK_TAG_CANVAS)
    {
        for (int i = 0; i < g_ncanvas; i++)
        {
            if (g_canvas[i].node == b->owner && g_canvas[i].image > 0)
            {
                float ix = x + bl, iy = yy + bt;
                NVGpaint p = nvgImagePattern(g_vg, ix, iy, w - bl - br, h - bt - bb, 0.0f, g_canvas[i].image, 1.0f);
                nvgBeginPath(g_vg);
                nvgRoundedRect(g_vg, ix, iy, w - bl - br, h - bt - bb, fmaxf(r - bt, 0.0f));
                nvgFillPaint(g_vg, p);
                nvgFill(g_vg);
            }
        }
    }

    if (g_dom.nodes[b->owner].tag == NK_TAG_IMG)
    {
        int image = picture(nk_dom_attr(&g_dom, b->owner, "src"));
        float ix = x + bl, iy = yy + bt, iw = w - bl - br, ih = h - bt - bb;
        if (image > 0)
        {
            nvgBeginPath(g_vg);
            nvgRoundedRect(g_vg, ix, iy, iw, ih, fmaxf(r - bt, 0.0f));
            nvgFillPaint(g_vg, nvgImagePattern(g_vg, ix, iy, iw, ih, 0.0f, image, 1.0f));
            nvgFill(g_vg);
        }
    }

    if (g_dom.nodes[b->owner].tag == NK_TAG_SVG)
    {
        const nk_css_value_t *cc = &s->v[NK_PROP_COLOR];
        const char *vb = nk_dom_attr(&g_dom, b->owner, "viewbox");
        float pl = bl + YGNodeLayoutGetPadding(y, YGEdgeLeft), pt = bt + YGNodeLayoutGetPadding(y, YGEdgeTop);
        float pr = br + YGNodeLayoutGetPadding(y, YGEdgeRight), pb = bb + YGNodeLayoutGetPadding(y, YGEdgeBottom);
        nk_svg_paint(g_vg, nk_dom_str(&g_dom, g_dom.nodes[b->owner].text), vb ? vb : "", cc->unit == NK_UNIT_COLOR ? cc->rgba : 0x000000FF,
                     x + pl, yy + pt, w - pl - pr, h - pt - pb);
    }

    if (is_field(b->owner))
    {
        paint_field(b, x, yy);
    }

    const nk_css_value_t *ic = &s->v[NK_PROP_NK_ICON];
    if (ic->unit == NK_UNIT_KEYWORD)
    {
        /* Window-chrome glyphs drawn on whole pixels so the 1px strokes stay crisp. */
        const nk_css_value_t *cc = &s->v[NK_PROP_COLOR];
        float x0 = floorf(x + w * 0.5f - 5.0f), y0 = floorf(yy + h * 0.5f - 5.0f);
        nvgBeginPath(g_vg);
        if (ic->kw == NK_KW_ICON_MIN) { nvgMoveTo(g_vg, x0, y0 + 5.5f); nvgLineTo(g_vg, x0 + 10, y0 + 5.5f); }
        else if (ic->kw == NK_KW_ICON_MAX) { nvgRect(g_vg, x0 + 0.5f, y0 + 0.5f, 9, 9); }
        else if (ic->kw == NK_KW_ICON_RESTORE)
        {
            nvgRect(g_vg, x0 + 0.5f, y0 + 2.5f, 7, 7);
            nvgMoveTo(g_vg, x0 + 2.5f, y0 + 2.5f); nvgLineTo(g_vg, x0 + 2.5f, y0 + 0.5f);
            nvgLineTo(g_vg, x0 + 9.5f, y0 + 0.5f); nvgLineTo(g_vg, x0 + 9.5f, y0 + 7.5f); nvgLineTo(g_vg, x0 + 7.5f, y0 + 7.5f);
        }
        else if (ic->kw == NK_KW_ICON_CLOSE)
        {
            nvgMoveTo(g_vg, x0, y0); nvgLineTo(g_vg, x0 + 10, y0 + 10);
            nvgMoveTo(g_vg, x0 + 10, y0); nvgLineTo(g_vg, x0, y0 + 10);
        }
        nvgStrokeColor(g_vg, color_of(cc->unit == NK_UNIT_COLOR ? cc->rgba : 0x000000FF));
        nvgStrokeWidth(g_vg, 1.0f);
        nvgStroke(g_vg);
    }

    bool clip = YGNodeStyleGetOverflow(y) != YGOverflowVisible;
    float sx = 0.0f, sy = 0.0f;
    if (b->scroll)
    {
        const scroll_t *ss = scroll_of(b->owner);
        sx = ss->x;
        sy = ss->y;
    }
    if (clip)
    {
        nvgSave(g_vg);
        nvgIntersectScissor(g_vg, x, yy, w, h);
    }
    size_t nc = YGNodeGetChildCount(y), over = 0;
    for (size_t i = 0; i < nc * 2; i++)
    {
        YGNodeRef c = YGNodeGetChild(y, i % nc);
        if (i == nc && !over) { break; }
        over += i < nc && positioned(c);
        if (positioned(c) != (i >= nc)) { continue; }
        if (clip)
        {
            /* Cull children entirely outside the clip: long scrolled lists stay cheap. */
            float cx = x - sx + YGNodeLayoutGetLeft(c), cy = yy - sy + YGNodeLayoutGetTop(c);
            if (!box_moves(YGNodeGetContext(c)) && (cx >= x + w || cy >= yy + h || cx + YGNodeLayoutGetWidth(c) <= x || cy + YGNodeLayoutGetHeight(c) <= yy))
            {
                continue;
            }
        }
        paint_box(c, x - sx, yy - sy);
    }
    if (b->scroll)
    {
        paint_indicator(b->owner, x + bl, yy + bt);
    }
    if (clip)
    {
        nvgRestore(g_vg);
        if (r > 0.0f)
        {
            /* NanoVG can only clip to rectangles. Paint the area outside the rounded corners with the
               backdrop colour (nearest opaque ancestor background) so children don't poke out, then
               redraw the border over the result. Over the host's own drawing there is no such colour: they do. */
            uint32_t back = g_transparent ? 0 : 0xFFFFFFFF;
            for (nk_node_t a = g_dom.nodes[b->owner].parent; a != NK_NODE_NONE; a = g_dom.nodes[a].parent)
            {
                const nk_css_value_t *ab = &g_style[a].v[NK_PROP_BACKGROUND_COLOR];
                if (ab->unit == NK_UNIT_COLOR && (ab->rgba & 255) == 255) { back = ab->rgba; break; }
            }
            if (back)
            {
                nvgBeginPath(g_vg);
                nvgRect(g_vg, x - 1.0f, yy - 1.0f, w + 2.0f, h + 2.0f);
                nvgRoundedRect(g_vg, x, yy, w, h, r);
                nvgPathWinding(g_vg, NVG_HOLE);
                nvgFillColor(g_vg, color_of(back));
                nvgFill(g_vg);
            }
            if (bt > 0 && bt == br && br == bb && bb == bl)
            {
                nvgBeginPath(g_vg);
                nvgRoundedRect(g_vg, x + bt * 0.5f, yy + bt * 0.5f, w - bt, h - bt, fmaxf(r - bt * 0.5f, 0.0f));
                nvgStrokeColor(g_vg, color_of(bcol));
                nvgStrokeWidth(g_vg, bt);
                nvgStroke(g_vg);
            }
        }
    }
}

/***************************************************************
** MARK: PUBLIC FUNCTIONS
***************************************************************/

bool nk_init(NVGcontext *vg, const char *font_regular, const char *font_bold)
{
    g_vg = vg;
    nk_trace("nk_init: begin");
    if (!font_regular)
    {
        /* Built-in Inter (compiled into the library); the data outlives the context. */
        static const char *const FILES[FAM_ICON][WGT_COUNT] =
        {
            { "Inter-Light.ttf", "Inter-Regular.ttf", "Inter-Medium.ttf", "Inter-SemiBold.ttf", "Inter-Bold.ttf" },
            { "InterDisplay-Light.ttf", "InterDisplay-Regular.ttf", "InterDisplay-Medium.ttf", "InterDisplay-SemiBold.ttf", "InterDisplay-Bold.ttf" },
        };
        memset(g_font, -1, sizeof g_font);
        for (int f = 0; f < FAM_ICON; f++)
        {
            for (int w = 0; w < WGT_COUNT; w++)
            {
                size_t n = 0;
                const unsigned char *d = builtin_font(FILES[f][w], &n);
                g_font[f][w] = d ? nvgCreateFontMem(vg, FILES[f][w], (unsigned char *)d, (int)n, 0) : -1;
            }
        }
        /* Hangul (Pretendard, drawn to go with Inter) for whatever Inter lacks. */
        size_t nr = 0, nb = 0;
        const unsigned char *kr = builtin_font("Pretendard-Regular.ttf", &nr), *kb = builtin_font("Pretendard-SemiBold.ttf", &nb);
        int fr = kr ? nvgCreateFontMem(vg, "Pretendard-Regular", (unsigned char *)kr, (int)nr, 0) : -1;
        int fb = kb ? nvgCreateFontMem(vg, "Pretendard-SemiBold", (unsigned char *)kb, (int)nb, 0) : -1;
        for (int f = 0; f < FAM_ICON; f++)
        {
            for (int w = 0; w < WGT_COUNT; w++)
            {
                int k = w >= 3 ? fb : fr;
                if (g_font[f][w] >= 0 && k >= 0) { nvgAddFallbackFontId(vg, g_font[f][w], k); }
            }
        }
        /* Icon fonts have one weight; font_id() maps every font-weight to it. */
        static const char *const ICONS[2] = { "Phosphor-Light.ttf", "Phosphor-Fill.ttf" };
        for (int f = 0; f < 2; f++)
        {
            for (size_t i = 0; i < nk_icon_res_count; i++)
            {
                if (!strcmp(nk_icon_res[i].name, ICONS[f]))
                {
                    g_font[FAM_ICON + f][1] = nvgCreateFontMem(vg, ICONS[f], (unsigned char *)nk_icon_res[i].data, (int)nk_icon_res[i].size, 0);
                }
            }
        }
    }
    else
    {
        /* Caller's fonts: regular (400) and optionally bold (700); other weights use the nearest. */
        memset(g_font, -1, sizeof g_font);
        g_font[FAM_TEXT][1] = nvgCreateFont(vg, "nk-regular", font_regular);
        g_font[FAM_TEXT][4] = font_bold ? nvgCreateFont(vg, "nk-bold", font_bold) : -1;
    }
    if (!g_config)
    {
        g_config = YGConfigNew();
        YGConfigSetUseWebDefaults(g_config, true);
    }
    nk_trace("nk_init: fonts loaded");
    nk_sheet_init(&g_sheet);
    nk_css_parse(&g_sheet, nk_ua_css, strlen(nk_ua_css));
    g_ua_rules = g_sheet.rule_count;
    snapshot_sheet();
    return g_font[FAM_TEXT][1] >= 0;
}

/* The fonts of the page's @font-face rules */
static void load_faces(void)
{
    uint32_t count;
    const nk_face_t *faces = nk_css_faces(&count);
    for (int f = FAM_FACE; f < FAM_COUNT; f++)
    {
        for (int w = 0; w < WGT_COUNT; w++) { g_font[f][w] = -1; }
    }
    for (uint32_t i = 0; i < count; i++)
    {
        size_t size = 0;
        const unsigned char *data = nk_resource(faces[i].file, &size);
        int font = -1;
        for (int k = 0; k < g_npage_fonts && data; k++)
        {
            if (g_page_fonts[k].size == size && !strcmp(g_page_fonts[k].file, faces[i].file)) { font = g_page_fonts[k].font; }
        }
        if (data && font < 0 && g_npage_fonts < (int)(sizeof g_page_fonts / sizeof g_page_fonts[0]))
        {
            unsigned char *copy = (unsigned char *)malloc(size);
            char *name = (char *)malloc(strlen(faces[i].file) + 1);
            if (copy && name)
            {
                memcpy(copy, data, size);
                strcpy(name, faces[i].file);
                font = nvgCreateFontMem(g_vg, name, copy, (int)size, 1);
                g_page_fonts[g_npage_fonts].file = name;
                g_page_fonts[g_npage_fonts].size = size;
                g_page_fonts[g_npage_fonts++].font = font;
            }
            else { free(copy); free(name); }
        }
        int w = faces[i].weight;
        g_font[FAM_FACE + faces[i].kw - NK_KW_FAMILY_FACE][w < 350 ? 0 : w < 450 ? 1 : w < 550 ? 2 : w < 650 ? 3 : 4] = font;
    }
}

bool nk_add_css(const char *css, size_t len)
{
    bool ok = nk_css_parse(&g_sheet, css, len);
    snapshot_sheet();
    return ok;
}

bool nk_load_html(const char *html, size_t len)
{
    reset_tree();
    g_ncanvas = 0;
    for (int i = 0; i < g_npictures; i++)
    {
        if (g_pictures[i].image > 0) { nvgDeleteImage(g_vg, g_pictures[i].image); }
        free(g_pictures[i].src);
    }
    g_npictures = 0;
    nk_css_faces_clear();
    nk_js_page_reset();
    g_sheet.rule_count = g_base.rules;
    g_sheet.selector_count = g_base.sels;
    g_sheet.decl_count = g_base.decls;
    g_sheet.pool_used = g_base.pool;
    nk_dom_init(&g_dom);
    memset(g_anim, 0, sizeof g_anim);   /* the numbers of its nodes start anew */
    g_nactive = 0;
    scroll_reset_all();
    edit_reset_all();
    g_focus = NK_NODE_NONE;
    g_edit_drag = false;
    nk_style_set_focus(NK_NODE_NONE);
    g_tp.down = false;
    bool ok = nk_html_parse(&g_dom, html, len);

    /* <style> and <link rel=stylesheet> in document order, after UA + added CSS */
    for (uint32_t i = 0; i < g_dom.node_count; i++)
    {
        if (g_dom.nodes[i].tag == NK_TAG_STYLE)
        {
            ok &= nk_css_parse(&g_sheet, nk_dom_str(&g_dom, g_dom.nodes[i].text), g_dom.nodes[i].text.len);
        }
        else if (g_dom.nodes[i].tag == NK_TAG_LINK)
        {
            const char *rel = nk_dom_attr(&g_dom, i, "rel");
            const char *href = nk_dom_attr(&g_dom, i, "href");
            size_t n;
            const unsigned char *css = (rel && href && !strcmp(rel, "stylesheet")) ? nk_resource(href, &n) : NULL;
            if (css)
            {
                ok &= nk_css_parse(&g_sheet, (const char *)css, n);
            }
        }
    }
    load_faces();
    g_hover = g_active = g_press = g_capture = NK_NODE_NONE;
    g_pointer_down = false;
    /* Scripts run on the finished DOM, before the first style pass, so their edits cost nothing extra. */
    nk_js_run_page_scripts();
    nk_style_resolve(&g_dom, &g_sheet, g_ua_rules, NK_NODE_NONE, NK_NODE_NONE, g_style);
    g_media_state = nk_style_media_state(&g_sheet);
    nk_trace("load: parsed+styled");
    g_root = build_element(0);
    g_laid_out = false;
    nk_trace("load: yoga tree built");
    nk_js_page_shown();
    return ok && g_root;
}

static box_t *box_of_node(nk_node_t n);
static void box_page_pos(const box_t *b, float *ox, float *oy);

/* Deepest element under (px,py): later siblings are on top. */
static nk_node_t hit_box(YGNodeRef y, float ox, float oy, float px, float py)
{
    const box_t *b = YGNodeGetContext(y);
    if (YGNodeStyleGetDisplay(y) == YGDisplayNone)
    {
        return NK_NODE_NONE;
    }
    float dx, dy;
    box_shift(b, y, &dx, &dy);
    ox += dx;
    oy += dy;
    float x = ox + YGNodeLayoutGetLeft(y), yy = oy + YGNodeLayoutGetTop(y);
    float w = YGNodeLayoutGetWidth(y), h = YGNodeLayoutGetHeight(y);
    bool inside = px >= x && py >= yy && px < x + w && py < yy + h;
    if (!inside && YGNodeStyleGetOverflow(y) != YGOverflowVisible)
    {
        return NK_NODE_NONE;
    }
    float sx = 0.0f, sy = 0.0f;
    if (b->scroll)
    {
        sx = scroll_of(b->owner)->x;
        sy = scroll_of(b->owner)->y;
    }
    size_t nc = YGNodeGetChildCount(y);
    for (size_t i = nc * 2; i > 0; i--)
    {
        YGNodeRef c = YGNodeGetChild(y, (i - 1) % nc);
        if (positioned(c) != (i > nc)) { continue; }
        nk_node_t r = hit_box(c, x - sx, yy - sy, px, py);
        if (r != NK_NODE_NONE)
        {
            return r;
        }
    }
    const nk_css_value_t *pe = &g_style[b->owner].v[NK_PROP_POINTER_EVENTS];
    return inside && pe->unit != NK_UNIT_KEYWORD ? b->owner : NK_NODE_NONE;
}

static nk_node_t element_at(float x, float y)
{
    return g_root ? hit_box(g_root, 0, 0, x, y) : NK_NODE_NONE;
}

/* Nearest self-or-ancestor carrying data-action, or NONE. */
static nk_node_t action_node(nk_node_t n)
{
    for (; n != NK_NODE_NONE; n = g_dom.nodes[n].parent)
    {
        if (nk_dom_attr(&g_dom, n, "data-action"))
        {
            return n;
        }
    }
    return NK_NODE_NONE;
}

void nk_set_page_transparent(bool on)
{
    g_transparent = on;
}

bool nk_has_action(const char *action)
{
    for (nk_node_t n = 0; n < g_dom.node_count; n++)
    {
        if (g_dom.nodes[n].tag == NK_TAG_FREE || g_dom.nodes[n].tag == NK_TAG_TEXT) { continue; }
        const char *a = nk_dom_attr(&g_dom, n, "data-action");
        if (a && !strcmp(a, action)) { return true; }
    }
    return false;
}

/* Styles depend on hover/active state: recompute and rebuild the (small) tree. */
static void restyle(void)
{
    if (g_focus != NK_NODE_NONE && !nk_dom_attached(&g_dom, g_focus))
    {
        g_focus = NK_NODE_NONE;     /* the focused field was removed: it just loses focus */
        nk_style_set_focus(NK_NODE_NONE);
    }
    nk_style_resolve(&g_dom, &g_sheet, g_ua_rules, g_hover, g_active, g_style);
    anim_retarget();
    g_media_state = nk_style_media_state(&g_sheet);
    reset_tree();
    g_root = build_element(0);
    if (g_root)
    {
        calc_layout();
    }
}

static bool set_state(nk_node_t hover, nk_node_t active)
{
    if (hover == g_hover && active == g_active)
    {
        return false;
    }
    g_hover = hover;
    g_active = active;
    restyle();
    return true;
}

/* Innermost scroll container at or above n whose content overflows, or NONE. */
static nk_node_t scroller_of(nk_node_t n)
{
    for (; n != NK_NODE_NONE && n < g_dom.node_count; n = g_dom.nodes[n].parent)
    {
        const scroll_t *s = scroll_of(n);
        if (s->on && ((s->ax && scroll_max_x(s) > 0.0f) || (s->ay && scroll_max_y(s) > 0.0f)))
        {
            return n;
        }
    }
    return NK_NODE_NONE;
}

static void touch_cancel(void)
{
    g_tp.down = g_tp.armed = g_tp.dragging = false;
    g_tp.node = g_tp.scroller = NK_NODE_NONE;
}

/* Move focus to field n (NK_NODE_NONE: blur), firing change + blur on the old field and focus on the
   new one. JS may move focus again from inside those handlers; the last call wins. */
static void focus_set(nk_node_t n)
{
    if (n != NK_NODE_NONE && !is_field(n))
    {
        return;
    }
    if (n == g_focus)
    {
        return;
    }
    nk_node_t old = g_focus;
    g_focus = n;
    g_edit_drag = false;
    g_blink_ms = scroll_now_ms();
    if (n != NK_NODE_NONE)
    {
        edit_field_t *f = edit_field(n, true);
        if (f)
        {
            f->start_ver = f->ver;
            f->reveal = true;
        }
    }
    nk_style_set_focus(g_focus);
    restyle();
    if (old != NK_NODE_NONE)
    {
        edit_field_t *of = edit_field(old, false);
        if (of && of->ver != of->start_ver)
        {
            of->start_ver = of->ver;
            nk_js_fire(EV_CHANGE, old, NULL, 0, NULL);
        }
        nk_js_fire(EV_BLUR, old, NULL, 0, NULL);
    }
    if (n != NK_NODE_NONE && g_focus == n)
    {
        nk_js_fire(EV_FOCUS, n, NULL, 0, NULL);
    }
}

/* Pointer at page (px,py) over focused field: place the caret / extend the selection. */
static void field_pointer(float px, float py, bool extend)
{
    box_t *b = g_focus == NK_NODE_NONE ? NULL : box_of_node(g_focus);
    edit_field_t *f = b ? edit_field(g_focus, true) : NULL;
    if (!f)
    {
        return;
    }
    edit_view_t v;
    float cx, cy, bx, by;
    field_view(b, &v, &cx, &cy);
    box_page_pos(b, &bx, &by);
    edit_click(f, &v, px - bx - cx, py - by - cy, extend);
    g_blink_ms = scroll_now_ms();
}

/* Value changed by the user: fire `input`, then apply any DOM changes the handlers made. */
static void field_changed(nk_node_t n)
{
    g_blink_ms = scroll_now_ms();
    nk_js_fire(EV_INPUT, n, NULL, 0, NULL);
    nk_layout_refresh();
}

/* The element the pointer's events go to: the one that captured it, else the one under it. */
static nk_node_t pointer_target(float x, float y)
{
    nk_node_t n = nk_layout_captured();
    return n != NK_NODE_NONE ? n : element_at(x, y);
}

void nk_layout_capture(nk_node_t n) { g_capture = g_pointer_down ? n : NK_NODE_NONE; }

nk_node_t nk_layout_captured(void)
{
    /* Removed from the page: let go. */
    nk_node_t n = g_capture;
    while (n != NK_NODE_NONE && n != 0) { n = n < g_dom.node_count && g_dom.nodes[n].tag != NK_TAG_FREE ? g_dom.nodes[n].parent : NK_NODE_NONE; }
    if (n == NK_NODE_NONE) { g_capture = NK_NODE_NONE; }
    return g_capture;
}

static bool touch_none(nk_node_t n)
{
    for (; n != NK_NODE_NONE && n < g_dom.node_count; n = g_dom.nodes[n].parent)
    {
        if (g_style[n].v[NK_PROP_TOUCH_ACTION].unit == NK_UNIT_KEYWORD) { return true; }
    }
    return false;
}

bool nk_touch_action_none_at(float x, float y) { return touch_none(element_at(x, y)); }

bool nk_pointer_move(float x, float y)
{
    if (g_edit_drag && g_focus != NK_NODE_NONE)
    {
        field_pointer(x, y, true);
        return true;
    }
    if (g_touch && g_tp.down && g_tp.scroller != NK_NODE_NONE && nk_layout_captured() == NK_NODE_NONE)
    {
        if (g_tp.dragging)
        {
            return scroll_drag_move(x, y);
        }
        float dx = x - g_tp.x, dy = y - g_tp.y;
        if (dx * dx + dy * dy <= TOUCH_SLOP * TOUCH_SLOP)
        {
            return false;
        }
        /* Past the slop: it is a scroll. Cancel the press (no :active, no click). */
        g_tp.dragging = true;
        bool changed = set_state(NK_NODE_NONE, NK_NODE_NONE);
        scroll_drag_begin(g_tp.scroller, g_tp.x, g_tp.y);
        return scroll_drag_move(x, y) | changed;
    }
    nk_node_t n = pointer_target(x, y);
    bool changed = !g_finger && set_state(n, g_active);
    return nk_js_pointer_move(n, x, y) | changed;
}

bool nk_pointer_down(float x, float y)
{
    nk_node_t n = element_at(x, y);
    g_pointer_down = true;
    g_capture = NK_NODE_NONE;
    if (g_touch)
    {
        /* Touching stops momentum; :active waits until the touch rests (nk_tick). */
        scroll_stop();
        touch_cancel();
        g_tp.down = true;
        g_tp.x = x;
        g_tp.y = y;
        g_tp.ms = scroll_now_ms();
        g_tp.node = n;
        g_tp.scroller = touch_none(n) ? NK_NODE_NONE : scroller_of(n);
        bool changed = set_state(n, NK_NODE_NONE);
        return nk_js_pointer_down(n, x, y) | changed;
    }
    bool changed = false;
    if (g_finger)
    {
        g_press = n;
        g_press_ms = scroll_now_ms();
        changed = true;     /* a frame, so that nk_tick runs and counts the time */
    }
    else
    {
        changed = set_state(n, n);
    }
    changed |= nk_js_pointer_down(n, x, y);
    /* Mouse: a press focuses (or blurs) right away and places the caret; dragging selects. With a
       native editor (iOS) focus waits for the tap to end, so a pan that becomes a scroll doesn't. */
    if (g_native_edit)
    {
        return changed;
    }
    nk_node_t prev = g_focus;
    focus_set(is_field(n) ? n : NK_NODE_NONE);
    if (g_focus != NK_NODE_NONE && g_focus == n)
    {
        field_pointer(x, y, false);
        g_edit_drag = true;
    }
    return changed | (prev != g_focus) | (g_focus != NK_NODE_NONE);
}

bool nk_pointer_up(float x, float y)
{
    if (g_touch && g_tp.down)
    {
        bool dragged = g_tp.dragging;
        nk_node_t pressed = g_tp.node;
        touch_cancel();
        if (dragged)
        {
            scroll_drag_end();
            return true;
        }
        /* A tap released before :active showed still clicks. A tap (not a scroll) focuses. */
        g_active = pressed;
        focus_set(is_field(pressed) ? pressed : NK_NODE_NONE);
        if (g_focus != NK_NODE_NONE && g_focus == pressed)
        {
            field_pointer(x, y, false);
        }
    }
    g_edit_drag = false;
    if (g_press != NK_NODE_NONE)
    {
        g_active = g_press;     /* released before :active showed: still a click */
        g_press = NK_NODE_NONE;
    }
    nk_node_t down = action_node(g_active);
    nk_node_t up = action_node(element_at(x, y));
    nk_node_t pressed = g_active, at = pointer_target(x, y);
    g_pointer_down = false;
    g_capture = NK_NODE_NONE;
    if (g_native_edit && !g_touch && pressed != NK_NODE_NONE && pressed == at)
    {
        focus_set(is_field(at) ? at : NK_NODE_NONE);
        if (g_focus != NK_NODE_NONE && g_focus == at)
        {
            /* The native editor starts with this caret, as a browser's does (not at the end). */
            field_pointer(x, y, false);
        }
    }
    bool changed = set_state(at, NK_NODE_NONE);
    if (down != NK_NODE_NONE && down == up && g_action_fn)
    {
        g_action_fn(nk_dom_attr(&g_dom, down, "data-action"), g_action_user);
    }
    return nk_js_pointer_up(pressed, at, x, y) | changed;
}

bool nk_pointer_cancel(void)
{
    const nk_node_t n = nk_layout_captured() != NK_NODE_NONE ? g_capture : g_press != NK_NODE_NONE ? g_press : g_active;
    const bool down = g_pointer_down;
    g_pointer_down = false;
    g_capture = NK_NODE_NONE;
    const bool changed = nk_pointer_leave();
    return (down && nk_js_pointer_cancel(n)) | changed;
}

static nk_node_t g_finger_on[NK_FINGERS + 1];       /* what each finger after the first came down on */

static nk_node_t finger_target(int id)
{
    const nk_node_t n = id > 1 && id <= NK_FINGERS ? g_finger_on[id] : NK_NODE_NONE;
    return n != NK_NODE_NONE && n < g_dom.node_count && g_dom.nodes[n].tag != NK_TAG_FREE ? n : NK_NODE_NONE;
}

bool nk_finger_down(int id, float x, float y)
{
    if (id < 2 || id > NK_FINGERS) { return false; }
    g_finger_on[id] = element_at(x, y);
    return nk_js_finger(EV_POINTERDOWN, g_finger_on[id], id, x, y);
}

bool nk_finger_move(int id, float x, float y) { return nk_js_finger(EV_POINTERMOVE, finger_target(id), id, x, y); }

bool nk_finger_up(int id, float x, float y, bool cancelled)
{
    return nk_js_finger(cancelled ? EV_POINTERCANCEL : EV_POINTERUP, finger_target(id), id, x, y);
}

bool nk_pointer_leave(void)
{
    if (nk_layout_captured() != NK_NODE_NONE) { return false; }     /* it comes back, or is let go outside */
    if (g_tp.dragging)
    {
        scroll_drag_end();
    }
    touch_cancel();
    g_press = NK_NODE_NONE;
    return set_state(NK_NODE_NONE, NK_NODE_NONE);
}

bool nk_wheel(float x, float y, float dx, float dy)
{
    scroll_stop();
    /* Innermost container that can still move that way; at an edge the wheel chains outward. */
    for (nk_node_t n = element_at(x, y); n != NK_NODE_NONE && n < g_dom.node_count; n = g_dom.nodes[n].parent)
    {
        if (is_field(n))
        {
            box_t *fb = box_of_node(n);
            edit_field_t *f = fb ? edit_field(n, true) : NULL;
            edit_view_t v;
            float cx, cy;
            if (f)
            {
                field_view(fb, &v, &cx, &cy);
                f->reveal = false;
                if (edit_scroll(f, &v, dy))
                {
                    return true;
                }
            }
            continue;
        }
        const scroll_t *s = scroll_of(n);
        if (s->on && scroll_set(n, s->x + (s->ax ? dx : 0.0f), s->y + (s->ay ? dy : 0.0f)))
        {
            return true;
        }
    }
    return false;
}

void nk_set_touch_input(bool on)
{
    g_touch = on;
    touch_cancel();
}

void nk_set_finger_input(bool on)
{
    g_finger = on;
    g_press = NK_NODE_NONE;
}

bool nk_tick(double t)
{
    bool anim = scroll_tick(t);
    double ms = t * 1000.0, dt = g_tick_ms < 0.0 ? 0.0 : ms - g_tick_ms;
    g_tick_ms = ms;
    g_anim_now += dt < 0.0 ? 0.0 : dt > ANIM_MAX_STEP_MS ? ANIM_MAX_STEP_MS : dt;
    g_ticked = true;
    anim |= anim_step();
    if (g_press != NK_NODE_NONE)
    {
        if (scroll_now_ms() - g_press_ms >= TOUCH_ARM_MS)
        {
            nk_node_t n = g_press;
            g_press = NK_NODE_NONE;
            set_state(n, n);
        }
        anim = true;
    }
    if (g_touch && g_tp.down && !g_tp.armed && !g_tp.dragging)
    {
        if (scroll_now_ms() - g_tp.ms >= TOUCH_ARM_MS)
        {
            g_tp.armed = true;
            set_state(g_tp.node, g_tp.node);
        }
        anim = true;    /* redraw this frame (armed) or keep waiting */
    }
    return anim;
}

int nk_scrollable_at(float x, float y)
{
    nk_node_t n = scroller_of(element_at(x, y));
    return n == NK_NODE_NONE ? -1 : (int)n;
}

int nk_scrollable_axis_at(float x, float y, bool horizontal)
{
    nk_node_t idle = NK_NODE_NONE;
    for (nk_node_t n = element_at(x, y); n != NK_NODE_NONE && n < g_dom.node_count; n = g_dom.nodes[n].parent)
    {
        const scroll_t *s = scroll_of(n);
        if (!s->on)
        {
            continue;
        }
        if (horizontal ? s->ax && scroll_max_x(s) > 0.0f : s->ay && scroll_max_y(s) > 0.0f)
        {
            return (int)n;
        }
        /* A horizontal strip computes to auto vertically too: not what a vertical pan is for. */
        if (!horizontal && idle == NK_NODE_NONE && s->ay && scroll_max_x(s) <= 0.0f && !is_field(n))
        {
            idle = n;
        }
    }
    return idle == NK_NODE_NONE ? -1 : (int)idle;
}

void nk_scroll_hold(int h)
{
    scroll_hold(h < 0 ? NK_NODE_NONE : (nk_node_t)h);
}

bool nk_scroll_info(int h, nk_rect_t *viewport, float *content_w, float *content_h, float *off_x, float *off_y)
{
    const scroll_t *s = h >= 0 ? scroll_of((nk_node_t)h) : NULL;
    box_t *b = s && s->on ? box_of_node((nk_node_t)h) : NULL;
    if (!b)
    {
        return false;
    }
    float x, y;
    box_page_pos(b, &x, &y);
    if (viewport)
    {
        viewport->x = x + YGNodeLayoutGetBorder(b->y, YGEdgeLeft);
        viewport->y = y + YGNodeLayoutGetBorder(b->y, YGEdgeTop);
        viewport->w = s->vw;
        viewport->h = s->vh;
    }
    if (content_w) { *content_w = s->cw; }
    if (content_h) { *content_h = s->ch; }
    if (off_x) { *off_x = s->x; }
    if (off_y) { *off_y = s->y; }
    return true;
}

bool nk_scroll_set(int h, float off_x, float off_y)
{
    return h >= 0 && scroll_set_raw((nk_node_t)h, off_x, off_y);
}

nk_dom_t *nk_layout_dom(void)
{
    return &g_dom;
}

void nk_layout_gc(bool full)
{
    static uint8_t keep[NK_DOM_MAX_NODES];
    memset(keep, 0, sizeof keep);
    nk_js_gc_roots(keep, full);
    nk_node_t held[6] = { g_hover, g_active, g_tp.node, g_tp.scroller, g_focus, g_press };
    for (int i = 0; i < 6; i++)
    {
        if (held[i] < NK_DOM_MAX_NODES) { keep[held[i]] = 1; }
    }
    if (nk_dom_gc(&g_dom, keep))
    {
        for (nk_node_t n = 0; n < g_dom.node_count; n++)
        {
            if (g_dom.nodes[n].tag == NK_TAG_FREE) { scroll_reset(n); edit_forget(n); }
        }
    }
}

bool nk_layout_refresh(void)
{
    if (!nk_js_take_dirty())
    {
        return false;
    }
    /* Reclaim detached nodes once the document is half full (nodes, attributes or strings). */
    uint32_t live = g_dom.node_count - g_dom.free_count;
    if (nk_js_gc_wanted() && (live > NK_DOM_MAX_NODES / 2 || g_dom.attr_count > NK_DOM_MAX_ATTRS / 2 ||
                              g_dom.pool_used > NK_DOM_POOL_SIZE / 2))
    {
        nk_layout_gc(true);
    }
    restyle();
    return true;
}

void nk_set_action_handler(nk_action_fn fn, void *user)
{
    g_action_fn = fn;
    g_action_user = user;
}

nk_region_t nk_region_at(float x, float y)
{
    nk_node_t n = element_at(x, y);
    nk_node_t an = action_node(n);
    if (an != NK_NODE_NONE && !strcmp(nk_dom_attr(&g_dom, an, "data-action"), "window-maximize"))
    {
        return NK_REGION_MAXIMIZE;
    }
    if (n != NK_NODE_NONE)
    {
        const nk_css_value_t *r = &g_style[n].v[NK_PROP_APP_REGION];
        if (r->unit == NK_UNIT_KEYWORD && r->kw == NK_KW_DRAG)
        {
            return NK_REGION_DRAG;
        }
    }
    return NK_REGION_CLIENT;
}

static box_t *box_of_node(nk_node_t n)
{
    for (uint32_t i = 0; i < g_nbox; i++)
    {
        if (!g_box[i].is_text && g_box[i].owner == n)
        {
            return &g_box[i];
        }
    }
    return NULL;
}

/* Border-box origin of a box in page units, including ancestors' scroll offsets. */
static void box_page_pos(const box_t *b, float *ox, float *oy)
{
    float x = 0, y = 0;
    for (YGNodeRef q = b->y; q; q = YGNodeGetParent(q))
    {
        x += YGNodeLayoutGetLeft(q);
        y += YGNodeLayoutGetTop(q);
        float sdx, sdy;
        box_shift(YGNodeGetContext(q), q, &sdx, &sdy);
        x += sdx;
        y += sdy;
        YGNodeRef p = YGNodeGetParent(q);
        const box_t *pb = p ? YGNodeGetContext(p) : NULL;
        if (pb && pb->scroll)
        {
            x -= scroll_of(pb->owner)->x;
            y -= scroll_of(pb->owner)->y;
        }
    }
    *ox = x;
    *oy = y;
}

static nk_node_t canvas_by_id(const char *id)
{
    for (nk_node_t n = 0; n < g_dom.node_count; n++)
    {
        if (g_dom.nodes[n].tag == NK_TAG_CANVAS && !strcmp(nk_dom_attr(&g_dom, n, "id"), id))
        {
            return n;
        }
    }
    return NK_NODE_NONE;
}

bool nk_canvas_rect(const char *id, nk_rect_t *out)
{
    nk_node_t n = canvas_by_id(id);
    box_t *b = n == NK_NODE_NONE ? NULL : box_of_node(n);
    if (!b)
    {
        return false;
    }
    float x, y;
    box_page_pos(b, &x, &y);
    float bl = YGNodeLayoutGetBorder(b->y, YGEdgeLeft), bt = YGNodeLayoutGetBorder(b->y, YGEdgeTop);
    out->x = x + bl;
    out->y = y + bt;
    out->w = YGNodeLayoutGetWidth(b->y) - bl - YGNodeLayoutGetBorder(b->y, YGEdgeRight);
    out->h = YGNodeLayoutGetHeight(b->y) - bt - YGNodeLayoutGetBorder(b->y, YGEdgeBottom);
    return true;
}

static nk_rect_t rect_intersect(nk_rect_t a, nk_rect_t b)
{
    float x0 = fmaxf(a.x, b.x), y0 = fmaxf(a.y, b.y);
    float x1 = fminf(a.x + a.w, b.x + b.w), y1 = fminf(a.y + a.h, b.y + b.h);
    return (nk_rect_t){ x0, y0, fmaxf(x1 - x0, 0.0f), fmaxf(y1 - y0, 0.0f) };
}

bool nk_layout_node_rect(nk_node_t n, nk_rect_t *out)
{
    const box_t *b = g_laid_out ? box_of_node(n) : NULL;
    if (!b) { return false; }
    box_page_pos(b, &out->x, &out->y);
    out->w = YGNodeLayoutGetWidth(b->y);
    out->h = YGNodeLayoutGetHeight(b->y);
    return true;
}

bool nk_element_rect(const char *id, nk_element_rect_t *out)
{
    memset(out, 0, sizeof *out);
    if (!id || !id[0] || !g_laid_out)
    {
        return false;
    }
    /* The first element with this id that is rendered: a removed element kept alive by JS can
       share the id, but has no box. */
    box_t *b = NULL;
    for (nk_node_t n = 0; n < g_dom.node_count && !b; n++)
    {
        if (g_dom.nodes[n].tag == NK_TAG_FREE || g_dom.nodes[n].tag == NK_TAG_TEXT)
        {
            continue;
        }
        const char *nid = nk_dom_attr(&g_dom, n, "id");
        if (nid && !strcmp(nid, id))
        {
            b = box_of_node(n);
        }
    }
    if (!b)
    {
        return false;
    }
    float x, y;
    box_page_pos(b, &x, &y);
    float w = YGNodeLayoutGetWidth(b->y), h = YGNodeLayoutGetHeight(b->y);
    out->box = (nk_rect_t){ x, y, w, h };
    /* Clipped like nk_paint clips: by every ancestor whose overflow isn't visible (its border
       box), and by the viewport. */
    nk_rect_t clip = rect_intersect(out->box, (nk_rect_t){ 0.0f, 0.0f, g_vw, g_vh });
    for (YGNodeRef q = YGNodeGetParent(b->y); q; q = YGNodeGetParent(q))
    {
        if (YGNodeStyleGetOverflow(q) == YGOverflowVisible)
        {
            continue;
        }
        float qx, qy;
        box_page_pos(YGNodeGetContext(q), &qx, &qy);
        clip = rect_intersect(clip, (nk_rect_t){ qx, qy, YGNodeLayoutGetWidth(q), YGNodeLayoutGetHeight(q) });
    }
    out->clip = clip;
    const nk_css_value_t *rad = &g_style[b->owner].v[NK_PROP_BORDER_RADIUS];
    float r = (rad->unit == NK_UNIT_PX || rad->unit == NK_UNIT_REM || rad->unit == NK_UNIT_EM) ? to_px(rad, font_px(b->owner)) : 0.0f;
    out->radius = fminf(r, fminf(w, h) * 0.5f);
    return true;
}

const char *nk_canvas_at(float x, float y)
{
    nk_node_t n = element_at(x, y);
    const char *id = n != NK_NODE_NONE && g_dom.nodes[n].tag == NK_TAG_CANVAS ? nk_dom_attr(&g_dom, n, "id") : NULL;
    return id && id[0] ? id : NULL;
}

void nk_canvas_set_image(const char *id, int image)
{
    nk_node_t n = canvas_by_id(id);
    if (n == NK_NODE_NONE)
    {
        return;
    }
    for (int i = 0; i < g_ncanvas; i++)
    {
        if (g_canvas[i].node == n)
        {
            g_canvas[i].image = image;
            return;
        }
    }
    if (g_ncanvas < 8)
    {
        g_canvas[g_ncanvas].node = n;
        g_canvas[g_ncanvas++].image = image;
    }
}

void nk_set_resources(const nk_resource_t *table, size_t count)
{
    g_res = table;
    g_res_count = count;
}

/* On-disk overlay (nk_resources_set_dir). Each distinct relative path owns one heap buffer that
   lives for the process; a lookup re-reads the file into it, so edits are picked up and memory
   stays bounded. The pointer stays valid until the next lookup of the same path. */
typedef struct
{
    char *name;
    unsigned char *data;
} disk_res_t;

static char *g_res_dir;
static disk_res_t *g_disk;
static size_t g_ndisk;

void nk_resources_set_dir(const char *dir)
{
    char *copy = NULL;
    if (dir && dir[0])
    {
        size_t n = strlen(dir);
        while (n > 1 && (dir[n - 1] == '/' || dir[n - 1] == '\\')) { n--; }
        copy = (char *)malloc(n + 1);
        if (copy)
        {
            memcpy(copy, dir, n);
            copy[n] = 0;
        }
    }
    free(g_res_dir);
    g_res_dir = copy;
}

const char *nk_resources_dir(void)
{
    return g_res_dir;
}

/* Relative, no ".." segment, no drive letter or backslash tricks. */
static bool res_path_safe(const char *p)
{
    if (!p[0] || p[0] == '/' || p[0] == '\\' || strchr(p, ':') || strchr(p, '\\')) { return false; }
    for (const char *s = p; *s;)
    {
        const char *e = strchr(s, '/');
        size_t len = e ? (size_t)(e - s) : strlen(s);
        if (len == 2 && s[0] == '.' && s[1] == '.') { return false; }
        s += len + (e ? 1 : 0);
    }
    return true;
}

static const unsigned char *disk_resource(const char *name, size_t *size)
{
#ifdef __EMSCRIPTEN__
    (void)name; (void)size;
    return NULL;
#else
    if (!g_res_dir || !res_path_safe(name)) { return NULL; }
    size_t dl = strlen(g_res_dir), nl = strlen(name);
    char *full = (char *)malloc(dl + nl + 2);
    if (!full) { return NULL; }
    memcpy(full, g_res_dir, dl);
    full[dl] = '/';
    memcpy(full + dl + 1, name, nl + 1);
    FILE *f = fopen(full, "rb");
    free(full);
    if (!f) { return NULL; }
    unsigned char *buf = NULL;
    long len = -1;
    if (fseek(f, 0, SEEK_END) == 0 && (len = ftell(f)) >= 0 && fseek(f, 0, SEEK_SET) == 0)
    {
        buf = (unsigned char *)malloc((size_t)len + 1);
        if (buf && fread(buf, 1, (size_t)len, f) != (size_t)len) { free(buf); buf = NULL; }
    }
    fclose(f);
    if (!buf) { return NULL; }
    buf[len] = 0;       /* NUL-terminated like the embedded copies */
    for (size_t i = 0; i < g_ndisk; i++)
    {
        if (!strcmp(g_disk[i].name, name))
        {
            free(g_disk[i].data);
            g_disk[i].data = buf;
            *size = (size_t)len;
            return buf;
        }
    }
    disk_res_t *grown = (disk_res_t *)realloc(g_disk, (g_ndisk + 1) * sizeof *g_disk);
    char *key = (char *)malloc(nl + 1);
    if (!grown || !key)
    {
        if (grown) { g_disk = grown; }
        free(key);
        free(buf);
        return NULL;
    }
    memcpy(key, name, nl + 1);
    g_disk = grown;
    g_disk[g_ndisk].name = key;
    g_disk[g_ndisk++].data = buf;
    *size = (size_t)len;
    return buf;
#endif
}

const unsigned char *nk_resource(const char *name, size_t *size)
{
    while (name[0] == '.' && name[1] == '/') { name += 2; }
    while (name[0] == '/') { name++; }
    const unsigned char *disk = disk_resource(name, size);
    if (disk) { return disk; }
    for (size_t i = 0; i < g_res_count; i++)
    {
        if (!strcmp(g_res[i].name, name))
        {
            *size = g_res[i].size;
            return g_res[i].data;
        }
    }
    return NULL;
}

bool nk_load_resource(const char *name)
{
    size_t n;
    const unsigned char *html = nk_resource(name, &n);
    return html && nk_load_html((const char *)html, n);
}

void nk_layout(float width, float height)
{
    /* Hosts call this every frame: unchanged size and tree means nothing to do (scrolling only
       moves offsets, and a native scroll view's overscroll must not be clamped here). */
    if (!g_root || (g_laid_out && width == g_vw && height == g_vh))
    {
        return;
    }
    g_vw = width;
    g_vh = height;
    nk_style_set_viewport(width);
    if (nk_style_media_state(&g_sheet) != g_media_state)
    {
        restyle();      /* a breakpoint was crossed: re-resolve, rebuild and lay out */
        return;
    }
    calc_layout();
}

void nk_paint(void)
{
    double wall = scroll_now_ms();
    if (!g_ticked)      /* a host without nk_tick (headless shots): real time */
    {
        g_anim_now += g_wall_ms < 0.0 ? 0.0 : fmax(0.0, wall - g_wall_ms);
        anim_step();
    }
    g_ticked = false;
    g_wall_ms = wall;
    if (g_root)
    {
        paint_box(g_root, 0, 0);
    }
}

/***************************************************************
** MARK: PUBLIC FUNCTIONS (text input)
***************************************************************/

static const char *const g_key_names[NK_KEY_COUNT] = {
    "", "Enter", "Escape", "Backspace", "Delete", "Tab", "ArrowLeft", "ArrowRight", "ArrowUp", "ArrowDown",
    "Home", "End", "PageUp", "PageDown", "a", "c", "v", "x", "z",
};

const char *nk_key_name(nk_key_t key)
{
    return (key > NK_KEY_NONE && key < NK_KEY_COUNT) ? g_key_names[key] : "";
}

nk_key_t nk_key_from_name(const char *name)
{
    static const struct { const char *n; nk_key_t k; } alias[] = {
        { "Left", NK_KEY_LEFT }, { "Right", NK_KEY_RIGHT }, { "Up", NK_KEY_UP }, { "Down", NK_KEY_DOWN },
        { "Esc", NK_KEY_ESCAPE }, { "Return", NK_KEY_ENTER }, { "Del", NK_KEY_DELETE },
    };
    if (!name)
    {
        return NK_KEY_NONE;
    }
    for (int k = 1; k < NK_KEY_COUNT; k++)
    {
        if (name_eqi(name, g_key_names[k])) { return (nk_key_t)k; }
    }
    for (size_t i = 0; i < sizeof alias / sizeof alias[0]; i++)
    {
        if (name_eqi(name, alias[i].n)) { return alias[i].k; }
    }
    return NK_KEY_NONE;
}

/* Box, field and view of the focused field; false if nothing is focused or it is not laid out. */
static bool focused_field(box_t **ob, edit_field_t **of, edit_view_t *v)
{
    box_t *b = g_focus == NK_NODE_NONE ? NULL : box_of_node(g_focus);
    edit_field_t *f = b ? edit_field(g_focus, true) : NULL;
    if (!f)
    {
        return false;
    }
    float cx, cy;
    field_view(b, v, &cx, &cy);
    *ob = b;
    *of = f;
    return true;
}

bool nk_key_down(nk_key_t key, unsigned mods, bool *prevented)
{
    bool prev = false;
    nk_js_fire(EV_KEYDOWN, g_focus != NK_NODE_NONE ? g_focus : 0, nk_key_name(key), mods, &prev);
    bool redraw = nk_layout_refresh();
    if (prevented)
    {
        *prevented = prev;
    }
    box_t *b;
    edit_field_t *f;
    edit_view_t v;
    if (prev || g_native_edit || !focused_field(&b, &f, &v))
    {
        return redraw;      /* a native editor does its own editing */
    }
    bool shift = (mods & NK_MOD_SHIFT) != 0, ctrl = (mods & NK_MOD_CTRL) != 0;
    edit_key_t ek = EDIT_KEY_NONE;
    switch (key)
    {
    case NK_KEY_ENTER: ek = EDIT_KEY_ENTER; break;
    case NK_KEY_BACKSPACE: ek = EDIT_KEY_BACKSPACE; break;
    case NK_KEY_DELETE: ek = EDIT_KEY_DELETE; break;
    case NK_KEY_LEFT: ek = EDIT_KEY_LEFT; break;
    case NK_KEY_RIGHT: ek = EDIT_KEY_RIGHT; break;
    case NK_KEY_UP: ek = EDIT_KEY_UP; break;
    case NK_KEY_DOWN: ek = EDIT_KEY_DOWN; break;
    case NK_KEY_HOME: ek = EDIT_KEY_HOME; break;
    case NK_KEY_END: ek = EDIT_KEY_END; break;
    case NK_KEY_PAGE_UP: ek = EDIT_KEY_PAGE_UP; break;
    case NK_KEY_PAGE_DOWN: ek = EDIT_KEY_PAGE_DOWN; break;
    case NK_KEY_A: ek = ctrl ? EDIT_KEY_SELECT_ALL : EDIT_KEY_NONE; break;
    default: break;
    }
    int r = edit_key(f, &v, ek, shift, ctrl);
    if (r)
    {
        g_blink_ms = scroll_now_ms();
    }
    if (r == 2)
    {
        field_changed(g_focus);
    }
    return redraw || r != 0;
}

bool nk_text_input(const char *utf8)
{
    box_t *b;
    edit_field_t *f;
    edit_view_t v;
    if (!utf8 || !focused_field(&b, &f, &v))
    {
        return false;
    }
    if (!edit_insert(f, utf8, strlen(utf8)))
    {
        return false;
    }
    field_changed(g_focus);
    return true;
}

const char *nk_selection_text(size_t *len)
{
    edit_field_t *f = g_focus == NK_NODE_NONE ? NULL : edit_field(g_focus, true);
    uint32_t n = 0;
    const char *s = f && !f->password ? edit_selection(f, &n) : NULL;
    if (len) { *len = n; }
    return n ? s : NULL;
}

bool nk_focus_info(nk_focus_info_t *out)
{
    memset(out, 0, sizeof *out);
    box_t *b;
    edit_field_t *f;
    edit_view_t v;
    if (!focused_field(&b, &f, &v))
    {
        return false;
    }
    float cx, cy, bx, by;
    field_view(b, &v, &cx, &cy);
    box_page_pos(b, &bx, &by);
    out->kind = f->multiline ? NK_FIELD_TEXTAREA : (f->password ? NK_FIELD_PASSWORD : NK_FIELD_TEXT);
    out->content = (nk_rect_t){ bx + cx, by + cy, v.w, v.h };
    out->font_size = v.size;
    out->line_height = v.lh;
    out->color = text_rgba(g_focus);
    out->value = f->buf ? f->buf : "";
    out->len = f->len;
    out->version = f->ver;
    out->placeholder = nk_dom_attr(&g_dom, g_focus, "placeholder");
    out->font_file = font_file_of(v.font);
    out->letter_spacing = v.spacing;
    nvgFontFaceId(g_vg, v.font);
    nvgFontSize(g_vg, v.size);
    float asc, desc, lineh;
    nvgTextMetrics(g_vg, &asc, &desc, &lineh);
    /* Same placement as edit_paint: an input centres its line, a textarea starts at the top. */
    float top = f->multiline ? 0.0f : (v.h - v.lh) * 0.5f;
    out->baseline = top + (v.lh - lineh) * 0.5f + asc;
    out->pad_l = v.pl; out->pad_t = v.pt; out->pad_r = v.pr; out->pad_b = v.pb;
    out->scroll_x = f->sx;
    out->scroll_y = f->sy;
    out->caret = f->caret;
    out->anchor = f->anchor;
    return true;
}

bool nk_focus_set_value(const char *utf8)
{
    edit_field_t *f = g_focus == NK_NODE_NONE ? NULL : edit_field(g_focus, true);
    if (!f || !utf8)
    {
        return false;
    }
    size_t len = strlen(utf8);
    if (len == f->len && f->buf && !memcmp(f->buf, utf8, len))
    {
        return false;
    }
    float sy = f->sy;
    bool was_empty = f->len == 0;
    edit_set_value(f, utf8, len);
    f->sy = sy;
    g_blink_ms = scroll_now_ms();
    nk_js_fire(EV_INPUT, g_focus, NULL, 0, NULL);
    bool restyled = nk_layout_refresh();
    /* A native editor draws the text itself: redraw only if the page changed or the placeholder
       (drawn by nanokit) appeared or went, not a full frame per keystroke. */
    return !g_native_edit || restyled || was_empty != (len == 0);
}

bool nk_blur(void)
{
    if (g_focus == NK_NODE_NONE)
    {
        return false;
    }
    focus_set(NK_NODE_NONE);
    nk_layout_refresh();
    return true;
}

void nk_set_native_text_editing(bool on)
{
    g_native_edit = on;
}

int nk_wake_ms(void)
{
    if (g_focus == NK_NODE_NONE || g_native_edit)
    {
        return -1;
    }
    double phase = fmod(scroll_now_ms() - g_blink_ms, BLINK_MS);
    return (int)(BLINK_MS - phase) + 1;
}

const char *nk_layout_value(nk_node_t n, size_t *len)
{
    edit_field_t *f = is_field(n) ? edit_field(n, true) : NULL;
    if (!f)
    {
        return NULL;
    }
    *len = f->len;
    return f->buf ? f->buf : "";
}

void nk_layout_set_value(nk_node_t n, const char *s, size_t len)
{
    edit_field_t *f = is_field(n) ? edit_field(n, true) : NULL;
    if (f)
    {
        edit_set_value(f, s, len);
        f->start_ver = f->ver;      /* a script write is not a user change: no change event for it */
    }
}

void nk_layout_focus(nk_node_t n)
{
    focus_set(n);
}

nk_node_t nk_layout_focused(void)
{
    return g_focus;
}
