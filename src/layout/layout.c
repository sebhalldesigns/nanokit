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
#include <canvas/canvas2d.h>

#include <yoga/Yoga.h>

#include <math.h>
#include <stdio.h>
#include <string.h>

/***************************************************************
** MARK: CONSTANTS & MACROS
***************************************************************/

#define MAX_BOXES    (NK_DOM_MAX_NODES * 2)
#define TEXT_POOL    (64 * 1024)
#define MAX_ROWS     256
#define ROOT_FONT_PX 16.0f

/***************************************************************
** MARK: TYPEDEFS
***************************************************************/

typedef struct
{
    YGNodeRef y;
    nk_node_t owner;     /* element whose style applies */
    bool is_text;
    uint32_t text_off, text_len;
} box_t;

/***************************************************************
** MARK: STATIC VARIABLES
***************************************************************/

static nk_action_fn g_action_fn;
static void *g_action_user;
static nk_node_t g_hover = NK_NODE_NONE, g_active = NK_NODE_NONE;
static float g_vw, g_vh;
static const nk_resource_t *g_res;
static size_t g_res_count;
static NVGcontext *g_vg;
static int g_font_regular = -1, g_font_bold = -1;

static struct { nk_node_t node; int image; } g_canvas[8];
static int g_ncanvas;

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
    /* kind 0 margin, 1 padding, 2 border */
    switch (v->unit)
    {
    case NK_UNIT_PX: case NK_UNIT_REM: case NK_UNIT_EM:
    {
        float px = to_px(v, em);
        if (kind == 0) { YGNodeStyleSetMargin(n, e, px); }
        else if (kind == 1) { YGNodeStyleSetPadding(n, e, px); }
        else { YGNodeStyleSetBorder(n, e, px); }
        break;
    }
    case NK_UNIT_PERCENT:
        if (kind == 0) { YGNodeStyleSetMarginPercent(n, e, v->num); }
        else if (kind == 1) { YGNodeStyleSetPaddingPercent(n, e, v->num); }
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
    }
    if (v[NK_PROP_OVERFLOW].unit == NK_UNIT_KEYWORD && v[NK_PROP_OVERFLOW].kw == NK_KW_HIDDEN)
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

static void set_font(nk_node_t el)
{
    const nk_css_value_t *w = &g_style[el].v[NK_PROP_FONT_WEIGHT];
    bool bold = (w->unit == NK_UNIT_KEYWORD && w->kw == NK_KW_BOLD) || (w->unit == NK_UNIT_NUMBER && w->num >= 600.0f);
    nvgFontFaceId(g_vg, (bold && g_font_bold >= 0) ? g_font_bold : g_font_regular);
    nvgFontSize(g_vg, font_px(el));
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
    int n = nvgTextBreakLines(g_vg, t, t + b->text_len, avail, rows, MAX_ROWS);
    float maxw = 0;
    for (int i = 0; i < n; i++)
    {
        if (rows[i].width > maxw) { maxw = rows[i].width; }
    }
    out.width = (wm == YGMeasureModeExactly) ? width : ceilf(maxw);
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

static YGNodeRef build_element(nk_node_t el)
{
    const nk_css_value_t *disp = &g_style[el].v[NK_PROP_DISPLAY];
    if (g_dom.nodes[el].tag == NK_TAG_STYLE || g_dom.nodes[el].tag == NK_TAG_LINK ||
        g_dom.nodes[el].tag == NK_TAG_SCRIPT ||
        (disp->unit == NK_UNIT_KEYWORD && disp->kw == NK_KW_DISPLAY_NONE))
    {
        return NULL;
    }
    YGNodeRef y = YGNodeNewWithConfig(g_config);
    if (!new_box(y, el))
    {
        YGNodeFree(y);
        return NULL;
    }
    apply_style(y, el);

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
    return y;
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

static void paint_box(YGNodeRef y, float ox, float oy)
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
        int n = nvgTextBreakLines(g_vg, t, t + b->text_len, w + 0.5f, rows, MAX_ROWS);
        const nk_css_value_t *ta = &s->v[NK_PROP_TEXT_ALIGN];
        nvgFillColor(g_vg, color_of(s->v[NK_PROP_COLOR].unit == NK_UNIT_COLOR ? s->v[NK_PROP_COLOR].rgba : 0x000000FF));
        nvgTextAlign(g_vg, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE);
        for (int i = 0; i < n; i++)
        {
            float tx = x;
            if (ta->unit == NK_UNIT_KEYWORD && ta->kw == NK_KW_TEXT_CENTER) { tx = x + (w - rows[i].width) * 0.5f; }
            else if (ta->unit == NK_UNIT_KEYWORD && ta->kw == NK_KW_RIGHT) { tx = x + (w - rows[i].width); }
            float base = yy + (float)i * lh + (lh - lineh) * 0.5f + asc;
            nvgText(g_vg, tx, base, rows[i].start, rows[i].end);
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
        /* Canvas2D commands recorded by page scripts (see canvas2d.c), drawn over the host image. */
        nk_c2d_paint(g_vg, g_font_regular, b->owner, x + bl, yy + bt, w - bl - br, h - bt - bb);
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

    bool clip = YGNodeStyleGetOverflow(y) == YGOverflowHidden;
    if (clip)
    {
        nvgSave(g_vg);
        nvgIntersectScissor(g_vg, x, yy, w, h);
    }
    for (size_t i = 0; i < YGNodeGetChildCount(y); i++)
    {
        paint_box(YGNodeGetChild(y, i), x, yy);
    }
    if (clip)
    {
        nvgRestore(g_vg);
        if (r > 0.0f)
        {
            /* NanoVG can only clip to rectangles. Paint the area outside the rounded corners with the
               backdrop colour (nearest opaque ancestor background) so children don't poke out, then
               redraw the border over the result. */
            uint32_t back = 0xFFFFFFFF;
            for (nk_node_t a = g_dom.nodes[b->owner].parent; a != NK_NODE_NONE; a = g_dom.nodes[a].parent)
            {
                const nk_css_value_t *ab = &g_style[a].v[NK_PROP_BACKGROUND_COLOR];
                if (ab->unit == NK_UNIT_COLOR && (ab->rgba & 255) == 255) { back = ab->rgba; break; }
            }
            nvgBeginPath(g_vg);
            nvgRect(g_vg, x - 1.0f, yy - 1.0f, w + 2.0f, h + 2.0f);
            nvgRoundedRect(g_vg, x, yy, w, h, r);
            nvgPathWinding(g_vg, NVG_HOLE);
            nvgFillColor(g_vg, color_of(back));
            nvgFill(g_vg);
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
        size_t rn = 0, bn = 0;
        const unsigned char *r = builtin_font("Inter-Regular.ttf", &rn);
        const unsigned char *bd = builtin_font("Inter-Bold.ttf", &bn);
        g_font_regular = r ? nvgCreateFontMem(vg, "nk-regular", (unsigned char *)r, (int)rn, 0) : -1;
        g_font_bold = bd ? nvgCreateFontMem(vg, "nk-bold", (unsigned char *)bd, (int)bn, 0) : -1;
    }
    else
    {
        g_font_regular = nvgCreateFont(vg, "nk-regular", font_regular);
        g_font_bold = font_bold ? nvgCreateFont(vg, "nk-bold", font_bold) : -1;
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
    return g_font_regular >= 0;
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
    nk_c2d_reset();
    nk_js_page_reset();
    g_sheet.rule_count = g_base.rules;
    g_sheet.selector_count = g_base.sels;
    g_sheet.decl_count = g_base.decls;
    g_sheet.pool_used = g_base.pool;
    nk_dom_init(&g_dom);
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
    g_hover = g_active = NK_NODE_NONE;
    /* Scripts run on the finished DOM, before the first style pass, so their edits cost nothing extra. */
    nk_js_run_page_scripts();
    nk_style_resolve(&g_dom, &g_sheet, g_ua_rules, NK_NODE_NONE, NK_NODE_NONE, g_style);
    nk_trace("load: parsed+styled");
    g_root = build_element(0);
    nk_trace("load: yoga tree built");
    return ok && g_root;
}

/* Deepest element under (px,py): later siblings are on top. */
static nk_node_t hit_box(YGNodeRef y, float ox, float oy, float px, float py)
{
    const box_t *b = YGNodeGetContext(y);
    if (YGNodeStyleGetDisplay(y) == YGDisplayNone)
    {
        return NK_NODE_NONE;
    }
    float x = ox + YGNodeLayoutGetLeft(y), yy = oy + YGNodeLayoutGetTop(y);
    float w = YGNodeLayoutGetWidth(y), h = YGNodeLayoutGetHeight(y);
    bool inside = px >= x && py >= yy && px < x + w && py < yy + h;
    if (!inside && YGNodeStyleGetOverflow(y) == YGOverflowHidden)
    {
        return NK_NODE_NONE;
    }
    for (size_t i = YGNodeGetChildCount(y); i > 0; i--)
    {
        nk_node_t r = hit_box(YGNodeGetChild(y, i - 1), x, yy, px, py);
        if (r != NK_NODE_NONE)
        {
            return r;
        }
    }
    return inside ? b->owner : NK_NODE_NONE;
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

/* Styles depend on hover/active state: recompute and rebuild the (small) tree. */
static void restyle(void)
{
    nk_style_resolve(&g_dom, &g_sheet, g_ua_rules, g_hover, g_active, g_style);
    reset_tree();
    g_root = build_element(0);
    if (g_root)
    {
        YGNodeStyleSetWidth(g_root, g_vw);
        YGNodeStyleSetHeight(g_root, g_vh);
        YGNodeCalculateLayout(g_root, g_vw, g_vh, YGDirectionLTR);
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

bool nk_pointer_move(float x, float y)
{
    nk_node_t n = element_at(x, y);
    bool changed = set_state(n, g_active);
    return nk_js_pointer_move(n, x, y) | changed;
}

bool nk_pointer_down_button(float x, float y, int button)
{
    nk_node_t n = element_at(x, y);
    bool changed = set_state(n, n);
    return nk_js_pointer_down(n, x, y, button) | changed;
}

bool nk_pointer_down(float x, float y)
{
    return nk_pointer_down_button(x, y, 0);
}

bool nk_pointer_up_button(float x, float y, int button)
{
    nk_node_t down = action_node(g_active);
    nk_node_t up = action_node(element_at(x, y));
    nk_node_t pressed = g_active, at = element_at(x, y);
    bool changed = set_state(at, NK_NODE_NONE);
    if (button == 0 && down != NK_NODE_NONE && down == up && g_action_fn)
    {
        g_action_fn(nk_dom_attr(&g_dom, down, "data-action"), g_action_user);
    }
    return nk_js_pointer_up(pressed, at, x, y, button) | changed;
}

bool nk_pointer_up(float x, float y)
{
    return nk_pointer_up_button(x, y, 0);
}

bool nk_wheel(float x, float y, float dy)
{
    return nk_js_wheel(element_at(x, y), x, y, dy);
}

bool nk_key(const char *key, bool down)
{
    return nk_js_key(key, down);
}

bool nk_pointer_leave(void)
{
    return set_state(NK_NODE_NONE, NK_NODE_NONE);
}

nk_dom_t *nk_layout_dom(void)
{
    return &g_dom;
}

bool nk_layout_refresh(void)
{
    /* Canvas2D drawing needs a repaint but no restyle. */
    bool canvas = nk_c2d_take_dirty();
    if (!nk_js_take_dirty())
    {
        return canvas;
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

bool nk_node_rect(nk_node_t n, float out[4])
{
    box_t *b = n == NK_NODE_NONE ? NULL : box_of_node(n);
    if (!b)
    {
        return false;
    }
    float x = 0, y = 0;
    for (YGNodeRef q = b->y; q; q = YGNodeGetParent(q))
    {
        x += YGNodeLayoutGetLeft(q);
        y += YGNodeLayoutGetTop(q);
    }
    float bl = YGNodeLayoutGetBorder(b->y, YGEdgeLeft), bt = YGNodeLayoutGetBorder(b->y, YGEdgeTop);
    out[0] = x + bl;
    out[1] = y + bt;
    out[2] = YGNodeLayoutGetWidth(b->y) - bl - YGNodeLayoutGetBorder(b->y, YGEdgeRight);
    out[3] = YGNodeLayoutGetHeight(b->y) - bt - YGNodeLayoutGetBorder(b->y, YGEdgeBottom);
    return true;
}

bool nk_canvas_rect(const char *id, nk_rect_t *out)
{
    float r[4];
    if (!nk_node_rect(canvas_by_id(id), r))
    {
        return false;
    }
    out->x = r[0]; out->y = r[1]; out->w = r[2]; out->h = r[3];
    return true;
}

const char *nk_canvas_at(float x, float y)
{
    for (nk_node_t n = 0; n < g_dom.node_count; n++)
    {
        nk_rect_t r;
        const char *id = g_dom.nodes[n].tag == NK_TAG_CANVAS ? nk_dom_attr(&g_dom, n, "id") : NULL;
        if (id && id[0] && nk_canvas_rect(id, &r) && x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h)
        {
            return id;
        }
    }
    return NULL;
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

const unsigned char *nk_resource(const char *name, size_t *size)
{
    while (name[0] == '.' && name[1] == '/') { name += 2; }
    while (name[0] == '/') { name++; }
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
    if (!g_root)
    {
        return;
    }
    g_vw = width;
    g_vh = height;
    YGNodeStyleSetWidth(g_root, width);
    YGNodeStyleSetHeight(g_root, height);
    YGNodeCalculateLayout(g_root, width, height, YGDirectionLTR);
}

void nk_paint(void)
{
    if (g_root)
    {
        /* Scripts draw canvases and handle resize here, after layout and before the paint. */
        nk_js_frame(g_vw, g_vh);
        nk_c2d_take_dirty();
        paint_box(g_root, 0, 0);
    }
}
