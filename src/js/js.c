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
#include <layout/layout.h>
#include <css/css.h>
#include <style/style.h>
#include <scroll/scroll.h>

#include <quickjs.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/***************************************************************
** MARK: CONSTANTS & MACROS
***************************************************************/

#define JS_NAME_MAX     48
#define JS_TEXT_MAX     16384
#define JS_SELECTOR_MAX 256
#define JS_HEAP_LIMIT   (32u * 1024u * 1024u)
#define JS_STACK_LIMIT  (512u * 1024u)


/* The DOM-facing half of the environment is JS on top of a few id-based natives (`__nk`).
   Elements are wrapper objects around a node index, cached so === works. The text is
   stringized by the preprocessor, so: no comments, no backslashes, every statement ends in ';'. */
#define JS_SRC(...) #__VA_ARGS__
static const char prelude[] = JS_SRC(
(function(){
const N = __nk;
const TYPES = ['pointerdown', 'pointerup', 'pointermove', 'click', 'input', 'change', 'focus', 'blur', 'keydown', 'transitionend', 'pointercancel'];
const STYLE_PROPS = ['display','overflowX','overflowY','width','height','minWidth','minHeight','maxWidth','maxHeight','margin','marginTop','marginRight','marginBottom','marginLeft','padding','paddingTop','paddingRight','paddingBottom','paddingLeft','color','backgroundColor','borderRadius','borderColor','borderWidth','flex','flexGrow','flexShrink','flexBasis','flexDirection','flexWrap','justifyContent','alignItems','alignSelf','gap','rowGap','columnGap','overflow','fontSize','fontWeight','fontFamily','letterSpacing','whiteSpace','textOverflow','lineClamp','lineHeight','textAlign','position','top','right','bottom','left','inset','opacity','transform','transition','pointerEvents','touchAction'];
let els = new Map();
let weak = new Map();
let subs = new Map();
const reg = new FinalizationRegistry((id) => { const r = weak.get(id); if (r && r.deref() === undefined) weak.delete(id); N.unpin(id); });
const wrap = (id) => {
  if (id < 0) return null;
  let e = els.get(id);
  if (e) return e;
  const r = weak.get(id);
  e = r && r.deref();
  if (e) { if (N.attached(id)) { weak.delete(id); els.set(id, e); } return e; }
  e = new Element(id);
  els.set(id, e);
  N.pin(id);
  reg.register(e, id);
  return e;
};
const promote = () => { for (const [id, r] of weak) { const e = r.deref(); if (e && N.attached(id)) { weak.delete(id); els.set(id, e); } } };
const isEl = (c) => { if (!(c instanceof Element)) throw new TypeError('parameter is not an Element'); return c; };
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
  get parentNode() { return wrap(N.parentRaw(this._id)); }
  get isConnected() { return N.attached(this._id); }
  get children() { return N.children(this._id).map(wrap); }
  get childElementCount() { return N.children(this._id).length; }
  get firstElementChild() { const c = N.children(this._id); return c.length ? wrap(c[0]) : null; }
  get lastElementChild() { const c = N.children(this._id); return c.length ? wrap(c[c.length - 1]) : null; }
  get nextElementSibling() { const p = N.parentRaw(this._id); if (p < 0) return null; const c = N.children(p); const i = c.indexOf(this._id); return i + 1 < c.length ? wrap(c[i + 1]) : null; }
  get previousElementSibling() { const p = N.parentRaw(this._id); if (p < 0) return null; const c = N.children(p); const i = c.indexOf(this._id); return i > 0 ? wrap(c[i - 1]) : null; }
  appendChild(c) { N.insert(this._id, isEl(c)._id, -1); promote(); return c; }
  insertBefore(c, r) { N.insert(this._id, isEl(c)._id, r ? isEl(r)._id : -1); promote(); return c; }
  append(...cs) { for (const c of cs) this.appendChild(c); }
  removeChild(c) { if (N.parentRaw(isEl(c)._id) !== this._id) throw new Error('removeChild: the node is not a child of this element'); N.remove(c._id); return c; }
  remove() { N.remove(this._id); }
  replaceChildren(...cs) { N.setHTML(this._id, ''); for (const c of cs) this.appendChild(c); }
  set innerHTML(v) { N.setHTML(this._id, String(v)); }
  contains(o) { for (let e = o; e; e = e.parentNode) { if (e === this) return true; } return false; }
  get scrollLeft() { return N.scroll(this._id, 0); }
  set scrollLeft(v) { N.setScroll(this._id, 0, Number(v) || 0); }
  get scrollTop() { return N.scroll(this._id, 1); }
  set scrollTop(v) { N.setScroll(this._id, 1, Number(v) || 0); }
  get scrollWidth() { return N.scroll(this._id, 2); }
  get scrollHeight() { return N.scroll(this._id, 3); }
  get clientWidth() { return N.scroll(this._id, 4); }
  get clientHeight() { return N.scroll(this._id, 5); }
  getBoundingClientRect() { const r = N.rect(this._id); return { x: r[0], y: r[1], width: r[2], height: r[3], left: r[0], top: r[1], right: r[0] + r[2], bottom: r[1] + r[3] }; }
  setPointerCapture() { N.capture(this._id); }
  releasePointerCapture() { if (N.captured() === this._id) N.capture(-1); }
  hasPointerCapture() { return N.captured() === this._id; }
  get value() { const v = N.getValue(this._id); return v === undefined ? '' : v; }
  set value(v) { N.setValue(this._id, String(v == null ? '' : v)); }
  get placeholder() { return this.getAttribute('placeholder') || ''; }
  set placeholder(v) { this.setAttribute('placeholder', v); }
  get type() { const t = N.tag(this._id); return t === 'INPUT' ? (this.getAttribute('type') || 'text') : (t === 'TEXTAREA' ? 'textarea' : ''); }
  focus() { N.focus(this._id); }
  blur() { if (N.active() === this._id) N.focus(-1); }
  get classList() { return this._cl || (this._cl = new ClassList(this)); }
  get style() { return this._st || (this._st = new CSSStyle(this)); }
  getAttribute(n) { return N.getAttr(this._id, String(n).toLowerCase()); }
  setAttribute(n, v) { N.setAttr(this._id, String(n).toLowerCase(), String(v)); }
  removeAttribute(n) { N.setAttr(this._id, String(n).toLowerCase(), null); }
  hasAttribute(n) { return this.getAttribute(n) !== null; }
  querySelector(s) { return wrap(N.query(String(s), false, this._id)); }
  querySelectorAll(s) { return N.query(String(s), true, this._id).map(wrap); }
  addEventListener(t, f) {
    const i = TYPES.indexOf(t);
    if (i < 0 || typeof f !== 'function') return;
    N.listen(i);
    const l = this._l || (this._l = {});
    (l[t] || (l[t] = [])).push(f);
  }
  removeEventListener(t, f) { const a = this._l && this._l[t]; const i = a ? a.indexOf(f) : -1; if (i >= 0) a.splice(i, 1); }
}

globalThis.document = {
  get body() { return wrap(0); },
  get documentElement() { return wrap(0); },
  get activeElement() { const a = N.active(); return wrap(a < 0 ? 0 : a); },
  createElement(t) { return wrap(N.create(String(t).toLowerCase())); },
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

globalThis.__sweep = () => {
  for (const [id, e] of els) { if (id !== 0 && !N.attached(id)) { els.delete(id); weak.set(id, new WeakRef(e)); } }
  promote();
};

globalThis.__dispatch = (ti, id, x, y, key, mods) => {
  const type = TYPES[ti];
  let stop = false;
  const ev = { type, target: wrap(id), clientX: x, clientY: y, button: 0, pointerId: key === undefined && mods || 1, isPrimary: key !== undefined || mods < 2, pointerType: 'mouse', defaultPrevented: false,
    stopPropagation() { stop = true; }, preventDefault() { this.defaultPrevented = true; } };
  if (type === 'transitionend') { ev.propertyName = key; }
  else if (key !== undefined) { ev.key = key; ev.shiftKey = !!(mods & 1); ev.ctrlKey = !!(mods & 2); ev.altKey = !!(mods & 4); ev.metaKey = false; }
  const bubbles = type !== 'focus' && type !== 'blur';
  for (let e = ev.target; e && !stop; e = bubbles ? e.parentElement : null) {
    const l = e._l && e._l[type];
    if (!l) continue;
    ev.currentTarget = e;
    for (const f of l.slice()) { try { f.call(e, ev); } catch (err) { console.error(err); } }
  }
  return ev.defaultPrevented;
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
static JSValue g_dispatch, g_emit;
static bool g_dirty;
static bool g_listen[EV_COUNT];
static js_command_t *g_cmd;     /* grows by doubling */
static int g_cmd_count, g_cmd_cap;
static nk_sheet_t g_scratch;    /* selectors for querySelector are parsed into this */
static char g_text[JS_TEXT_MAX];
static uint16_t g_pin[NK_DOM_MAX_NODES];   /* live JS wrappers per node */
static uint32_t g_detached;                 /* detach operations since the last node GC */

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
    if (JS_ToInt32(ctx, &i, v) || i < 0 || (uint32_t)i >= dom()->node_count || dom()->nodes[i].tag == NK_TAG_FREE)
    {
        return false;
    }
    *out = (nk_node_t)i;
    return true;
}

static nk_js_error_fn g_error_fn;
static void *g_error_user;

static void report_exception(JSContext *ctx)
{
    JSValue ex = JS_GetException(ctx);
    const char *msg = JS_ToCString(ctx, ex);
    JSValue stack = JS_GetPropertyStr(ctx, ex, "stack");
    const char *st = JS_IsUndefined(stack) ? NULL : JS_ToCString(ctx, stack);
    fprintf(stderr, "[js] uncaught: %s\n%s", msg ? msg : "(exception)", st ? st : "");
    if (g_error_fn) { g_error_fn(msg ? msg : "(exception)", st ? st : "", g_error_user); }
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
    return t == NK_TAG_DIV || t == NK_TAG_P || t == NK_TAG_SPAN || t == NK_TAG_BUTTON || t == NK_TAG_CANVAS || t == NK_TAG_SVG ||
           t == NK_TAG_IMG || t == NK_TAG_INPUT || t == NK_TAG_TEXTAREA || t == NK_TAG_UNKNOWN;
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
        /* Descendants of root in document order. */
        for (nk_node_t n = nk_dom_next(d, root, root); n != NK_NODE_NONE; n = nk_dom_next(d, n, root))
        {
            if (!is_element(d->nodes[n].tag))
            {
                continue;
            }
            for (uint32_t s = 0; s < g_scratch.selector_count; s++)
            {
                if (nk_style_selector_match(d, &g_scratch, &g_scratch.selectors[s], n))
                {
                    if (all)
                    {
                        JS_DefinePropertyValueUint32(ctx, arr, found, JS_NewInt32(ctx, (int32_t)n), JS_PROP_C_W_E);
                    }
                    found++;
                    first = first < 0 ? (int32_t)n : first;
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
    static const char *const names[] = { "#root", "DIV", "P", "SPAN", "BUTTON", "STYLE", "LINK", "#text", "DIV", "SCRIPT", "CANVAS", "INPUT", "TEXTAREA", "#free" };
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
    bool ok = s && js_id(ctx, argv[0], &n);
    if (ok)
    {
        g_detached++;
        ok = nk_dom_set_text(dom(), n, s) || (nk_layout_gc(false), nk_dom_set_text(dom(), n, s));
    }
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
    bool ok = name && js_id(ctx, argv[0], &n);
    ok = ok && (nk_dom_set_attr(dom(), n, name, v) || (nk_layout_gc(false), nk_dom_set_attr(dom(), n, name, v)));
    JS_FreeCString(ctx, name);
    JS_FreeCString(ctx, v);
    if (!ok)
    {
        return JS_ThrowInternalError(ctx, "setAttribute: document capacity exceeded");
    }
    g_dirty = true;
    return JS_UNDEFINED;
}

/* __nk.create(tagName) -> id of a new detached element */
static JSValue nat_create(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    (void)self; (void)argc;
    const char *t = JS_ToCString(ctx, argv[0]);
    nk_node_t n = NK_NODE_NONE;
    nk_tag_t tag = t ? nk_dom_tag_for_name(t) : NK_TAG_UNKNOWN;
    JS_FreeCString(ctx, t);
    if (!nk_dom_create(dom(), tag, &n))
    {
        nk_layout_gc(false);
        if (!nk_dom_create(dom(), tag, &n))
        {
            return JS_ThrowInternalError(ctx, "createElement: document capacity exceeded");
        }
    }
    return JS_NewInt32(ctx, (int32_t)n);
}

/* __nk.insert(parent, child, ref | -1) */
static JSValue nat_insert(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    nk_node_t p, c, r = NK_NODE_NONE;
    int32_t ri = -1;
    (void)self; (void)argc;
    JS_ToInt32(ctx, &ri, argv[2]);
    if (!js_id(ctx, argv[0], &p) || !js_id(ctx, argv[1], &c) || (ri >= 0 && !js_id(ctx, argv[2], &r)) ||
        !nk_dom_insert(dom(), p, c, r))
    {
        return JS_ThrowTypeError(ctx, "insert: invalid hierarchy (cycle, or reference node is not a child)");
    }
    g_dirty = true;
    return JS_UNDEFINED;
}

static JSValue nat_remove(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    nk_node_t n;
    (void)self; (void)argc;
    if (js_id(ctx, argv[0], &n) && n != 0 && dom()->nodes[n].parent != NK_NODE_NONE)
    {
        nk_dom_detach(dom(), n);
        g_detached++;
        g_dirty = true;
    }
    return JS_UNDEFINED;
}

/* __nk.children(id) -> [element ids] */
static JSValue nat_children(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    nk_node_t n;
    (void)self; (void)argc;
    JSValue arr = JS_NewArray(ctx);
    if (!js_id(ctx, argv[0], &n))
    {
        return arr;
    }
    const nk_dom_t *d = dom();
    uint32_t i = 0;
    for (nk_node_t c = d->nodes[n].first_child; c != NK_NODE_NONE; c = d->nodes[c].next_sibling)
    {
        if (is_element(d->nodes[c].tag))
        {
            JS_DefinePropertyValueUint32(ctx, arr, i++, JS_NewInt32(ctx, (int32_t)c), JS_PROP_C_W_E);
        }
    }
    return arr;
}

/* __nk.setHTML(id, html): innerHTML setter */
static JSValue nat_set_html(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    nk_node_t n;
    size_t len;
    (void)self; (void)argc;
    const char *h = JS_ToCStringLen(ctx, &len, argv[1]);
    bool ok = h && js_id(ctx, argv[0], &n);
    if (ok)
    {
        g_detached++;
        ok = nk_dom_set_html(dom(), n, h, len);
        if (!ok)
        {
            /* Out of room: reclaim the old children (and other garbage), then retry from clean. */
            nk_layout_gc(false);
            ok = nk_dom_set_html(dom(), n, h, len);
        }
    }
    JS_FreeCString(ctx, h);
    g_dirty = true;
    if (!ok)
    {
        return JS_ThrowInternalError(ctx, "innerHTML: document capacity exceeded");
    }
    return JS_UNDEFINED;
}

static JSValue nat_parent_raw(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    nk_node_t n;
    (void)self; (void)argc;
    nk_node_t p = js_id(ctx, argv[0], &n) ? dom()->nodes[n].parent : NK_NODE_NONE;
    return JS_NewInt32(ctx, p == NK_NODE_NONE ? -1 : (int32_t)p);
}

static JSValue nat_attached(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    nk_node_t n;
    (void)self; (void)argc;
    return JS_NewBool(ctx, js_id(ctx, argv[0], &n) && nk_dom_attached(dom(), n));
}

static JSValue nat_pin(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    int32_t i;
    (void)self; (void)argc;
    if (!JS_ToInt32(ctx, &i, argv[0]) && i >= 0 && i < NK_DOM_MAX_NODES)
    {
        g_pin[i]++;
    }
    return JS_UNDEFINED;
}

static JSValue nat_unpin(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    int32_t i;
    (void)self; (void)argc;
    if (!JS_ToInt32(ctx, &i, argv[0]) && i >= 0 && i < NK_DOM_MAX_NODES && g_pin[i])
    {
        g_pin[i]--;
    }
    return JS_UNDEFINED;
}

/* __nk.scroll(id, k): k = 0 scrollLeft, 1 scrollTop, 2 scrollWidth, 3 scrollHeight, 4 clientWidth, 5 clientHeight.
   Sizes are from the last layout (DOM edits since then are not reflected yet). */
static JSValue nat_scroll(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    nk_node_t n;
    int32_t k = 0;
    (void)self; (void)argc;
    JS_ToInt32(ctx, &k, argv[1]);
    const scroll_t *s = js_id(ctx, argv[0], &n) ? scroll_of(n) : NULL;
    if (!s)
    {
        return JS_NewInt32(ctx, 0);
    }
    float v[6] = { s->x, s->y, s->cw, s->ch, s->vw, s->vh };
    return JS_NewFloat64(ctx, (k >= 0 && k < 6) ? v[k] : 0.0f);
}

/* __nk.rect(id): [x, y, width, height] of its border box in the page, after scrolling; from the last layout */
static JSValue nat_rect(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    nk_node_t n;
    nk_rect_t r = { 0 };
    (void)self; (void)argc;
    if (js_id(ctx, argv[0], &n)) { nk_layout_node_rect(n, &r); }
    const float v[4] = { r.x, r.y, r.w, r.h };
    JSValue a = JS_NewArray(ctx);
    for (uint32_t i = 0; i < 4; i++) { JS_SetPropertyUint32(ctx, a, i, JS_NewFloat64(ctx, v[i])); }
    return a;
}

/* __nk.capture(id | -1): the pointer's events go to this element until it is released */
static JSValue nat_capture(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    nk_node_t n;
    (void)self; (void)argc;
    nk_layout_capture(js_id(ctx, argv[0], &n) ? n : NK_NODE_NONE);
    return JS_UNDEFINED;
}

static JSValue nat_captured(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    (void)self; (void)argc; (void)argv;
    const nk_node_t n = nk_layout_captured();
    return JS_NewInt32(ctx, n == NK_NODE_NONE ? -1 : (int32_t)n);
}

/* __nk.setScroll(id, axis, v): stored as is, clamped at the next layout (which this schedules). */
static JSValue nat_set_scroll(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    nk_node_t n;
    int32_t k = 0;
    double v = 0.0;
    (void)self; (void)argc;
    JS_ToInt32(ctx, &k, argv[1]);
    JS_ToFloat64(ctx, &v, argv[2]);
    scroll_t *s = js_id(ctx, argv[0], &n) ? scroll_of(n) : NULL;
    if (s)
    {
        if (k == 0) { s->x = (float)(v < 0.0 ? 0.0 : v); }
        else { s->y = (float)(v < 0.0 ? 0.0 : v); }
        g_dirty = true;
    }
    return JS_UNDEFINED;
}

/* __nk.getValue(id): value of an <input>/<textarea>, else undefined */
static JSValue nat_get_value(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    nk_node_t n;
    size_t len = 0;
    (void)self; (void)argc;
    const char *v = js_id(ctx, argv[0], &n) ? nk_layout_value(n, &len) : NULL;
    return v ? JS_NewStringLen(ctx, v, len) : JS_UNDEFINED;
}

static JSValue nat_set_value(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    nk_node_t n;
    size_t len;
    (void)self; (void)argc;
    const char *v = JS_ToCStringLen(ctx, &len, argv[1]);
    if (v && js_id(ctx, argv[0], &n))
    {
        nk_layout_set_value(n, v, len);
        g_dirty = true;     /* repaint */
    }
    JS_FreeCString(ctx, v);
    return JS_UNDEFINED;
}

/* __nk.focus(id | -1): focus a field, or blur with -1 */
static JSValue nat_focus(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    nk_node_t n = NK_NODE_NONE;
    int32_t i = -1;
    (void)self; (void)argc;
    JS_ToInt32(ctx, &i, argv[0]);
    if (i >= 0 && !js_id(ctx, argv[0], &n))
    {
        return JS_UNDEFINED;
    }
    nk_layout_focus(n);
    g_dirty = true;
    return JS_UNDEFINED;
}

static JSValue nat_active(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    (void)self; (void)argc; (void)argv;
    nk_node_t n = nk_layout_focused();
    return JS_NewInt32(ctx, n == NK_NODE_NONE ? -1 : (int32_t)n);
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
        JS_FreeContext(g_ctx);
    }
    if (g_rt)
    {
        JS_FreeRuntime(g_rt);
    }
    g_ctx = NULL;
    g_rt = NULL;
    memset(g_listen, 0, sizeof g_listen);
    memset(g_pin, 0, sizeof g_pin);
    g_detached = 0;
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

static bool dispatch_ex(int type, nk_node_t target, float x, float y, const char *key, unsigned mods, bool *prevented)
{
    if (!g_ctx || !g_listen[type] || target == NK_NODE_NONE)
    {
        return false;
    }
    JSValue a[6] = { JS_NewInt32(g_ctx, type), JS_NewInt32(g_ctx, (int32_t)target), JS_NewFloat64(g_ctx, x), JS_NewFloat64(g_ctx, y),
                     key ? JS_NewString(g_ctx, key) : JS_UNDEFINED, JS_NewInt32(g_ctx, (int32_t)mods) };
    JSValue r = JS_Call(g_ctx, g_dispatch, JS_UNDEFINED, 6, a);
    if (JS_IsException(r))
    {
        report_exception(g_ctx);
    }
    else if (prevented)
    {
        *prevented = JS_ToBool(g_ctx, r);
    }
    JS_FreeValue(g_ctx, a[4]);
    JS_FreeValue(g_ctx, r);
    run_jobs();
    return true;
}

static bool dispatch(int type, nk_node_t target, float x, float y)
{
    return dispatch_ex(type, target, x, y, NULL, 0, NULL);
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
        { "listen", nat_listen, 1 }, { "log", nat_log, 2 }, { "call", nat_call, 2 },
        { "create", nat_create, 1 }, { "insert", nat_insert, 3 }, { "remove", nat_remove, 1 },
        { "children", nat_children, 1 }, { "setHTML", nat_set_html, 2 }, { "parentRaw", nat_parent_raw, 1 },
        { "attached", nat_attached, 1 }, { "pin", nat_pin, 1 }, { "unpin", nat_unpin, 1 },
        { "rect", nat_rect, 1 }, { "capture", nat_capture, 1 }, { "captured", nat_captured, 0 },
        { "scroll", nat_scroll, 2 }, { "setScroll", nat_set_scroll, 3 },
        { "getValue", nat_get_value, 1 }, { "setValue", nat_set_value, 2 }, { "focus", nat_focus, 1 },
        { "active", nat_active, 0 },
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
    if (g_cmd_count == g_cmd_cap)
    {
        int cap = g_cmd_cap ? g_cmd_cap * 2 : 32;
        js_command_t *c = realloc(g_cmd, (size_t)cap * sizeof *c);
        if (!c)
        {
            return false;
        }
        g_cmd = c;
        g_cmd_cap = cap;
    }
    strcpy(g_cmd[g_cmd_count].name, name);
    g_cmd[g_cmd_count].fn = fn;
    g_cmd[g_cmd_count].user = user;
    g_cmd_count++;
    return true;
}

void nk_js_set_error_handler(nk_js_error_fn fn, void *user)
{
    g_error_fn = fn;
    g_error_user = user;
}

bool nk_js_eval(const char *src, const char *name)
{
    if (!src || !nk_js_init())
    {
        return false;
    }
    return eval_src(src, strlen(src), name ? name : "<eval>");
}

static char g_safearea[160];    /* the last one sent: every page needs it */

bool nk_js_emit(const char *event, const char *json)
{
    if (!event || !nk_js_init())
    {
        return false;
    }
    if (json && !strcmp(event, "safearea") && json != g_safearea) { snprintf(g_safearea, sizeof g_safearea, "%s", json); }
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

void nk_js_page_shown(void)
{
    if (g_safearea[0] && g_ctx) { nk_js_emit("safearea", g_safearea); }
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
    /* Only the parsed document's scripts: nodes created by them (innerHTML) never run. */
    uint32_t count = d->node_count;
    for (nk_node_t n = 1; n < count; n++)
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

bool nk_js_finger(int type, nk_node_t n, int id, float x, float y)
{
    dispatch_ex(type, n, x, y, NULL, (unsigned)id, NULL);
    return g_ctx && nk_layout_refresh();
}

bool nk_js_pointer_down(nk_node_t n, float x, float y)
{
    if (!g_ctx)
    {
        return false;
    }
    dispatch(EV_POINTERDOWN, n, x, y);
    return nk_layout_refresh();
}

bool nk_js_pointer_move(nk_node_t n, float x, float y)
{
    if (!g_ctx)
    {
        return false;
    }
    dispatch(EV_POINTERMOVE, n, x, y);
    return nk_layout_refresh();
}

bool nk_js_pointer_up(nk_node_t pressed, nk_node_t at, float x, float y)
{
    if (!g_ctx)
    {
        return false;
    }
    dispatch(EV_POINTERUP, at, x, y);
    if (pressed != NK_NODE_NONE && at != NK_NODE_NONE)
    {
        /* Like a browser: click goes to the nearest common ancestor of press and release targets. */
        dispatch(EV_CLICK, common_ancestor(pressed, at), x, y);
    }
    return nk_layout_refresh();
}

bool nk_js_pointer_cancel(nk_node_t n)
{
    if (!g_ctx)
    {
        return false;
    }
    dispatch(EV_POINTERCANCEL, n, 0.0f, 0.0f);
    return nk_layout_refresh();
}

bool nk_js_fire(int type, nk_node_t target, const char *key, unsigned mods, bool *prevented)
{
    if (prevented)
    {
        *prevented = false;
    }
    if (type < 0 || type >= EV_COUNT)
    {
        return false;
    }
    return dispatch_ex(type, target, 0.0f, 0.0f, key, mods, prevented);
}

bool nk_js_gc_wanted(void)
{
    return g_detached > 0;
}

void nk_js_gc_roots(uint8_t *keep, bool full)
{
    if (!g_ctx)
    {
        return;
    }
    if (full)
    {
        /* Wrappers of detached nodes become weak; the JS GC then finalizes the unreachable ones,
           whose FinalizationRegistry callbacks unpin their nodes. */
        JSValue global = JS_GetGlobalObject(g_ctx);
        JSValue sweep = JS_GetPropertyStr(g_ctx, global, "__sweep");
        JSValue r = JS_Call(g_ctx, sweep, JS_UNDEFINED, 0, NULL);
        if (JS_IsException(r))
        {
            report_exception(g_ctx);
        }
        JS_FreeValue(g_ctx, r);
        JS_FreeValue(g_ctx, sweep);
        JS_FreeValue(g_ctx, global);
        run_jobs();
        JS_RunGC(g_rt);
        run_jobs();
        g_detached = 0;
    }
    for (uint32_t i = 0; i < NK_DOM_MAX_NODES; i++)
    {
        keep[i] = g_pin[i] ? 1 : 0;
    }
}
