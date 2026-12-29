/***************************************************************
**
** Nanokit Source File
**
** File         :  svg.c
** Module       :  render
** Author       :  SH
** Created      :  2026-12-29 (YYYY-MM-DD)
** License      :  MIT
** Description  :  Small pictures: draws the content of an inline <svg> with NanoVG
**
***************************************************************/

/***************************************************************
** MARK: INCLUDES
***************************************************************/

#include <render/svg.h>
#include <math.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

/***************************************************************
** MARK: CONSTANTS & MACROS
***************************************************************/

#define SVG_DEPTH 16
#define SVG_PI 3.14159265358979f

/***************************************************************
** MARK: TYPEDEFS
***************************************************************/

/* What a shape inherits from the groups around it. The transform is NanoVG's own state. */
typedef struct
{
    uint32_t fill, stroke;      /* 0xRRGGBBAA; alpha 0: none */
    float width, opacity, fill_opacity, stroke_opacity;
    int cap, join;
} paint_t;

/* One attribute inside a tag: slices of the source. */
typedef struct
{
    const char *name, *val;
    size_t nn, vn;
} attr_t;

/* The outline being built. NanoVG wants to be told which way each subpath runs: solid and hole are its words for
   the two directions, and with its nonzero stencil fill keeping the drawn direction gives SVG's nonzero rule. */
typedef struct
{
    NVGcontext *vg;
    float x, y, sx, sy;         /* the pen; where the subpath began */
    float area;
    bool open;
} pen_t;

/***************************************************************
** MARK: STATIC VARIABLES
***************************************************************/

/***************************************************************
** MARK: STATIC FUNCTION DEFS
***************************************************************/

static bool space(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; }
static bool digit(char c) { return c >= '0' && c <= '9'; }

/* The next number of a list ("1.5-2.3.4" is three of them). false at the end or at a letter. */
static bool number(const char **p, const char *e, float *out)
{
    const char *s = *p;
    while (s < e && (space(*s) || *s == ',')) { s++; }
    const char *from = s;
    bool neg = false, any = false;
    if (s < e && (*s == '-' || *s == '+')) { neg = *s == '-'; s++; }
    double v = 0.0, f = 0.1;
    for (; s < e && digit(*s); s++) { v = v * 10.0 + (*s - '0'); any = true; }
    if (s < e && *s == '.')
    {
        for (s++; s < e && digit(*s); s++) { v += (*s - '0') * f; f *= 0.1; any = true; }
    }
    if (!any) { *p = from; return false; }
    if (s + 1 < e && (*s == 'e' || *s == 'E') && (digit(s[1]) || ((s[1] == '-' || s[1] == '+') && s + 2 < e && digit(s[2]))))
    {
        int x = 0;
        bool xn = s[1] == '-';
        for (s += digit(s[1]) ? 1 : 2; s < e && digit(*s); s++) { if (x < 99) { x = x * 10 + (*s - '0'); } }
        v *= pow(10.0, xn ? -x : x);
    }
    *out = (float)(neg ? -v : v);
    *p = s;
    return true;
}

/* An arc's flags may be written without a space after them ("0 01.5"). */
static bool flag(const char **p, const char *e, bool *out)
{
    const char *s = *p;
    while (s < e && (space(*s) || *s == ',')) { s++; }
    if (s >= e || (*s != '0' && *s != '1')) return false;
    *out = *s == '1';
    *p = s + 1;
    return true;
}

static void move_to(pen_t *k, float x, float y)
{
    if (k->open) { nvgPathWinding(k->vg, k->area >= 0.0f ? NVG_CCW : NVG_CW); }
    nvgMoveTo(k->vg, x, y);
    k->x = k->sx = x;
    k->y = k->sy = y;
    k->area = 0.0f;
    k->open = true;
}
static void side(pen_t *k, float x, float y)
{
    /* NanoVG's own sign for the area */
    k->area += (x - k->sx) * (k->y - k->sy) - (k->x - k->sx) * (y - k->sy);
    k->x = x;
    k->y = y;
}
static void line_to(pen_t *k, float x, float y)
{
    if (!k->open) { move_to(k, k->x, k->y); }
    nvgLineTo(k->vg, x, y);
    side(k, x, y);
}
static void cubic_to(pen_t *k, float ax, float ay, float bx, float by, float x, float y)
{
    if (!k->open) { move_to(k, k->x, k->y); }
    nvgBezierTo(k->vg, ax, ay, bx, by, x, y);
    side(k, ax, ay);
    side(k, bx, by);
    side(k, x, y);
}
static void close_path(pen_t *k)
{
    if (!k->open) return;
    nvgClosePath(k->vg);
    nvgPathWinding(k->vg, k->area >= 0.0f ? NVG_CCW : NVG_CW);
    k->open = false;
    k->x = k->sx;
    k->y = k->sy;
}
static void end_path(pen_t *k)
{
    if (k->open) { nvgPathWinding(k->vg, k->area >= 0.0f ? NVG_CCW : NVG_CW); }
    k->open = false;
}

/* An elliptical arc as cubics (SVG 1.1 appendix F.6). */
static void arc_to(pen_t *k, float rx, float ry, float deg, bool large, bool sweep, float x, float y)
{
    float x0 = k->x, y0 = k->y;
    rx = fabsf(rx);
    ry = fabsf(ry);
    if (rx < 1e-6f || ry < 1e-6f || (x0 == x && y0 == y)) { line_to(k, x, y); return; }
    float cp = cosf(deg * SVG_PI / 180.0f), sp = sinf(deg * SVG_PI / 180.0f);
    float hx = (x0 - x) * 0.5f, hy = (y0 - y) * 0.5f;
    float ux = cp * hx + sp * hy, uy = -sp * hx + cp * hy;
    float big = ux * ux / (rx * rx) + uy * uy / (ry * ry);
    if (big > 1.0f) { rx *= sqrtf(big); ry *= sqrtf(big); }
    float den = rx * rx * uy * uy + ry * ry * ux * ux;
    float q = den > 0.0f ? sqrtf(fmaxf(0.0f, (rx * rx * ry * ry - den) / den)) : 0.0f;
    if (large == sweep) { q = -q; }
    float cxp = q * rx * uy / ry, cyp = -q * ry * ux / rx;
    float cx = cp * cxp - sp * cyp + (x0 + x) * 0.5f, cy = sp * cxp + cp * cyp + (y0 + y) * 0.5f;
    float a0 = atan2f((uy - cyp) / ry, (ux - cxp) / rx), a1 = atan2f((-uy - cyp) / ry, (-ux - cxp) / rx), da = a1 - a0;
    if (sweep && da < 0.0f) { da += 2.0f * SVG_PI; }
    if (!sweep && da > 0.0f) { da -= 2.0f * SVG_PI; }
    int n = (int)ceilf(fabsf(da) / (SVG_PI * 0.5f) - 0.001f);
    if (n < 1) { n = 1; }
    float step = da / (float)n, t = 4.0f / 3.0f * tanf(step * 0.25f);
    for (int i = 0; i < n; i++)
    {
        float a = a0 + step * (float)i, b = a + step;
        float ex = rx * (cosf(a) - t * sinf(a)), ey = ry * (sinf(a) + t * cosf(a));
        float fx = rx * (cosf(b) + t * sinf(b)), fy = ry * (sinf(b) - t * cosf(b));
        float gx = rx * cosf(b), gy = ry * sinf(b);
        bool last = i == n - 1;
        cubic_to(k, cx + cp * ex - sp * ey, cy + sp * ex + cp * ey, cx + cp * fx - sp * fy, cy + sp * fx + cp * fy,
                 last ? x : cx + cp * gx - sp * gy, last ? y : cy + sp * gx + cp * gy);
    }
}

static void path(pen_t *k, const char *s, size_t n)
{
    const char *e = s + n;
    char c = 0, prev = 0;
    float px = 0.0f, py = 0.0f;     /* the last control point, for S and T */
    while (s < e)
    {
        while (s < e && (space(*s) || *s == ',')) { s++; }
        if (s >= e) break;
        if ((*s >= 'a' && *s <= 'z') || (*s >= 'A' && *s <= 'Z')) { c = *s++; }
        else if (c == 'M') { c = 'L'; }     /* more pairs after a move are lines */
        else if (c == 'm') { c = 'l'; }
        else if (c == 'z' || c == 'Z' || !c) break;
        bool rel = c >= 'a';
        char u = rel ? (char)(c - 32) : c;
        float ox = rel ? k->x : 0.0f, oy = rel ? k->y : 0.0f, v[6];
        static const char args[] = "M2L2H1V1C6S4Q4T2";
        const char *a = u == 'Z' || u == 'A' ? NULL : strchr(args, u);
        for (int i = 0; a && i < a[1] - '0'; i++) { if (!number(&s, e, &v[i])) return; }
        float x0 = k->x, y0 = k->y;
        switch (u)
        {
        case 'M': move_to(k, ox + v[0], oy + v[1]); break;
        case 'L': line_to(k, ox + v[0], oy + v[1]); break;
        case 'H': line_to(k, ox + v[0], y0); break;
        case 'V': line_to(k, x0, oy + v[0]); break;
        case 'C':
            px = ox + v[2]; py = oy + v[3];
            cubic_to(k, ox + v[0], oy + v[1], px, py, ox + v[4], oy + v[5]);
            break;
        case 'S':
        {
            bool smooth = prev == 'C' || prev == 'S';
            float ax = smooth ? 2.0f * x0 - px : x0, ay = smooth ? 2.0f * y0 - py : y0;
            px = ox + v[0]; py = oy + v[1];
            cubic_to(k, ax, ay, px, py, ox + v[2], oy + v[3]);
            break;
        }
        case 'Q':
        case 'T':
        {
            float x = ox + v[u == 'Q' ? 2 : 0], y = oy + v[u == 'Q' ? 3 : 1];
            bool smooth = prev == 'Q' || prev == 'T';
            if (u == 'Q') { px = ox + v[0]; py = oy + v[1]; }
            else { px = smooth ? 2.0f * x0 - px : x0; py = smooth ? 2.0f * y0 - py : y0; }
            cubic_to(k, x0 + (px - x0) * 2.0f / 3.0f, y0 + (py - y0) * 2.0f / 3.0f, x + (px - x) * 2.0f / 3.0f, y + (py - y) * 2.0f / 3.0f, x, y);
            break;
        }
        case 'A':
        {
            bool large, sweep;
            if (!number(&s, e, &v[0]) || !number(&s, e, &v[1]) || !number(&s, e, &v[2]) || !flag(&s, e, &large) || !flag(&s, e, &sweep) ||
                !number(&s, e, &v[3]) || !number(&s, e, &v[4])) return;
            arc_to(k, v[0], v[1], v[2], large, sweep, ox + v[3], oy + v[4]);
            break;
        }
        case 'Z': close_path(k); break;
        default: return;
        }
        prev = u;
    }
}

static bool is(const attr_t *a, const char *name) { return a->nn == strlen(name) && !memcmp(a->name, name, a->nn); }
static bool val_is(const attr_t *a, const char *v) { return a->vn == strlen(v) && !memcmp(a->val, v, a->vn); }
static float val_num(const attr_t *a)
{
    const char *s = a->val;
    float v = 0.0f;
    number(&s, a->val + a->vn, &v);
    return v;
}

/* #rgb, #rrggbb, none, currentColor, black, white; anything else keeps `old`. */
static uint32_t val_color(const attr_t *a, uint32_t current, uint32_t old)
{
    if (val_is(a, "none") || val_is(a, "transparent")) return 0;
    if (val_is(a, "currentColor")) return current;
    if (val_is(a, "black")) return 0x000000FF;
    if (val_is(a, "white")) return 0xFFFFFFFF;
    if (a->vn != 4 && a->vn != 7) return old;
    if (a->val[0] != '#') return old;
    uint32_t c = 0;
    for (size_t i = 1; i < a->vn; i++)
    {
        char h = a->val[i];
        int d = digit(h) ? h - '0' : h >= 'a' && h <= 'f' ? h - 'a' + 10 : h >= 'A' && h <= 'F' ? h - 'A' + 10 : -1;
        if (d < 0) return old;
        c = c << 4 | (uint32_t)d;
        if (a->vn == 4) { c = c << 4 | (uint32_t)d; }
    }
    return c << 8 | 0xFF;
}

static NVGcolor shade(uint32_t c, float opacity)
{
    NVGcolor k = nvgRGBA((unsigned char)(c >> 24), (unsigned char)(c >> 16), (unsigned char)(c >> 8), (unsigned char)c);
    k.a *= opacity;
    return k;
}

static void transform(NVGcontext *vg, const char *s, size_t n)
{
    const char *e = s + n;
    while (s < e)
    {
        while (s < e && (space(*s) || *s == ',')) { s++; }
        const char *name = s;
        while (s < e && *s != '(') { s++; }
        size_t nn = (size_t)(s - name);
        if (s++ >= e) return;
        float v[6];
        int k = 0;
        while (k < 6 && number(&s, e, &v[k])) { k++; }
        while (s < e && *s != ')') { s++; }
        s++;
        if (nn == 9 && !memcmp(name, "translate", 9) && k >= 1) { nvgTranslate(vg, v[0], k > 1 ? v[1] : 0.0f); }
        else if (nn == 5 && !memcmp(name, "scale", 5) && k >= 1) { nvgScale(vg, v[0], k > 1 ? v[1] : v[0]); }
        else if (nn == 6 && !memcmp(name, "matrix", 6) && k == 6) { nvgTransform(vg, v[0], v[1], v[2], v[3], v[4], v[5]); }
        else if (nn == 6 && !memcmp(name, "rotate", 6) && k >= 1)
        {
            if (k >= 3) { nvgTranslate(vg, v[1], v[2]); }
            nvgRotate(vg, v[0] * SVG_PI / 180.0f);
            if (k >= 3) { nvgTranslate(vg, -v[1], -v[2]); }
        }
    }
}

/* The next attribute of a tag, from *p to e. */
static bool next_attr(const char **p, const char *e, attr_t *a)
{
    const char *s = *p;
    while (s < e && (space(*s) || *s == '/')) { s++; }
    a->name = s;
    while (s < e && *s != '=' && !space(*s)) { s++; }
    a->nn = (size_t)(s - a->name);
    while (s < e && (space(*s) || *s == '=')) { s++; }
    if (!a->nn || s >= e || (*s != '"' && *s != '\'')) return false;
    char q = *s++;
    a->val = s;
    while (s < e && *s != q) { s++; }
    a->vn = (size_t)(s - a->val);
    *p = s < e ? s + 1 : e;
    return true;
}

static void shape(NVGcontext *vg, const char *tag, size_t tn, const char *s, const char *e, const paint_t *g)
{
    float x = 0, y = 0, w = 0, h = 0, cx = 0, cy = 0, r = 0, rx = 0, ry = 0, x1 = 0, y1 = 0, x2 = 0, y2 = 0;
    const char *d = NULL;
    size_t dn = 0;
    attr_t a;
    while (next_attr(&s, e, &a))
    {
        struct { const char *n; float *v; } nums[] = { { "x", &x }, { "y", &y }, { "width", &w }, { "height", &h }, { "cx", &cx }, { "cy", &cy },
            { "r", &r }, { "rx", &rx }, { "ry", &ry }, { "x1", &x1 }, { "y1", &y1 }, { "x2", &x2 }, { "y2", &y2 } };
        if (is(&a, "d") || is(&a, "points")) { d = a.val; dn = a.vn; continue; }
        for (size_t i = 0; i < sizeof nums / sizeof nums[0]; i++) { if (is(&a, nums[i].n)) { *nums[i].v = val_num(&a); } }
    }
    nvgBeginPath(vg);
    pen_t k = { .vg = vg };
    attr_t t = { .name = tag, .nn = tn };
    if (is(&t, "path")) { if (d) { path(&k, d, dn); } }
    else if (is(&t, "circle")) { nvgCircle(vg, cx, cy, r); }
    else if (is(&t, "ellipse")) { nvgEllipse(vg, cx, cy, rx, ry); }
    else if (is(&t, "rect")) { nvgRoundedRect(vg, x, y, w, h, fmaxf(rx, ry)); }
    else if (is(&t, "line")) { nvgMoveTo(vg, x1, y1); nvgLineTo(vg, x2, y2); }
    else if (is(&t, "polygon") || is(&t, "polyline"))
    {
        const char *q = d, *qe = d + dn;
        float px, py;
        for (bool first = true; d && number(&q, qe, &px) && number(&q, qe, &py); first = false)
        {
            if (first) { move_to(&k, px, py); } else { line_to(&k, px, py); }
        }
        if (is(&t, "polygon")) { close_path(&k); }
    }
    else return;
    end_path(&k);
    if ((g->fill & 255) && !is(&t, "line"))
    {
        nvgFillColor(vg, shade(g->fill, g->opacity * g->fill_opacity));
        nvgFill(vg);
    }
    if ((g->stroke & 255) && g->width > 0.0f)
    {
        nvgStrokeColor(vg, shade(g->stroke, g->opacity * g->stroke_opacity));
        nvgStrokeWidth(vg, g->width);
        nvgLineCap(vg, g->cap);
        nvgLineJoin(vg, g->join);
        nvgStroke(vg);
    }
}

/***************************************************************
** MARK: PUBLIC FUNCTIONS
***************************************************************/

void nk_svg_paint(NVGcontext *vg, const char *body, const char *view_box, uint32_t color, float x, float y, float w, float h)
{
    float vb[4] = { 0.0f, 0.0f, 24.0f, 24.0f };
    const char *v = view_box, *ve = view_box + strlen(view_box);
    for (int i = 0; i < 4 && number(&v, ve, &vb[i]); i++) { }
    if (vb[2] <= 0.0f || vb[3] <= 0.0f || w <= 0.0f || h <= 0.0f) return;
    float k = fminf(w / vb[2], h / vb[3]);
    paint_t st[SVG_DEPTH] = { { .fill = 0x000000FF, .width = 1.0f, .opacity = 1.0f, .fill_opacity = 1.0f, .stroke_opacity = 1.0f,
                                .cap = NVG_BUTT, .join = NVG_MITER } };
    int depth = 0, skip = 0;    /* skip: inside something that isn't drawn (defs, a clipPath) or nested too deep */
    nvgSave(vg);
    nvgTranslate(vg, x + (w - vb[2] * k) * 0.5f, y + (h - vb[3] * k) * 0.5f);
    nvgScale(vg, k, k);
    nvgTranslate(vg, -vb[0], -vb[1]);
    for (const char *s = strchr(body, '<'); s; s = strchr(s, '<'))
    {
        const char *tag = ++s, *e = strchr(s, '>');
        if (!e) break;
        if (*tag == '!' || *tag == '?') { s = e; continue; }
        bool closes = *tag == '/', empty = e[-1] == '/';
        if (closes) { tag++; }
        const char *te = tag;
        while (te < e && !space(*te) && *te != '/') { te++; }
        attr_t t = { .name = tag, .nn = (size_t)(te - tag) };
        s = e;
        bool group = is(&t, "g"), hidden = is(&t, "defs") || is(&t, "clipPath") || is(&t, "mask") || is(&t, "symbol");
        if (closes)
        {
            if (skip) { if (group || hidden) { skip--; } }
            else if (group && depth) { depth--; nvgRestore(vg); }
            continue;
        }
        if (skip || hidden || (group && depth == SVG_DEPTH - 1))
        {
            if ((group || hidden) && !empty) { skip++; }
            continue;
        }
        paint_t p = st[depth];
        nvgSave(vg);
        attr_t a;
        for (const char *q = te; next_attr(&q, e, &a);)
        {
            if (is(&a, "fill")) { p.fill = val_color(&a, color, p.fill); }
            else if (is(&a, "stroke")) { p.stroke = val_color(&a, color, p.stroke); }
            else if (is(&a, "stroke-width")) { p.width = val_num(&a); }
            else if (is(&a, "opacity")) { p.opacity *= val_num(&a); }
            else if (is(&a, "fill-opacity")) { p.fill_opacity = val_num(&a); }
            else if (is(&a, "stroke-opacity")) { p.stroke_opacity = val_num(&a); }
            else if (is(&a, "stroke-linecap")) { p.cap = val_is(&a, "round") ? NVG_ROUND : val_is(&a, "square") ? NVG_SQUARE : NVG_BUTT; }
            else if (is(&a, "stroke-linejoin")) { p.join = val_is(&a, "round") ? NVG_ROUND : val_is(&a, "bevel") ? NVG_BEVEL : NVG_MITER; }
            else if (is(&a, "transform")) { transform(vg, a.val, a.vn); }
        }
        if (group && !empty) { st[++depth] = p; continue; }
        if (!group) { shape(vg, tag, t.nn, te, e, &p); }
        nvgRestore(vg);
    }
    while (depth--) { nvgRestore(vg); }
    nvgRestore(vg);
}
