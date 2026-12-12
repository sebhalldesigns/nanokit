/***************************************************************
**
** Nanokit Source File
**
** File         :  edit.c
** Module       :  edit
** Author       :  SH
** Created      :  2026-12-09 (YYYY-MM-DD)
** License      :  MIT
** Description  :  Editable text fields (<input>, <textarea>)
**
** Each field keeps its value in its own heap buffer (not the DOM string pool, which
** only grows until a GC), so typing into a long textarea is a memmove plus a re-wrap
** of that one element at the next paint: no restyle, no Yoga relayout (a field's box
** size never depends on its value). Lines are cached as start offsets and only the
** visible ones are measured and drawn.
***************************************************************/

/***************************************************************
** MARK: INCLUDES
***************************************************************/

#include <edit/edit.h>

#include <math.h>
#include <stdlib.h>
#include <string.h>

/***************************************************************
** MARK: CONSTANTS & MACROS
***************************************************************/

#define EDIT_MAX_FIELDS 64
#define EDIT_BREAK_ROWS 64
#define EDIT_GLYPHS     256
#define EDIT_BULLET     "\xE2\x80\xA2"     /* U+2022, password mask */

/***************************************************************
** MARK: TYPEDEFS
***************************************************************/

/***************************************************************
** MARK: STATIC VARIABLES
***************************************************************/

static edit_field_t g_fields[EDIT_MAX_FIELDS];
static char *g_mask;            /* password display text */
static uint32_t g_mask_cap;

/***************************************************************
** MARK: STATIC FUNCTION DEFS
***************************************************************/

static bool is_cont(char c)
{
    return ((unsigned char)c & 0xC0) == 0x80;
}

static uint32_t prev_cp(const edit_field_t *f, uint32_t i)
{
    if (i == 0) return 0;
    i--;
    while (i > 0 && is_cont(f->buf[i])) { i--; }
    return i;
}

static uint32_t next_cp(const edit_field_t *f, uint32_t i)
{
    if (i >= f->len) return f->len;
    i++;
    while (i < f->len && is_cont(f->buf[i])) { i++; }
    return i;
}

static bool is_space(char c)
{
    return c == ' ' || c == '\n' || c == '\t';
}

static uint32_t prev_word(const edit_field_t *f, uint32_t i)
{
    while (i > 0 && is_space(f->buf[i - 1])) { i--; }
    while (i > 0 && !is_space(f->buf[i - 1])) { i--; }
    return i;
}

static uint32_t next_word(const edit_field_t *f, uint32_t i)
{
    while (i < f->len && !is_space(f->buf[i])) { i++; }
    while (i < f->len && is_space(f->buf[i])) { i++; }
    return i;
}

static bool reserve(edit_field_t *f, uint32_t need)
{
    if (need + 1 <= f->cap) return true;
    uint32_t cap = f->cap ? f->cap : 64;
    while (cap < need + 1) { cap *= 2; }
    char *b = realloc(f->buf, cap);
    if (!b) return false;
    f->buf = b;
    f->cap = cap;
    return true;
}

/* Text as displayed: the value, or one bullet per code point for passwords. */
static const char *disp_text(const edit_field_t *f, uint32_t *len)
{
    if (!f->password)
    {
        *len = f->len;
        return f->buf;
    }
    uint32_t n = 0;
    for (uint32_t i = 0; i < f->len; i++) { n += !is_cont(f->buf[i]); }
    if (n * 3 + 1 > g_mask_cap)
    {
        uint32_t cap = n * 3 + 64;
        char *m = realloc(g_mask, cap);
        if (!m) { *len = 0; return ""; }
        g_mask = m;
        g_mask_cap = cap;
    }
    for (uint32_t i = 0; i < n; i++) { memcpy(g_mask + i * 3, EDIT_BULLET, 3); }
    g_mask[n * 3] = '\0';
    *len = n * 3;
    return g_mask;
}

static uint32_t to_disp(const edit_field_t *f, uint32_t off)
{
    if (!f->password) return off;
    uint32_t n = 0;
    for (uint32_t i = 0; i < off && i < f->len; i++) { n += !is_cont(f->buf[i]); }
    return n * 3;
}

static uint32_t from_disp(const edit_field_t *f, uint32_t d)
{
    if (!f->password) return d;
    uint32_t want = d / 3, n = 0, i = 0;
    while (i < f->len && n < want) { i = next_cp(f, i); n++; }
    return i;
}

static void push_line(edit_field_t *f, uint32_t start)
{
    if (f->nlines >= f->lines_cap)
    {
        uint32_t cap = f->lines_cap ? f->lines_cap * 2 : 64;
        uint32_t *l = realloc(f->lines, cap * sizeof *l);
        if (!l) return;
        f->lines = l;
        f->lines_cap = cap;
    }
    f->lines[f->nlines++] = start;
}

static void set_font(const edit_view_t *v)
{
    nvgFontFaceId(v->vg, v->font);
    nvgFontSize(v->vg, v->size);
    nvgTextLetterSpacing(v->vg, v->spacing);
}

/* Line starts (display offsets) for the current value and width; cached. */
static void wrap(edit_field_t *f, const edit_view_t *v)
{
    if (f->nlines && f->wrap_ver == f->ver && f->wrap_w == v->w && f->wrap_size == v->size && f->wrap_font == v->font)
    {
        return;
    }
    f->nlines = 0;
    f->wrap_ver = f->ver;
    f->wrap_w = v->w;
    f->wrap_size = v->size;
    f->wrap_font = v->font;
    push_line(f, 0);
    if (!f->multiline || !f->len)
    {
        return;
    }
    set_font(v);
    NVGtextRow rows[EDIT_BREAK_ROWS];
    const char *s = f->buf, *end = s + f->len;
    f->nlines = 0;
    /* Paragraph by paragraph: nvgTextBreakLines skips spaces at the start of every row, which is
       right after a soft wrap but would eat indentation after a hard newline. */
    for (const char *ps = s;; )
    {
        const char *pe = memchr(ps, '\n', (size_t)(end - ps));
        pe = pe ? pe : end;
        push_line(f, (uint32_t)(ps - s));
        for (const char *p = ps; p < pe; )
        {
            int n = nvgTextBreakLines(v->vg, p, pe, fmaxf(v->w, 1.0f), rows, EDIT_BREAK_ROWS);
            if (n <= 0) break;
            for (int i = 0; i < n; i++)
            {
                if (p > ps || i > 0) { push_line(f, (uint32_t)(rows[i].start - s)); }
            }
            if (rows[n - 1].next <= p) break;
            p = rows[n - 1].next;
        }
        if (pe == end) break;
        ps = pe + 1;
    }
}

static uint32_t line_of(const edit_field_t *f, uint32_t d)
{
    uint32_t lo = 0, hi = f->nlines;
    while (hi - lo > 1)
    {
        uint32_t mid = (lo + hi) / 2;
        if (f->lines[mid] <= d) { lo = mid; } else { hi = mid; }
    }
    return lo;
}

/* End of line i in display offsets, excluding a trailing newline. */
static uint32_t line_end(const edit_field_t *f, const char *t, uint32_t tl, uint32_t i)
{
    uint32_t e = i + 1 < f->nlines ? f->lines[i + 1] : tl;
    if (e > f->lines[i] && t[e - 1] == '\n') { e--; }
    return e;
}

static float x_of(const edit_view_t *v, const char *t, uint32_t ls, uint32_t pos)
{
    if (pos <= ls) return 0.0f;
    return nvgTextBounds(v->vg, 0, 0, t + ls, t + pos, NULL);
}

/* Display offset in [ls, le] nearest to x on that line. */
static uint32_t pos_at_x(const edit_view_t *v, const char *t, uint32_t ls, uint32_t le, float x)
{
    NVGglyphPosition g[EDIT_GLYPHS];
    const char *p = t + ls, *end = t + le;
    float base = 0.0f;
    while (p < end)
    {
        int n = nvgTextGlyphPositions(v->vg, base, 0, p, end, g, EDIT_GLYPHS);
        if (n <= 0) break;
        for (int i = 0; i < n; i++)
        {
            float next = (i + 1 < n) ? g[i + 1].x : g[i].maxx;
            if (x < (g[i].x + next) * 0.5f) return (uint32_t)(g[i].str - t);
        }
        if (n < EDIT_GLYPHS) break;
        /* Long line: continue from the last glyph, re-measured as the first of the next chunk. */
        base = g[n - 1].x;
        p = g[n - 1].str;
    }
    return le;
}

static void caret_xy(edit_field_t *f, const edit_view_t *v, float *cx, uint32_t *line)
{
    uint32_t tl;
    const char *t = disp_text(f, &tl);
    wrap(f, v);
    uint32_t d = to_disp(f, f->caret);
    uint32_t li = line_of(f, d);
    set_font(v);
    *cx = x_of(v, t, f->lines[li], d);
    *line = li;
}

static void delete_range(edit_field_t *f, uint32_t a, uint32_t b)
{
    if (b <= a) return;
    memmove(f->buf + a, f->buf + b, f->len - b + 1);
    f->len -= b - a;
    f->caret = f->anchor = a;
    f->ver++;
}

static void clamp_scroll(edit_field_t *f, const edit_view_t *v)
{
    float maxy = fmaxf(0.0f, (float)f->nlines * v->lh - v->h);
    if (!f->multiline) maxy = 0.0f;
    f->sy = fminf(fmaxf(f->sy, 0.0f), maxy);
    if (f->sx < 0.0f) f->sx = 0.0f;
}

/***************************************************************
** MARK: PUBLIC FUNCTIONS
***************************************************************/

void edit_reset_all(void)
{
    for (int i = 0; i < EDIT_MAX_FIELDS; i++)
    {
        free(g_fields[i].buf);
        free(g_fields[i].lines);
        memset(&g_fields[i], 0, sizeof g_fields[i]);
        g_fields[i].node = NK_NODE_NONE;
    }
}

void edit_forget(nk_node_t n)
{
    edit_field_t *f = edit_field(n, false);
    if (f)
    {
        free(f->buf);
        free(f->lines);
        memset(f, 0, sizeof *f);
        f->node = NK_NODE_NONE;
    }
}

edit_field_t *edit_field(nk_node_t n, bool create)
{
    static bool init;
    if (!init)
    {
        init = true;
        for (int i = 0; i < EDIT_MAX_FIELDS; i++) { g_fields[i].node = NK_NODE_NONE; }
    }
    edit_field_t *free_slot = NULL;
    for (int i = 0; i < EDIT_MAX_FIELDS; i++)
    {
        if (g_fields[i].node == n) return &g_fields[i];
        if (!free_slot && g_fields[i].node == NK_NODE_NONE) { free_slot = &g_fields[i]; }
    }
    if (!create || !free_slot) return NULL;
    extern nk_dom_t *nk_layout_dom(void);
    const nk_dom_t *d = nk_layout_dom();
    if (n >= d->node_count) return NULL;
    const nk_dnode_t *dn = &d->nodes[n];
    if (dn->tag != NK_TAG_INPUT && dn->tag != NK_TAG_TEXTAREA) return NULL;
    edit_field_t *f = free_slot;
    memset(f, 0, sizeof *f);
    f->node = n;
    f->want_x = -1.0f;
    f->multiline = dn->tag == NK_TAG_TEXTAREA;
    const char *type = nk_dom_attr(d, n, "type");
    f->password = !f->multiline && type && !strcmp(type, "password");
    const char *init_v = f->multiline ? nk_dom_str(d, dn->text) : nk_dom_attr(d, n, "value");
    if (!init_v) init_v = "";
    edit_set_value(f, init_v, strlen(init_v));
    f->ver = 1;
    return f;
}

void edit_set_value(edit_field_t *f, const char *s, size_t len)
{
    f->len = 0;
    if (!reserve(f, 0)) return;
    f->buf[0] = '\0';
    f->caret = f->anchor = 0;
    edit_insert(f, s, len);
    f->ver++;
    f->sx = f->sy = 0.0f;
    f->reveal = true;
}

bool edit_insert(edit_field_t *f, const char *s, size_t len)
{
    uint32_t a = f->caret < f->anchor ? f->caret : f->anchor;
    uint32_t b = f->caret < f->anchor ? f->anchor : f->caret;
    uint32_t add = 0;
    for (size_t i = 0; i < len; i++)
    {
        if (s[i] == '\r' || (s[i] == '\n' && !f->multiline)) continue;
        add++;
    }
    if (!reserve(f, f->len - (b - a) + add)) return false;
    bool changed = b > a || add > 0;
    memmove(f->buf + a + add, f->buf + b, f->len - b + 1);
    char *o = f->buf + a;
    for (size_t i = 0; i < len; i++)
    {
        if (s[i] == '\r' || (s[i] == '\n' && !f->multiline)) continue;
        *o++ = s[i];
    }
    f->len = f->len - (b - a) + add;
    f->caret = f->anchor = a + add;
    f->want_x = -1.0f;
    f->reveal = true;
    if (changed) f->ver++;
    return changed;
}

int edit_key(edit_field_t *f, const edit_view_t *v, edit_key_t k, bool shift, bool word)
{
    uint32_t a = f->caret < f->anchor ? f->caret : f->anchor;
    uint32_t b = f->caret < f->anchor ? f->anchor : f->caret;
    uint32_t c = f->caret, old_c = f->caret, old_a = f->anchor;
    bool keep_x = false;
    switch (k)
    {
    case EDIT_KEY_ENTER:
        if (!f->multiline) return 0;
        return edit_insert(f, "\n", 1) ? 2 : 0;
    case EDIT_KEY_BACKSPACE:
        if (b > a) { delete_range(f, a, b); }
        else if (c > 0) { delete_range(f, word ? prev_word(f, c) : prev_cp(f, c), c); }
        else return 0;
        f->want_x = -1.0f;
        f->reveal = true;
        return 2;
    case EDIT_KEY_DELETE:
        if (b > a) { delete_range(f, a, b); }
        else if (c < f->len) { delete_range(f, c, word ? next_word(f, c) : next_cp(f, c)); }
        else return 0;
        f->want_x = -1.0f;
        f->reveal = true;
        return 2;
    case EDIT_KEY_SELECT_ALL:
        f->anchor = 0;
        f->caret = f->len;
        return 1;
    case EDIT_KEY_LEFT:
        c = (b > a && !shift) ? a : (word ? prev_word(f, c) : prev_cp(f, c));
        break;
    case EDIT_KEY_RIGHT:
        c = (b > a && !shift) ? b : (word ? next_word(f, c) : next_cp(f, c));
        break;
    case EDIT_KEY_HOME:
    case EDIT_KEY_END:
    {
        if (!f->multiline || word)
        {
            c = k == EDIT_KEY_HOME ? 0 : f->len;
            break;
        }
        uint32_t tl;
        const char *t = disp_text(f, &tl);
        wrap(f, v);
        uint32_t li = line_of(f, to_disp(f, c));
        if (k == EDIT_KEY_HOME) { c = f->lines[li]; }
        else
        {
            uint32_t e = line_end(f, t, tl, li);
            /* a soft-wrapped line ends at a space that belongs to it */
            if (li + 1 < f->nlines && e == f->lines[li + 1] && e > f->lines[li] && t[e - 1] == ' ') { e--; }
            c = e;
        }
        break;
    }
    case EDIT_KEY_UP:
    case EDIT_KEY_DOWN:
    case EDIT_KEY_PAGE_UP:
    case EDIT_KEY_PAGE_DOWN:
    {
        if (!f->multiline)
        {
            c = (k == EDIT_KEY_UP || k == EDIT_KEY_PAGE_UP) ? 0 : f->len;
            break;
        }
        float cx;
        uint32_t li;
        caret_xy(f, v, &cx, &li);
        if (f->want_x < 0.0f) f->want_x = cx;
        int step = (k == EDIT_KEY_UP || k == EDIT_KEY_DOWN) ? 1 : (int)fmaxf(1.0f, floorf(v->h / v->lh) - 1.0f);
        int nl = (int)li + ((k == EDIT_KEY_UP || k == EDIT_KEY_PAGE_UP) ? -step : step);
        if (nl < 0) { c = 0; }
        else if (nl >= (int)f->nlines) { c = f->len; }
        else
        {
            uint32_t tl;
            const char *t = disp_text(f, &tl);
            set_font(v);
            c = pos_at_x(v, t, f->lines[nl], line_end(f, t, tl, (uint32_t)nl), f->want_x);
        }
        keep_x = true;
        break;
    }
    default:
        return 0;
    }
    f->caret = c;
    if (!shift) f->anchor = c;
    if (!keep_x) f->want_x = -1.0f;
    f->reveal = true;
    return (f->caret != old_c || f->anchor != old_a) ? 1 : 0;
}

const char *edit_selection(const edit_field_t *f, uint32_t *len)
{
    uint32_t a = f->caret < f->anchor ? f->caret : f->anchor;
    uint32_t b = f->caret < f->anchor ? f->anchor : f->caret;
    *len = b - a;
    return f->buf + a;
}

void edit_click(edit_field_t *f, const edit_view_t *v, float x, float y, bool extend)
{
    uint32_t tl;
    const char *t = disp_text(f, &tl);
    wrap(f, v);
    set_font(v);
    float top = f->multiline ? 0.0f : (v->h - v->lh) * 0.5f;
    int li = (int)floorf((y + f->sy - top) / v->lh);
    if (li < 0) li = 0;
    if (li >= (int)f->nlines) li = (int)f->nlines - 1;
    uint32_t d = pos_at_x(v, t, f->lines[li], line_end(f, t, tl, (uint32_t)li), x + f->sx);
    f->caret = from_disp(f, d);
    if (!extend) f->anchor = f->caret;
    f->want_x = -1.0f;
    f->reveal = true;
}

bool edit_scroll(edit_field_t *f, const edit_view_t *v, float dy)
{
    if (!f->multiline) return false;
    wrap(f, v);
    float old = f->sy;
    f->sy += dy;
    clamp_scroll(f, v);
    return f->sy != old;
}

void edit_paint(edit_field_t *f, const edit_view_t *v, float x, float y, NVGcolor color,
                const char *placeholder, bool focused, bool caret, bool text)
{
    NVGcontext *vg = v->vg;
    uint32_t tl;
    const char *t = disp_text(f, &tl);
    wrap(f, v);
    set_font(v);
    float asc, desc, lineh;
    nvgTextMetrics(vg, &asc, &desc, &lineh);
    float top = f->multiline ? 0.0f : (v->h - v->lh) * 0.5f;

    if (f->reveal && focused)
    {
        float cx;
        uint32_t li;
        caret_xy(f, v, &cx, &li);
        float cy = (float)li * v->lh;
        if (cy < f->sy) f->sy = cy;
        if (cy + v->lh > f->sy + v->h) f->sy = cy + v->lh - v->h;
        if (!f->multiline)
        {
            if (cx < f->sx) f->sx = cx;
            if (cx + 1.0f > f->sx + v->w) f->sx = cx + 1.0f - v->w;
        }
        f->reveal = false;
    }
    clamp_scroll(f, v);

    nvgSave(vg);
    nvgIntersectScissor(vg, x - v->pl, y - v->pt, v->w + v->pl + v->pr, v->h + v->pt + v->pb);
    nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE);
    float ox = x - f->sx, oy = y + top - f->sy;
    if (f->len == 0)
    {
        if (placeholder && placeholder[0])
        {
            NVGcolor m = color;
            m.a *= 0.45f;
            nvgFillColor(vg, m);
            nvgText(vg, ox, oy + (v->lh - lineh) * 0.5f + asc, placeholder, NULL);
        }
    }
    else if (text)
    {
        int first = (int)floorf(f->sy / v->lh), last = (int)ceilf((f->sy + v->h) / v->lh);
        if (first < 0) first = 0;
        if (last > (int)f->nlines) last = (int)f->nlines;
        uint32_t a = to_disp(f, f->caret < f->anchor ? f->caret : f->anchor);
        uint32_t b = to_disp(f, f->caret < f->anchor ? f->anchor : f->caret);
        if (b > a && focused)
        {
            nvgBeginPath(vg);
            for (int i = first; i < last; i++)
            {
                uint32_t ls = f->lines[i], le = line_end(f, t, tl, (uint32_t)i);
                uint32_t next = i + 1 < (int)f->nlines ? f->lines[i + 1] : tl;
                uint32_t sa = a > ls ? a : ls, sb = b < le ? b : le;
                if (sa > le || b <= ls) continue;
                float x0 = x_of(v, t, ls, sa), x1 = x_of(v, t, ls, sb);
                if (b > le && next > le) x1 += v->size * 0.3f;    /* selected newline */
                nvgRect(vg, ox + x0, oy + (float)i * v->lh, x1 - x0, v->lh);
            }
            nvgFillColor(vg, nvgRGBA(51, 144, 255, 90));
            nvgFill(vg);
        }
        nvgFillColor(vg, color);
        for (int i = first; i < last; i++)
        {
            uint32_t ls = f->lines[i], le = line_end(f, t, tl, (uint32_t)i);
            if (le > ls)
            {
                nvgText(vg, ox, oy + (float)i * v->lh + (v->lh - lineh) * 0.5f + asc, t + ls, t + le);
            }
        }
    }
    if (focused && caret && text)
    {
        float cx;
        uint32_t li;
        caret_xy(f, v, &cx, &li);
        nvgBeginPath(vg);
        float ch = fminf(lineh, v->lh);
        nvgRect(vg, floorf(ox + cx), oy + (float)li * v->lh + (v->lh - ch) * 0.5f, 1.0f, ch);
        nvgFillColor(vg, color);
        nvgFill(vg);
    }
    nvgRestore(vg);
}
