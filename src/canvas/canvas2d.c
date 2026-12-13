/***************************************************************
**
** Nanokit Source File
**
** File         :  canvas2d.c
** Module       :  canvas
** Author       :  SH
** Created      :  2026-12-13 (YYYY-MM-DD)
** License      :  MIT
** Description  :  Canvas2D subset: per-<canvas> command lists recorded from JS, replayed with NanoVG
**
***************************************************************/

/***************************************************************
** MARK: INCLUDES
***************************************************************/

#include <canvas/canvas2d.h>

#include <string.h>

/***************************************************************
** MARK: CONSTANTS & MACROS
***************************************************************/

#define C2D_MAX_CANVASES 4
#define C2D_MAX_OPS      8192
#define C2D_POOL_SIZE    32768

/***************************************************************
** MARK: TYPEDEFS
***************************************************************/

typedef struct
{
    uint8_t op;
    uint32_t str;       /* offset into the pool + 1, 0 = none */
    float a[6];
} c2d_op_t;

typedef struct
{
    nk_node_t node;
    uint32_t nops, pool_used;
    c2d_op_t ops[C2D_MAX_OPS];
    char pool[C2D_POOL_SIZE];
} c2d_list_t;

/***************************************************************
** MARK: STATIC VARIABLES
***************************************************************/

/* Static on purpose: a few hundred KB of BSS, no allocation on the draw path. */
static c2d_list_t g_list[C2D_MAX_CANVASES];
static int g_nlist;
static bool g_dirty;

/***************************************************************
** MARK: STATIC FUNCTION DEFS
***************************************************************/

static c2d_list_t *list_of(nk_node_t n, bool create)
{
    for (int i = 0; i < g_nlist; i++)
    {
        if (g_list[i].node == n)
        {
            return &g_list[i];
        }
    }
    if (!create || g_nlist >= C2D_MAX_CANVASES)
    {
        return NULL;
    }
    g_list[g_nlist].node = n;
    g_list[g_nlist].nops = 0;
    g_list[g_nlist].pool_used = 0;
    return &g_list[g_nlist++];
}

/***************************************************************
** MARK: PUBLIC FUNCTIONS
***************************************************************/

void nk_c2d_reset(void)
{
    g_nlist = 0;
    g_dirty = false;
}

void nk_c2d_mark_dirty(void)
{
    g_dirty = true;
}

bool nk_c2d_take_dirty(void)
{
    bool d = g_dirty;
    g_dirty = false;
    return d;
}

void nk_c2d_record(nk_node_t canvas, int op, const double *a, int n, const char *str)
{
    c2d_list_t *l = list_of(canvas, true);
    if (!l)
    {
        return;
    }
    g_dirty = true;
    if (op == NK_C2D_RESET)
    {
        l->nops = 0;
        l->pool_used = 0;
        return;
    }
    if (l->nops >= C2D_MAX_OPS)
    {
        return;
    }
    c2d_op_t *o = &l->ops[l->nops];
    memset(o, 0, sizeof *o);
    o->op = (uint8_t)op;
    for (int i = 0; i < n && i < 6; i++)
    {
        o->a[i] = (float)a[i];
    }
    if (str)
    {
        size_t len = strlen(str) + 1;
        if (l->pool_used + len > C2D_POOL_SIZE)
        {
            return;
        }
        memcpy(l->pool + l->pool_used, str, len);
        o->str = l->pool_used + 1;
        l->pool_used += (uint32_t)len;
    }
    l->nops++;
}

void nk_c2d_paint(NVGcontext *vg, int font, nk_node_t canvas, float x, float y, float w, float h)
{
    c2d_list_t *l = list_of(canvas, false);
    if (!l || l->nops == 0 || w <= 0 || h <= 0)
    {
        return;
    }
    nvgSave(vg);
    nvgScissor(vg, x, y, w, h);
    nvgTranslate(vg, x, y);
    nvgFontFaceId(vg, font);
    nvgFontSize(vg, 12.0f);
    nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE);
    nvgFillColor(vg, nvgRGBA(0, 0, 0, 255));
    nvgStrokeColor(vg, nvgRGBA(0, 0, 0, 255));
    nvgStrokeWidth(vg, 1.0f);
    int depth = 0;    /* our own saves, so a stray restore can never pop the page's state */
    for (uint32_t i = 0; i < l->nops; i++)
    {
        const c2d_op_t *o = &l->ops[i];
        const float *a = o->a;
        switch (o->op)
        {
        case NK_C2D_SAVE: nvgSave(vg); depth++; break;
        case NK_C2D_RESTORE: if (depth > 0) { nvgRestore(vg); depth--; } break;
        case NK_C2D_TRANSLATE: nvgTranslate(vg, a[0], a[1]); break;
        case NK_C2D_SCALE: nvgScale(vg, a[0], a[1]); break;
        case NK_C2D_ROTATE: nvgRotate(vg, a[0]); break;
        case NK_C2D_SET_TRANSFORM:
            /* Relative to the canvas origin, like a browser's base transform. */
            nvgResetTransform(vg);
            nvgTranslate(vg, x, y);
            nvgTransform(vg, a[0], a[1], a[2], a[3], a[4], a[5]);
            break;
        case NK_C2D_BEGIN_PATH: nvgBeginPath(vg); break;
        case NK_C2D_CLOSE_PATH: nvgClosePath(vg); break;
        case NK_C2D_MOVE_TO: nvgMoveTo(vg, a[0], a[1]); break;
        case NK_C2D_LINE_TO: nvgLineTo(vg, a[0], a[1]); break;
        case NK_C2D_ARC: nvgArc(vg, a[0], a[1], a[2], a[3], a[4], a[5] != 0.0f ? NVG_CCW : NVG_CW); break;
        case NK_C2D_RECT: nvgRect(vg, a[0], a[1], a[2], a[3]); break;
        case NK_C2D_STROKE: nvgStroke(vg); break;
        case NK_C2D_FILL: nvgFill(vg); break;
        case NK_C2D_FILL_RECT: nvgBeginPath(vg); nvgRect(vg, a[0], a[1], a[2], a[3]); nvgFill(vg); break;
        case NK_C2D_STROKE_RECT: nvgBeginPath(vg); nvgRect(vg, a[0], a[1], a[2], a[3]); nvgStroke(vg); break;
        case NK_C2D_FILL_TEXT:
            if (o->str)
            {
                nvgText(vg, a[0], a[1], l->pool + o->str - 1, NULL);
            }
            break;
        case NK_C2D_SET_FILL: nvgFillColor(vg, nvgRGBA((uint8_t)a[0], (uint8_t)a[1], (uint8_t)a[2], (uint8_t)a[3])); break;
        case NK_C2D_SET_STROKE: nvgStrokeColor(vg, nvgRGBA((uint8_t)a[0], (uint8_t)a[1], (uint8_t)a[2], (uint8_t)a[3])); break;
        case NK_C2D_SET_LINE_WIDTH: nvgStrokeWidth(vg, a[0]); break;
        case NK_C2D_SET_FONT_SIZE: nvgFontSize(vg, a[0]); break;
        case NK_C2D_SET_ALPHA: nvgGlobalAlpha(vg, a[0]); break;
        case NK_C2D_SET_TEXT_ALIGN: nvgTextAlign(vg, (int)a[0]); break;
        default: break;
        }
    }
    while (depth-- > 0)
    {
        nvgRestore(vg);
    }
    nvgRestore(vg);
}
