/***************************************************************
**
** Nanokit Source File
**
** File         :  style.c
** Module       :  style
** Author       :  SH
** Created      :  2026-12-06 (YYYY-MM-DD)
** License      :  MIT
** Description  :  Selector matching, cascade and inheritance
**
***************************************************************/

/***************************************************************
** MARK: INCLUDES
***************************************************************/

#include <style/style.h>

#include <stdlib.h>
#include <string.h>

/***************************************************************
** MARK: CONSTANTS & MACROS
***************************************************************/

#define STYLE_ROOT_FONT_PX 16.0f    /* rem base and root font-size */
#define STYLE_INLINE_MAX   64       /* style="" declarations per node */

/* Origin ranks for the cascade sort key: UA loses to any author rule. */
#define STYLE_ORIGIN_UA     0u
#define STYLE_ORIGIN_AUTHOR 1u

/***************************************************************
** MARK: TYPEDEFS
***************************************************************/

typedef struct
{
    const nk_dom_t *dom;
    const nk_sheet_t *sheet;
    nk_node_t hover;
    nk_node_t active;
} style_ctx_t;

/* One rule that matched the node. spec is the highest specificity among
   its matching selectors (a comma list matches with its best selector). */
typedef struct
{
    uint32_t origin;
    uint32_t spec;
    uint32_t order;
    uint32_t rule;
} style_hit_t;

/***************************************************************
** MARK: STATIC VARIABLES
***************************************************************/

static nk_node_t g_focus = NK_NODE_NONE;   /* :focus target (nk_style_set_focus) */
static float g_viewport_w;                 /* @media width (nk_style_set_viewport) */

/* Scratch for one node's matched rules: as many as the sheet has (nk_style_resolve makes room). Shared: the
   call is not reentrant. */
static style_hit_t *STYLE_HITS;
static uint32_t g_hits_cap;
static nk_decl_t STYLE_INLINE[STYLE_INLINE_MAX];

/***************************************************************
** MARK: STATIC FUNCTION DEFS
***************************************************************/

static bool style_inherits(nk_prop_t p)
{
    return p == NK_PROP_COLOR || p == NK_PROP_FONT_SIZE || p == NK_PROP_FONT_WEIGHT || p == NK_PROP_FONT_FAMILY
        || p == NK_PROP_LETTER_SPACING || p == NK_PROP_WHITE_SPACE
        || p == NK_PROP_LINE_HEIGHT || p == NK_PROP_TEXT_ALIGN || p == NK_PROP_APP_REGION
        || p == NK_PROP_POINTER_EVENTS;
}

static nk_node_t style_parent(const nk_dom_t *dom, nk_node_t n)
{
    nk_node_t p;
    if (n == 0 || n >= dom->node_count)
    {
        return NK_NODE_NONE;
    }
    p = dom->nodes[n].parent;
    return p < dom->node_count ? p : NK_NODE_NONE;
}

/* Next node in document order (preorder), or NONE after the last one. */
static nk_node_t style_next(const nk_dom_t *dom, nk_node_t n)
{
    if (dom->nodes[n].first_child != NK_NODE_NONE)
    {
        return dom->nodes[n].first_child;
    }
    while (n != 0 && n != NK_NODE_NONE)
    {
        if (dom->nodes[n].next_sibling != NK_NODE_NONE)
        {
            return dom->nodes[n].next_sibling;
        }
        n = dom->nodes[n].parent;
    }
    return NK_NODE_NONE;
}

/* True when `node` is the pointer node or one of its ancestors, i.e. the
   pointer lies inside `node`. Walks up from the pointer, so it is O(depth). */
static bool style_under_pointer(const nk_dom_t *dom, nk_node_t pointer, nk_node_t node)
{
    nk_node_t n = pointer;
    if (pointer >= dom->node_count)
    {
        return false;
    }
    for (;;)
    {
        if (n == node)
        {
            return true;
        }
        if (n == 0)
        {
            return false;
        }
        n = style_parent(dom, n);
        if (n == NK_NODE_NONE)
        {
            return false;
        }
    }
}

/* Subject-compound checks (tag, id, classes, pseudo-classes). Run before
   any ancestor walk, so most selectors reject in O(1). */
static bool style_compound_match(const style_ctx_t *cx, const nk_compound_t *cp, nk_node_t node)
{
    const nk_dom_t *dom = cx->dom;
    uint32_t i;

    if (cp->tag != -1 && (int)dom->nodes[node].tag != (int)cp->tag)
    {
        return false;
    }
    if (cp->id.len)
    {
        const char *have = nk_dom_attr(dom, node, "id");
        if (!have || strcmp(have, nk_sheet_str(cx->sheet, cp->id)) != 0)
        {
            return false;
        }
    }
    for (i = 0; i < cp->class_count; i++)
    {
        if (!nk_dom_has_class(dom, node, nk_sheet_str(cx->sheet, cp->classes[i])))
        {
            return false;
        }
    }
    if (cp->hover && (cx->hover == NK_NODE_NONE || !style_under_pointer(dom, cx->hover, node)))
    {
        return false;
    }
    if (cp->active && (cx->active == NK_NODE_NONE || !style_under_pointer(dom, cx->active, node)))
    {
        return false;
    }
    if (cp->focus && g_focus != node)
    {
        return false;
    }
    return true;
}

/* Right-to-left match: parts[k] must match `node`, then parts[0..k-1]
   must match its ancestors per the combinator. A descendant combinator
   backtracks over all ancestors, which is exact (`a b c` with `a` far up). */
static bool style_part_match(const style_ctx_t *cx, const nk_selector_t *sel, uint32_t k, nk_node_t node)
{
    const nk_compound_t *cp = &sel->parts[k];
    nk_node_t a;

    if (!style_compound_match(cx, cp, node))
    {
        return false;
    }
    if (k == 0)
    {
        return true;
    }
    if (cp->comb == NK_COMB_CHILD)
    {
        a = style_parent(cx->dom, node);
        return a != NK_NODE_NONE && style_part_match(cx, sel, k - 1, a);
    }
    for (a = style_parent(cx->dom, node); a != NK_NODE_NONE; a = style_parent(cx->dom, a))
    {
        if (style_part_match(cx, sel, k - 1, a))
        {
            return true;
        }
    }
    return false;
}

static bool style_hit_less(const style_hit_t *a, const style_hit_t *b)
{
    if (a->origin != b->origin)
    {
        return a->origin < b->origin;
    }
    if (a->spec != b->spec)
    {
        return a->spec < b->spec;
    }
    return a->order < b->order;
}

/* Insertion sort: a node matches only a handful of rules, and the sort
   is stable, so equal keys keep their list order. */
static void style_hit_sort(style_hit_t *hits, uint32_t n)
{
    uint32_t i;
    for (i = 1; i < n; i++)
    {
        style_hit_t h = hits[i];
        uint32_t j = i;
        while (j > 0 && style_hit_less(&h, &hits[j - 1]))
        {
            hits[j] = hits[j - 1];
            j--;
        }
        hits[j] = h;
    }
}

/* Later declarations overwrite earlier ones for the same property.
   unit NONE means the decl was invalid, so it must not clear anything. */
static void style_apply_list(nk_style_t *st, const nk_decl_t *d, uint32_t n)
{
    uint32_t i;
    for (i = 0; i < n; i++)
    {
        if (d[i].prop == NK_PROP_NONE || d[i].prop >= NK_PROP_COUNT)
        {
            continue;
        }
        if (d[i].value.unit == NK_UNIT_NONE)
        {
            continue;
        }
        st->v[d[i].prop] = d[i].value;
    }
}

/* A rule inside an @media block applies only while the viewport width is in its range. */
static bool style_rule_on(const nk_rule_t *r)
{
    return g_viewport_w >= r->media_min_w && (r->media_max_w <= 0.0f || g_viewport_w <= r->media_max_w);
}

static void style_cascade(const style_ctx_t *cx, nk_node_t node, nk_style_t *st, uint32_t ua_rule_count)
{
    const nk_sheet_t *sheet = cx->sheet;
    uint32_t hits = 0;
    uint32_t i;

    for (i = 0; i < sheet->selector_count; i++)
    {
        const nk_selector_t *sel = &sheet->selectors[i];
        uint32_t k;

        if (sel->count == 0 || sel->rule >= sheet->rule_count)
        {
            continue;
        }
        if (!style_rule_on(&sheet->rules[sel->rule]))
        {
            continue;
        }
        k = (uint32_t)sel->count - 1;
        if (!style_part_match(cx, sel, k, node))
        {
            continue;
        }
        /* Selectors of one rule are stored contiguously, so a repeat of the
           same rule is always the last hit: merge it there. */
        if (hits > 0 && STYLE_HITS[hits - 1].rule == sel->rule)
        {
            if (sel->specificity > STYLE_HITS[hits - 1].spec)
            {
                STYLE_HITS[hits - 1].spec = sel->specificity;
            }
            continue;
        }
        if (hits >= g_hits_cap)
        {
            break;      /* only when out of memory */
        }
        STYLE_HITS[hits].origin = sel->rule < ua_rule_count ? STYLE_ORIGIN_UA : STYLE_ORIGIN_AUTHOR;
        STYLE_HITS[hits].spec = sel->specificity;
        STYLE_HITS[hits].order = sheet->rules[sel->rule].order;
        STYLE_HITS[hits].rule = sel->rule;
        hits++;
    }

    style_hit_sort(STYLE_HITS, hits);

    for (i = 0; i < hits; i++)
    {
        const nk_rule_t *r = &sheet->rules[STYLE_HITS[i].rule];
        uint32_t first = r->decl_first;
        uint32_t count = r->decl_count;

        /* Clamp to the sheet so a corrupt rule cannot read out of bounds. */
        if (first > sheet->decl_count)
        {
            first = sheet->decl_count;
        }
        if (count > sheet->decl_count - first)
        {
            count = sheet->decl_count - first;
        }
        style_apply_list(st, &sheet->decls[first], count);
    }
}

/* em and % scale the parent's font-size, rem uses the root size. Stored
   as px so children inherit a plain length. */
static void style_resolve_font_size(nk_style_t *st, float parent_px)
{
    nk_css_value_t *fs = &st->v[NK_PROP_FONT_SIZE];

    switch (fs->unit)
    {
    case NK_UNIT_PX:
        break;
    case NK_UNIT_EM:
        fs->num *= parent_px;
        break;
    case NK_UNIT_PERCENT:
        fs->num = fs->num * parent_px / 100.0f;
        break;
    case NK_UNIT_REM:
        fs->num *= STYLE_ROOT_FONT_PX;
        break;
    default:
        /* Not a length (or unset): fall back to the parent's size. */
        fs->num = parent_px;
        break;
    }
    fs->unit = NK_UNIT_PX;
}

/* letter-spacing is stored as px (em against the element's own, already resolved, font size)
   so children inherit the computed length, as in CSS. `normal` is 0; unset stays unset. */
static void style_resolve_letter_spacing(nk_style_t *st)
{
    nk_css_value_t *ls = &st->v[NK_PROP_LETTER_SPACING];
    float fs = st->v[NK_PROP_FONT_SIZE].num;

    switch (ls->unit)
    {
    case NK_UNIT_EM:
        ls->num *= fs;
        break;
    case NK_UNIT_REM:
        ls->num *= STYLE_ROOT_FONT_PX;
        break;
    case NK_UNIT_PX:
        return;
    case NK_UNIT_NONE:
        return;
    default:
        ls->num = 0.0f;
        break;
    }
    ls->unit = NK_UNIT_PX;
}

/***************************************************************
** MARK: PUBLIC FUNCTIONS
***************************************************************/

void nk_style_resolve(const nk_dom_t *dom, const nk_sheet_t *sheet, uint32_t ua_rule_count,
                      nk_node_t hover, nk_node_t active, nk_style_t *out)
{
    style_ctx_t cx;
    nk_node_t n;

    if (!dom || !sheet || !out)
    {
        return;
    }
    if (sheet->rule_count > g_hits_cap)
    {
        style_hit_t *h = realloc(STYLE_HITS, sheet->rule_cap * sizeof *h);
        if (h)
        {
            STYLE_HITS = h;
            g_hits_cap = sheet->rule_cap;
        }
    }
    cx.dom = dom;
    cx.sheet = sheet;
    cx.hover = hover;
    cx.active = active;

    /* Preorder walk from the root, so each parent is final before its children read it.
       Index order is not document order once JS moves or recycles nodes; detached nodes
       are not rendered and keep stale styles. */
    for (n = 0; n != NK_NODE_NONE; n = style_next(dom, n))
    {
        nk_style_t *st = &out[n];
        nk_node_t p = style_parent(dom, n);
        float parent_px = STYLE_ROOT_FONT_PX;
        uint32_t inl;

        memset(st, 0, sizeof *st);
        if (p != NK_NODE_NONE)
        {
            const nk_style_t *ps = &out[p];
            uint32_t prop;
            for (prop = NK_PROP_NONE + 1; prop < NK_PROP_COUNT; prop++)
            {
                if (style_inherits((nk_prop_t)prop))
                {
                    st->v[prop] = ps->v[prop];
                }
            }
            parent_px = ps->v[NK_PROP_FONT_SIZE].num;
        }

        /* Text nodes take only the inherited set, nothing else. */
        if (dom->nodes[n].tag == NK_TAG_TEXT)
        {
            continue;
        }

        if (n == 0)
        {
            st->v[NK_PROP_FONT_SIZE].unit = NK_UNIT_PX;
            st->v[NK_PROP_FONT_SIZE].num = STYLE_ROOT_FONT_PX;
            st->v[NK_PROP_COLOR].unit = NK_UNIT_COLOR;
            st->v[NK_PROP_COLOR].rgba = 0x000000FFu;
        }

        style_cascade(&cx, n, st, ua_rule_count);

        if (dom->nodes[n].attr_count)
        {
            const char *attr = nk_dom_attr(dom, n, "style");
            if (attr)
            {
                inl = nk_css_parse_inline(attr, strlen(attr), STYLE_INLINE, STYLE_INLINE_MAX);
                style_apply_list(st, STYLE_INLINE, inl);
            }
        }

        style_resolve_font_size(st, parent_px);
        style_resolve_letter_spacing(st);
    }
}

void nk_style_set_viewport(float width)
{
    g_viewport_w = width;
}

uint32_t nk_style_media_state(const nk_sheet_t *sheet)
{
    uint32_t h = 2166136261u;
    for (uint32_t i = 0; i < sheet->rule_count; i++)
    {
        const nk_rule_t *r = &sheet->rules[i];
        if (r->media_min_w > 0.0f || r->media_max_w > 0.0f)
        {
            h = (h ^ (style_rule_on(r) ? 2u : 1u)) * 16777619u;
        }
    }
    return h;
}

void nk_style_set_focus(nk_node_t n)
{
    g_focus = n;
}

bool nk_style_selector_match(const nk_dom_t *dom, const nk_sheet_t *sheet, const nk_selector_t *sel, nk_node_t node)
{
    style_ctx_t cx = { dom, sheet, NK_NODE_NONE, NK_NODE_NONE };
    if (!dom || !sheet || !sel || sel->count == 0 || node >= dom->node_count)
    {
        return false;
    }
    return style_part_match(&cx, sel, (uint32_t)sel->count - 1, node);
}
