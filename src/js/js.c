/***************************************************************
**
** Nanokit Source File
**
** File         :  js.c
** Module       :  js
** Author       :  SH
** Created      :  2026-12-06 (YYYY-MM-DD)
** License      :  MIT
** Description  :  QuickJS-ng bridge: tiny DOM subset + nanokit.call/on
**
***************************************************************/

/***************************************************************
** MARK: INCLUDES
***************************************************************/

#include <nanokit.h>
#include <js/js.h>
#include <canvas/canvas2d.h>
#include <layout/layout.h>
#include <css/css.h>
#include <style/style.h>

#include <quickjs.h>

#include <stdio.h>
#include <string.h>

/***************************************************************
** MARK: CONSTANTS & MACROS
***************************************************************/

#define JS_MAX_COMMANDS 32
#define JS_NAME_MAX     48
#define JS_TEXT_MAX     16384
#define JS_SELECTOR_MAX 256
#define JS_HEAP_LIMIT   (32u * 1024u * 1024u)
#define JS_STACK_LIMIT  (512u * 1024u)

enum { EV_POINTERDOWN, EV_POINTERUP, EV_POINTERMOVE, EV_CLICK, EV_WHEEL, EV_KEYDOWN, EV_KEYUP, EV_COUNT };

/* The DOM-facing half of the environment is JS on top of a few id-based natives (`__nk`).
   Elements are wrapper objects around a node index, cached so === works. The text is
   stringized by the preprocessor, so: no comments, no backslashes, every statement ends in ';'. */
#define JS_SRC(...) #__VA_ARGS__
static const char prelude[] = JS_SRC(
(function(){
const N = __nk;
const TYPES = ['pointerdown', 'pointerup', 'pointermove', 'click', 'wheel', 'keydown', 'keyup'];
const STYLE_PROPS = ['display','width','height','minWidth','minHeight','maxWidth','maxHeight','margin','marginTop','marginRight','marginBottom','marginLeft','padding','paddingTop','paddingRight','paddingBottom','paddingLeft','color','backgroundColor','borderRadius','borderColor','borderWidth','flex','flexGrow','flexShrink','flexBasis','flexDirection','flexWrap','justifyContent','alignItems','alignSelf','gap','rowGap','columnGap','overflow','fontSize','fontWeight','lineHeight','textAlign'];
let els = [];
let subs = new Map();
const wrap = (id) => (id < 0 ? null : (els[id] || (els[id] = new Element(id))));
const words = (s) => (s || '').split(' ').filter(Boolean);
const hyphen = (n) => n.replace(/[A-Z]/g, (c) => '-' + c.toLowerCase());

class ClassList {
  constructor(e) { this.e = e; }
  contains(c) { return words(this.e.getAttribute('class')).includes(c); }
  add(...cs) { const w = words(this.e.getAttribute('class')); for (const c of cs) { if (!w.includes(c)) w.push(c); } this.e.setAttribute('class', w.join(' ')); }
  remove(...cs) { this.e.setAttribute('class', words(this.e.getAttribute('class')).filter((c) => !cs.includes(c)).join(' ')); }
  toggle(c, force) { const on = force === undefined ? !this.contains(c) : !!force; if (on) this.add(c); else this.remove(c); return on; }
}

class CSSStyle {
  constructor(e) { this.e = e; }
  decls() { return (this.e.getAttribute('style') || '').split(';').map((d) => d.trim()).filter(Boolean).map((d) => { const i = d.indexOf(':'); return [d.slice(0, i).trim(), d.slice(i + 1).trim()]; }); }
  getPropertyValue(n) { const d = this.decls().find((x) => x[0] === n); return d ? d[1] : ''; }
  setProperty(n, v) { const d = this.decls().filter((x) => x[0] !== n); if (v !== '' && v !== null) d.push([n, String(v)]); this.e.setAttribute('style', d.map((x) => x[0] + ':' + x[1]).join(';')); }
  removeProperty(n) { this.setProperty(n, ''); }
}
for (const p of STYLE_PROPS) {
  const h = hyphen(p);
  Object.defineProperty(CSSStyle.prototype, p, { get() { return this.getPropertyValue(h); }, set(v) { this.setProperty(h, v); } });
}

class Element {
  constructor(id) { this._id = id; }
  get tagName() { return N.tag(this._id); }
  get id() { return this.getAttribute('id') || ''; }
  set id(v) { this.setAttribute('id', v); }
  get className() { return this.getAttribute('class') || ''; }
  set className(v) { this.setAttribute('class', v); }
  get textContent() { return N.getText(this._id); }
  set textContent(v) { N.setText(this._id, String(v)); }
  get parentElement() { return wrap(N.parent(this._id)); }
  get classList() { return this._cl || (this._cl = new ClassList(this)); }
  get style() { return this._st || (this._st = new CSSStyle(this)); }
  getAttribute(n) { return N.getAttr(this._id, String(n).toLowerCase()); }
  setAttribute(n, v) { N.setAttr(this._id, String(n).toLowerCase(), String(v)); }
  removeAttribute(n) { N.setAttr(this._id, String(n).toLowerCase(), null); }
  hasAttribute(n) { return this.getAttribute(n) !== null; }
  querySelector(s) { return wrap(N.query(String(s), false, this._id)); }
  querySelectorAll(s) { return N.query(String(s), true, this._id).map(wrap); }
  get clientWidth() { const r = N.rect(this._id); return r ? r[2] : 0; }
  get clientHeight() { const r = N.rect(this._id); return r ? r[3] : 0; }
  get width() { return Math.round(this.clientWidth); }
  set width(v) { }
  get height() { return Math.round(this.clientHeight); }
  set height(v) { }
  getBoundingClientRect() { const r = N.rect(this._id) || [0, 0, 0, 0]; return { x: r[0], y: r[1], left: r[0], top: r[1], width: r[2], height: r[3], right: r[0] + r[2], bottom: r[1] + r[3] }; }
  getContext(k) { if (this.tagName !== 'CANVAS' || k !== '2d') return null; return this._cx || (this._cx = new Ctx2D(this)); }
  setPointerCapture() { }
  releasePointerCapture() { }
  focus() { }
  addEventListener(t, f) {
    const i = TYPES.indexOf(t);
    if (i < 0 || typeof f !== 'function') return;
    N.listen(i);
    const l = this._l || (this._l = {});
    (l[t] || (l[t] = [])).push(f);
  }
  removeEventListener(t, f) { const a = this._l && this._l[t]; const i = a ? a.indexOf(f) : -1; if (i >= 0) a.splice(i, 1); }
}

const NAMED = { black: [0, 0, 0, 255], white: [255, 255, 255, 255], red: [255, 0, 0, 255], green: [0, 128, 0, 255], blue: [0, 0, 255, 255], gray: [128, 128, 128, 255], grey: [128, 128, 128, 255], orange: [255, 165, 0, 255], yellow: [255, 255, 0, 255], transparent: [0, 0, 0, 0] };
const color = (c) => {
  c = String(c).trim().toLowerCase();
  if (NAMED[c]) return NAMED[c];
  if (c[0] === '#') {
    let h = c.slice(1);
    if (h.length < 5) h = h.split('').map((x) => x + x).join('');
    const v = [0, 2, 4].map((i) => parseInt(h.slice(i, i + 2), 16));
    v.push(h.length >= 8 ? parseInt(h.slice(6, 8), 16) : 255);
    return v;
  }
  const m = c.match(/[0-9.]+/g);
  if (m && m.length >= 3) return [+m[0], +m[1], +m[2], m.length > 3 ? Math.round(+m[3] * 255) : 255];
  return [0, 0, 0, 255];
};
const HAL = { left: 1, start: 1, center: 2, right: 4, end: 4 };
const VAL = { top: 8, hanging: 8, middle: 16, bottom: 32, alphabetic: 64, ideographic: 64 };

class Ctx2D {
  constructor(el) { this.canvas = el; this._i = el._id; this._fs = '#000000'; this._ss = '#000000'; this._lw = 1; this._font = '10px sans-serif'; this._ta = 'start'; this._tb = 'alphabetic'; this._ga = 1; this.lineCap = 'butt'; this.lineJoin = 'miter'; }
  _r(op, a, s) { N.c2d(this._i, op, a, s); }
  get fillStyle() { return this._fs; }
  set fillStyle(v) { this._fs = v; this._r(18, color(v)); }
  get strokeStyle() { return this._ss; }
  set strokeStyle(v) { this._ss = v; this._r(19, color(v)); }
  get lineWidth() { return this._lw; }
  set lineWidth(v) { this._lw = +v; this._r(20, [+v]); }
  get globalAlpha() { return this._ga; }
  set globalAlpha(v) { this._ga = +v; this._r(22, [+v]); }
  get font() { return this._font; }
  set font(v) { this._font = String(v); const m = this._font.match(/[0-9.]+px/); this._r(21, [m ? parseFloat(m[0]) : 10]); }
  get textAlign() { return this._ta; }
  set textAlign(v) { this._ta = v; this._r(23, [(HAL[v] || 1) | (VAL[this._tb] || 64)]); }
  get textBaseline() { return this._tb; }
  set textBaseline(v) { this._tb = v; this._r(23, [(HAL[this._ta] || 1) | (VAL[v] || 64)]); }
  save() { this._r(1, []); }
  restore() { this._r(2, []); }
  translate(x, y) { this._r(3, [x, y]); }
  scale(x, y) { this._r(4, [x, y]); }
  rotate(a) { this._r(5, [a]); }
  setTransform(a, b, c, d, e, f) { this._r(6, [a, b, c, d, e, f]); }
  resetTransform() { this._r(6, [1, 0, 0, 1, 0, 0]); }
  beginPath() { this._r(7, []); }
  closePath() { this._r(8, []); }
  moveTo(x, y) { this._r(9, [x, y]); }
  lineTo(x, y) { this._r(10, [x, y]); }
  arc(x, y, r, a0, a1, ccw) { this._r(11, [x, y, r, a0, a1, ccw ? 1 : 0]); }
  rect(x, y, w, h) { this._r(12, [x, y, w, h]); }
  stroke() { this._r(13, []); }
  fill() { this._r(14, []); }
  fillRect(x, y, w, h) { this._r(15, [x, y, w, h]); }
  strokeRect(x, y, w, h) { this._r(16, [x, y, w, h]); }
  clearRect(x, y, w, h) { const r = N.rect(this._i); if (!r || (x <= 0 && y <= 0 && w >= r[2] && h >= r[3])) this._r(0, []); }
  fillText(t, x, y) { this._r(17, [x, y], String(t)); }
  strokeText(t, x, y) { this._r(17, [x, y], String(t)); }
  measureText(t) { const m = this._font.match(/[0-9.]+px/); return { width: String(t).length * (m ? parseFloat(m[0]) : 10) * 0.56 }; }
  setLineDash() { }
  getLineDash() { return []; }
}

globalThis.document = {
  get body() { return wrap(0); },
  get documentElement() { return wrap(0); },
  addEventListener(t, f) {
    const i = TYPES.indexOf(t);
    if (i < 0 || typeof f !== 'function') return;
    N.listen(i);
    const l = this._l || (this._l = {});
    (l[t] || (l[t] = [])).push(f);
  },
  getElementById(id) { return wrap(N.query('#' + id, false, 0)); },
  querySelector(s) { return wrap(N.query(String(s), false, 0)); },
  querySelectorAll(s) { return N.query(String(s), true, 0).map(wrap); },
};

const fmt = (a) => (typeof a === 'string' ? a : (a instanceof Error ? (String(a) + ' ' + (a.stack || '')) : (() => { try { return JSON.stringify(a); } catch (e) { return String(a); } })()));
const out = (lvl) => (...a) => N.log(lvl, a.map(fmt).join(' '));
globalThis.console = { log: out(0), info: out(0), debug: out(0), warn: out(1), error: out(1) };

globalThis.nanokit = {
  call(name, args) {
    const r = N.call(String(name), args === undefined ? 'null' : (typeof args === 'string' ? args : JSON.stringify(args)));
    return r === undefined ? undefined : JSON.parse(r);
  },
  on(ev, cb) {
    let a = subs.get(ev);
    if (!a) subs.set(ev, a = []);
    a.push(cb);
    return () => { const i = a.indexOf(cb); if (i >= 0) a.splice(i, 1); };
  },
};

globalThis.__emit = (ev, json) => {
  const a = subs.get(ev);
  if (!a) return;
  const v = json == null ? undefined : JSON.parse(json);
  for (const f of a.slice()) { try { f(v); } catch (e) { console.error(e); } }
};

globalThis.window = globalThis;
globalThis.devicePixelRatio = 1;
const raf = [];
const rs = [];
let lw = -1;
let lh = -1;
globalThis.requestAnimationFrame = (f) => { raf.push(f); N.wake(); return raf.length; };
globalThis.addEventListener = (t, f) => { if (t === 'resize' && typeof f === 'function') rs.push(f); };
globalThis.__frame = (w, h) => {
  if (w !== lw || h !== lh) { lw = w; lh = h; for (const f of rs.slice()) { try { f({ type: 'resize' }); } catch (e) { console.error(e); } } }
  const q = raf.splice(0);
  for (const f of q) { try { f(0); } catch (e) { console.error(e); } }
};

globalThis.__dispatch = (ti, id, x, y, b, ex) => {
  const type = TYPES[ti];
  const kb = type === 'keydown' || type === 'keyup';
  const target = wrap(id);
  const r = !kb && id > 0 ? N.rect(id) : null;
  let stop = false;
  const ev = { type, target, clientX: x, clientY: y, offsetX: r ? x - r[0] : x, offsetY: r ? y - r[1] : y, button: type === 'pointermove' ? -1 : b, buttons: (type === 'pointerup' || b < 0) ? 0 : [1, 4, 2][b], pointerId: 1, pointerType: 'mouse', deltaY: type === 'wheel' ? ex : 0, key: kb ? ex : undefined, shiftKey: false, ctrlKey: false, altKey: false, metaKey: false, stopPropagation() { stop = true; }, preventDefault() {} };
  if (kb) {
    const l = document._l && document._l[type];
    ev.currentTarget = document;
    if (l) for (const f of l.slice()) { try { f.call(document, ev); } catch (err) { console.error(err); } }
    return;
  }
  for (let e = ev.target; e && !stop; e = e.parentElement) {
    const l = e._l && e._l[type];
    if (!l) continue;
    ev.currentTarget = e;
    for (const f of l.slice()) { try { f.call(e, ev); } catch (err) { console.error(err); } }
  }
};
})();
);

/***************************************************************
** MARK: TYPEDEFS
***************************************************************/

typedef struct
{
    char name[JS_NAME_MAX];
    nk_js_command_fn fn;
    void *user;
} js_command_t;

/***************************************************************
** MARK: STATIC VARIABLES
***************************************************************/

static JSRuntime *g_rt;
static JSContext *g_ctx;
static JSValue g_dispatch, g_emit, g_frame;
static bool g_dirty;
static nk_node_t g_cap = NK_NODE_NONE;   /* canvas that got the press: it keeps the drag, like pointer capture */
static int g_held = -1;                  /* button held down, or -1 */
static bool g_listen[EV_COUNT];
static js_command_t g_cmd[JS_MAX_COMMANDS];
static int g_cmd_count;
static nk_sheet_t g_scratch;    /* selectors for querySelector are parsed into this */
static char g_text[JS_TEXT_MAX];

/***************************************************************
** MARK: STATIC FUNCTION DEFS
***************************************************************/

static nk_dom_t *dom(void)
{
    return nk_layout_dom();
}

static bool js_id(JSContext *ctx, JSValueConst v, nk_node_t *out)
{
    int32_t i;
    if (JS_ToInt32(ctx, &i, v) || i < 0 || (uint32_t)i >= dom()->node_count)
    {
        return false;
    }
    *out = (nk_node_t)i;
    return true;
}

static void report_exception(JSContext *ctx)
{
    JSValue ex = JS_GetException(ctx);
    const char *msg = JS_ToCString(ctx, ex);
    JSValue stack = JS_GetPropertyStr(ctx, ex, "stack");
    const char *st = JS_IsUndefined(stack) ? NULL : JS_ToCString(ctx, stack);
    fprintf(stderr, "[js] uncaught: %s\n%s", msg ? msg : "(exception)", st ? st : "");
    if (st)
    {
        JS_FreeCString(ctx, st);
    }
    JS_FreeValue(ctx, stack);
    JS_FreeCString(ctx, msg);
    JS_FreeValue(ctx, ex);
}

static void run_jobs(void)
{
    JSContext *c;
    while (g_rt && JS_ExecutePendingJob(g_rt, &c) > 0)
    {
    }
}

/* Element = anything that can be matched by a selector (not text, style, script...). */
static bool is_element(nk_tag_t t)
{
    return t == NK_TAG_DIV || t == NK_TAG_P || t == NK_TAG_SPAN || t == NK_TAG_BUTTON || t == NK_TAG_CANVAS || t == NK_TAG_UNKNOWN;
}

/* True if `n` is reachable from the root, i.e. not detached by a textContent replacement. */
static bool attached(nk_node_t n)
{
    const nk_dom_t *d = dom();
    while (n != 0)
    {
        if (n >= d->node_count)
        {
            return false;
        }
        n = d->nodes[n].parent;
        if (n == NK_NODE_NONE)
        {
            return false;
        }
    }
    return true;
}

static bool inside(nk_node_t n, nk_node_t root)
{
    const nk_dom_t *d = dom();
    for (n = d->nodes[n].parent; n != NK_NODE_NONE && n < d->node_count; n = d->nodes[n].parent)
    {
        if (n == root)
        {
            return true;
        }
    }
    return false;
}

/* __nk.query(selector, all, rootId): all ? [ids] : id | -1 */
static JSValue nat_query(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    (void)self; (void)argc;
    const nk_dom_t *d = dom();
    nk_node_t root = 0;
    char buf[JS_SELECTOR_MAX + 4];
    size_t len;
    const char *sel = JS_ToCStringLen(ctx, &len, argv[0]);
    bool all = JS_ToBool(ctx, argv[1]);
    JSValue arr = all ? JS_NewArray(ctx) : JS_UNDEFINED;
    uint32_t found = 0;
    int32_t first = -1;

    if (!sel || !js_id(ctx, argv[2], &root))
    {
        JS_FreeCString(ctx, sel);
        return all ? arr : JS_NewInt32(ctx, -1);
    }
    if (len < JS_SELECTOR_MAX)
    {
        /* Reuse the CSS parser: "<selector>{}" gives us compiled selectors (comma lists included). */
        memcpy(buf, sel, len);
        memcpy(buf + len, "{}", 3);
        g_scratch.rule_count = g_scratch.selector_count = g_scratch.decl_count = g_scratch.pool_used = 0;
        nk_css_parse(&g_scratch, buf, len + 2);
        for (nk_node_t n = 1; n < d->node_count; n++)
        {
            if (!is_element(d->nodes[n].tag) || (root != 0 && !inside(n, root)))
            {
                continue;
            }
            for (uint32_t s = 0; s < g_scratch.selector_count; s++)
            {
                if (nk_style_selector_match(d, &g_scratch, &g_scratch.selectors[s], n))
                {
                    if (attached(n))
                    {
                        if (all)
                        {
                            JS_DefinePropertyValueUint32(ctx, arr, found, JS_NewInt32(ctx, (int32_t)n), JS_PROP_C_W_E);
                        }
                        found++;
                        first = first < 0 ? (int32_t)n : first;
                    }
                    break;
                }
            }
            if (!all && first >= 0)
            {
                break;
            }
        }
    }
    JS_FreeCString(ctx, sel);
    return all ? arr : JS_NewInt32(ctx, first);
}

static JSValue nat_tag(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    static const char *const names[] = { "#root", "DIV", "P", "SPAN", "BUTTON", "STYLE", "LINK", "#text", "DIV", "SCRIPT", "CANVAS" };
    nk_node_t n;
    (void)self; (void)argc;
    if (!js_id(ctx, argv[0], &n))
    {
        return JS_UNDEFINED;
    }
    return JS_NewString(ctx, names[dom()->nodes[n].tag]);
}

static JSValue nat_parent(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    nk_node_t n;
    (void)self; (void)argc;
    if (!js_id(ctx, argv[0], &n))
    {
        return JS_NewInt32(ctx, -1);
    }
    nk_node_t p = dom()->nodes[n].parent;
    /* The synthetic root has no element wrapper above the top-level nodes: parentElement stops at it. */
    return JS_NewInt32(ctx, (p == NK_NODE_NONE || n == 0) ? -1 : (int32_t)p);
}

/* Concatenated text of all descendant text nodes. */
static size_t collect_text(const nk_dom_t *d, nk_node_t n, size_t used)
{
    if (d->nodes[n].tag == NK_TAG_TEXT)
    {
        const char *t = nk_dom_str(d, d->nodes[n].text);
        size_t l = d->nodes[n].text.len;
        if (used + l >= JS_TEXT_MAX)
        {
            l = JS_TEXT_MAX - 1 - used;
        }
        memcpy(g_text + used, t, l);
        return used + l;
    }
    if (d->nodes[n].tag == NK_TAG_STYLE || d->nodes[n].tag == NK_TAG_SCRIPT)
    {
        return used;
    }
    for (nk_node_t c = d->nodes[n].first_child; c != NK_NODE_NONE; c = d->nodes[c].next_sibling)
    {
        used = collect_text(d, c, used);
    }
    return used;
}

static JSValue nat_get_text(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    nk_node_t n;
    (void)self; (void)argc;
    if (!js_id(ctx, argv[0], &n))
    {
        return JS_UNDEFINED;
    }
    size_t l = collect_text(dom(), n, 0);
    return JS_NewStringLen(ctx, g_text, l);
}

static JSValue nat_set_text(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    nk_node_t n;
    (void)self; (void)argc;
    const char *s = JS_ToCString(ctx, argv[1]);
    bool ok = s && js_id(ctx, argv[0], &n) && nk_dom_set_text(dom(), n, s);
    JS_FreeCString(ctx, s);
    if (!ok)
    {
        return JS_ThrowInternalError(ctx, "textContent: document capacity exceeded");
    }
    g_dirty = true;
    return JS_UNDEFINED;
}

static JSValue nat_get_attr(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    nk_node_t n;
    (void)self; (void)argc;
    const char *name = JS_ToCString(ctx, argv[1]);
    const char *v = (name && js_id(ctx, argv[0], &n)) ? nk_dom_attr(dom(), n, name) : NULL;
    JS_FreeCString(ctx, name);
    return v ? JS_NewString(ctx, v) : JS_NULL;
}

/* __nk.setAttr(id, name, value | null) */
static JSValue nat_set_attr(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    nk_node_t n;
    (void)self; (void)argc;
    const char *name = JS_ToCString(ctx, argv[1]);
    const char *v = JS_IsNull(argv[2]) ? NULL : JS_ToCString(ctx, argv[2]);
    bool ok = name && js_id(ctx, argv[0], &n) && nk_dom_set_attr(dom(), n, name, v);
    JS_FreeCString(ctx, name);
    JS_FreeCString(ctx, v);
    if (!ok)
    {
        return JS_ThrowInternalError(ctx, "setAttribute: document capacity exceeded");
    }
    g_dirty = true;
    return JS_UNDEFINED;
}

static JSValue nat_listen(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    int32_t i;
    (void)self; (void)argc;
    if (!JS_ToInt32(ctx, &i, argv[0]) && i >= 0 && i < EV_COUNT)
    {
        g_listen[i] = true;
    }
    return JS_UNDEFINED;
}

static JSValue nat_rect(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    nk_node_t n;
    float r[4];
    (void)self; (void)argc;
    if (!js_id(ctx, argv[0], &n) || !nk_node_rect(n, r))
    {
        return JS_NULL;
    }
    JSValue a = JS_NewArray(ctx);
    for (uint32_t i = 0; i < 4; i++)
    {
        JS_SetPropertyUint32(ctx, a, i, JS_NewFloat64(ctx, r[i]));
    }
    return a;
}

/* c2d(node, op, [numbers], text?): append to the canvas's command list. */
static JSValue nat_c2d(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    nk_node_t n;
    int32_t op;
    double a[6] = { 0 };
    uint32_t len = 0;
    (void)self;
    if (argc < 3 || !js_id(ctx, argv[0], &n) || JS_ToInt32(ctx, &op, argv[1]))
    {
        return JS_UNDEFINED;
    }
    JSValue lv = JS_GetPropertyStr(ctx, argv[2], "length");
    JS_ToUint32(ctx, &len, lv);
    JS_FreeValue(ctx, lv);
    if (len > 6)
    {
        len = 6;
    }
    for (uint32_t i = 0; i < len; i++)
    {
        JSValue v = JS_GetPropertyUint32(ctx, argv[2], i);
        JS_ToFloat64(ctx, &a[i], v);
        JS_FreeValue(ctx, v);
    }
    const char *str = argc > 3 && JS_IsString(argv[3]) ? JS_ToCString(ctx, argv[3]) : NULL;
    nk_c2d_record(n, op, a, (int)len, str);
    if (str)
    {
        JS_FreeCString(ctx, str);
    }
    return JS_UNDEFINED;
}

static JSValue nat_wake(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    (void)ctx; (void)self; (void)argc; (void)argv;
    nk_c2d_mark_dirty();
    return JS_UNDEFINED;
}

static JSValue nat_log(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    int32_t lvl = 0;
    (void)self; (void)argc;
    JS_ToInt32(ctx, &lvl, argv[0]);
    const char *s = JS_ToCString(ctx, argv[1]);
    fprintf(lvl ? stderr : stdout, "[js] %s\n", s ? s : "");
    fflush(lvl ? stderr : stdout);
    JS_FreeCString(ctx, s);
    return JS_UNDEFINED;
}

static JSValue nat_call(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    (void)self; (void)argc;
    const char *name = JS_ToCString(ctx, argv[0]);
    const char *args = JS_ToCString(ctx, argv[1]);
    JSValue ret = JS_UNDEFINED;
    bool found = false;

    for (int i = 0; name && i < g_cmd_count; i++)
    {
        if (!strcmp(g_cmd[i].name, name))
        {
            const char *r = g_cmd[i].fn(args ? args : "null", g_cmd[i].user);
            ret = r ? JS_NewString(ctx, r) : JS_UNDEFINED;
            found = true;
            break;
        }
    }
    if (!found)
    {
        ret = JS_ThrowReferenceError(ctx, "nanokit.call: unknown command '%s'", name ? name : "?");
    }
    JS_FreeCString(ctx, name);
    JS_FreeCString(ctx, args);
    return ret;
}

static void js_shutdown(void)
{
    if (g_ctx)
    {
        JS_FreeValue(g_ctx, g_dispatch);
        JS_FreeValue(g_ctx, g_emit);
        JS_FreeValue(g_ctx, g_frame);
        JS_FreeContext(g_ctx);
    }
    if (g_rt)
    {
        JS_FreeRuntime(g_rt);
    }
    g_ctx = NULL;
    g_rt = NULL;
    memset(g_listen, 0, sizeof g_listen);
}

static bool eval_src(const char *src, size_t len, const char *name)
{
    JSValue v = JS_Eval(g_ctx, src, len, name, JS_EVAL_TYPE_GLOBAL);
    bool ok = !JS_IsException(v);
    if (!ok)
    {
        report_exception(g_ctx);
    }
    JS_FreeValue(g_ctx, v);
    run_jobs();
    return ok;
}

static bool dispatch(int type, nk_node_t target, float x, float y, int button, float dy, const char *key)
{
    if (!g_ctx || !g_listen[type] || target == NK_NODE_NONE)
    {
        return false;
    }
    JSValue a[6] = { JS_NewInt32(g_ctx, type), JS_NewInt32(g_ctx, (int32_t)target), JS_NewFloat64(g_ctx, x), JS_NewFloat64(g_ctx, y),
                     JS_NewInt32(g_ctx, button), key ? JS_NewString(g_ctx, key) : JS_NewFloat64(g_ctx, dy) };
    JSValue r = JS_Call(g_ctx, g_dispatch, JS_UNDEFINED, 6, a);
    if (JS_IsException(r))
    {
        report_exception(g_ctx);
    }
    JS_FreeValue(g_ctx, r);
    JS_FreeValue(g_ctx, a[5]);
    run_jobs();
    return true;
}

static nk_node_t common_ancestor(nk_node_t a, nk_node_t b)
{
    const nk_dom_t *d = dom();
    for (nk_node_t x = a; x != NK_NODE_NONE && x < d->node_count; x = d->nodes[x].parent)
    {
        for (nk_node_t y = b; y != NK_NODE_NONE && y < d->node_count; y = d->nodes[y].parent)
        {
            if (x == y)
            {
                return x;
            }
        }
    }
    return NK_NODE_NONE;
}

/***************************************************************
** MARK: PUBLIC FUNCTIONS
***************************************************************/

bool nk_js_init(void)
{
    if (g_ctx)
    {
        return true;
    }
    g_rt = JS_NewRuntime();
    if (!g_rt)
    {
        return false;
    }
    JS_SetMemoryLimit(g_rt, JS_HEAP_LIMIT);
    JS_SetMaxStackSize(g_rt, JS_STACK_LIMIT);
    g_ctx = JS_NewContext(g_rt);
    if (!g_ctx)
    {
        js_shutdown();
        return false;
    }

    static const struct { const char *name; JSCFunction *fn; int argc; } natives[] = {
        { "query", nat_query, 3 }, { "tag", nat_tag, 1 }, { "parent", nat_parent, 1 },
        { "getText", nat_get_text, 1 }, { "setText", nat_set_text, 2 },
        { "getAttr", nat_get_attr, 2 }, { "setAttr", nat_set_attr, 3 },
        { "listen", nat_listen, 1 }, { "rect", nat_rect, 1 }, { "c2d", nat_c2d, 4 }, { "wake", nat_wake, 0 }, { "log", nat_log, 2 }, { "call", nat_call, 2 },
    };
    JSValue global = JS_GetGlobalObject(g_ctx);
    JSValue nk = JS_NewObject(g_ctx);
    for (size_t i = 0; i < sizeof natives / sizeof natives[0]; i++)
    {
        JS_SetPropertyStr(g_ctx, nk, natives[i].name, JS_NewCFunction(g_ctx, natives[i].fn, natives[i].name, natives[i].argc));
    }
    JS_SetPropertyStr(g_ctx, global, "__nk", nk);
    bool ok = eval_src(prelude, sizeof prelude - 1, "<nanokit prelude>");
    g_dispatch = JS_GetPropertyStr(g_ctx, global, "__dispatch");
    g_emit = JS_GetPropertyStr(g_ctx, global, "__emit");
    g_frame = JS_GetPropertyStr(g_ctx, global, "__frame");
    JS_FreeValue(g_ctx, global);
    g_dirty = false;
    if (!ok)
    {
        js_shutdown();
    }
    return ok;
}

bool nk_js_register(const char *name, nk_js_command_fn fn, void *user)
{
    if (!name || !fn || strlen(name) >= JS_NAME_MAX)
    {
        return false;
    }
    for (int i = 0; i < g_cmd_count; i++)
    {
        if (!strcmp(g_cmd[i].name, name))
        {
            g_cmd[i].fn = fn;
            g_cmd[i].user = user;
            return true;
        }
    }
    if (g_cmd_count >= JS_MAX_COMMANDS)
    {
        return false;
    }
    strcpy(g_cmd[g_cmd_count].name, name);
    g_cmd[g_cmd_count].fn = fn;
    g_cmd[g_cmd_count].user = user;
    g_cmd_count++;
    return true;
}

bool nk_js_eval(const char *src, const char *name)
{
    if (!src || !nk_js_init())
    {
        return false;
    }
    return eval_src(src, strlen(src), name ? name : "<eval>");
}

bool nk_js_emit(const char *event, const char *json)
{
    if (!event || !nk_js_init())
    {
        return false;
    }
    JSValue a[2] = { JS_NewString(g_ctx, event), json ? JS_NewString(g_ctx, json) : JS_NULL };
    JSValue r = JS_Call(g_ctx, g_emit, JS_UNDEFINED, 2, a);
    if (JS_IsException(r))
    {
        report_exception(g_ctx);
    }
    JS_FreeValue(g_ctx, r);
    JS_FreeValue(g_ctx, a[0]);
    JS_FreeValue(g_ctx, a[1]);
    run_jobs();
    return nk_layout_refresh();
}

bool nk_js_refresh(void)
{
    return nk_layout_refresh();
}

void nk_js_page_reset(void)
{
    js_shutdown();
    g_dirty = false;
}

void nk_js_run_page_scripts(void)
{
    const nk_dom_t *d = dom();
    uint32_t inline_no = 0;
    for (nk_node_t n = 1; n < d->node_count; n++)
    {
        if (d->nodes[n].tag != NK_TAG_SCRIPT)
        {
            continue;
        }
        if (!g_ctx && !nk_js_init())
        {
            fprintf(stderr, "[js] init failed\n");
            return;
        }
        const char *src = nk_dom_attr(d, n, "src");
        if (src)
        {
            size_t len;
            const unsigned char *code = nk_resource(src, &len);
            if (code)
            {
                eval_src((const char *)code, len, src);
            }
            else
            {
                fprintf(stderr, "[js] script not found: %s\n", src);
            }
        }
        else
        {
            char name[32];
            snprintf(name, sizeof name, "<inline-%u>", inline_no++);
            eval_src(nk_dom_str(d, d->nodes[n].text), d->nodes[n].text.len, name);
        }
    }
}

bool nk_js_take_dirty(void)
{
    bool d = g_dirty;
    g_dirty = false;
    return d;
}

bool nk_js_pointer_down(nk_node_t n, float x, float y, int button)
{
    if (!g_ctx)
    {
        return false;
    }
    g_held = button;
    g_cap = (n != NK_NODE_NONE && dom()->nodes[n].tag == NK_TAG_CANVAS) ? n : NK_NODE_NONE;
    dispatch(EV_POINTERDOWN, n, x, y, button, 0, NULL);
    return nk_layout_refresh();
}

bool nk_js_pointer_move(nk_node_t n, float x, float y)
{
    if (!g_ctx)
    {
        return false;
    }
    dispatch(EV_POINTERMOVE, (g_held >= 0 && g_cap != NK_NODE_NONE) ? g_cap : n, x, y, g_held, 0, NULL);
    return nk_layout_refresh();
}

bool nk_js_pointer_up(nk_node_t pressed, nk_node_t at, float x, float y, int button)
{
    if (!g_ctx)
    {
        return false;
    }
    dispatch(EV_POINTERUP, g_cap != NK_NODE_NONE ? g_cap : at, x, y, button, 0, NULL);
    g_held = -1;
    g_cap = NK_NODE_NONE;
    if (button == 0 && pressed != NK_NODE_NONE && at != NK_NODE_NONE)
    {
        /* Like a browser: click goes to the nearest common ancestor of press and release targets. */
        dispatch(EV_CLICK, common_ancestor(pressed, at), x, y, 0, 0, NULL);
    }
    return nk_layout_refresh();
}

bool nk_js_wheel(nk_node_t n, float x, float y, float dy)
{
    if (!g_ctx)
    {
        return false;
    }
    dispatch(EV_WHEEL, n, x, y, 0, dy, NULL);
    return nk_layout_refresh();
}

bool nk_js_key(const char *key, bool down)
{
    if (!g_ctx)
    {
        return false;
    }
    dispatch(down ? EV_KEYDOWN : EV_KEYUP, 0, 0, 0, 0, 0, key);
    return nk_layout_refresh();
}

void nk_js_frame(float w, float h)
{
    if (!g_ctx || JS_IsUndefined(g_frame))
    {
        return;
    }
    JSValue a[2] = { JS_NewFloat64(g_ctx, w), JS_NewFloat64(g_ctx, h) };
    JSValue r = JS_Call(g_ctx, g_frame, JS_UNDEFINED, 2, a);
    if (JS_IsException(r))
    {
        report_exception(g_ctx);
    }
    JS_FreeValue(g_ctx, r);
    run_jobs();
}
