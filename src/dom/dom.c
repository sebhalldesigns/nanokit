/***************************************************************
**
** Nanokit Source File
**
** File         :  dom.c
** Module       :  dom
** Author       :  SH
** Created      :  2026-12-06 (YYYY-MM-DD)
** License      :  MIT
** Description  :  Nanokit flat DOM + tolerant HTML parser
**
***************************************************************/

/***************************************************************
** MARK: INCLUDES
***************************************************************/

#include <dom/dom.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

/***************************************************************
** MARK: CONSTANTS & MACROS
***************************************************************/

/* Open-element depth limit. Keeps the parser stack fixed-size (no malloc);
   deeper nesting is reported as a capacity overflow. */
#define DOM_STACK_MAX 256

/* Longest entity body we scan, e.g. "#x10FFFF". Bounds the ';' search. */
#define DOM_ENTITY_MAX 10

/***************************************************************
** MARK: TYPEDEFS
***************************************************************/

/* How a start tag is handled. Transparent tags keep the tree shape of
   the source but create no node of their own. */
typedef enum
{
    KIND_NODE,        /* creates a node of the mapped tag */
    KIND_STYLE,       /* creates a STYLE node, body is raw text */
    KIND_TRANSPARENT, /* html/head/body/title: pushed, no node */
    KIND_VOID,        /* meta: transparent, never pushed */
    KIND_VOID_NODE,   /* link: creates a node with attributes, never pushed */
    KIND_IGNORED      /* br: dropped entirely */
} dom_kind_t;

typedef struct
{
    const char *name;
    dom_kind_t kind;
    nk_tag_t tag;
} dom_tag_map_t;

typedef struct
{
    const char *name;
    uint32_t cp;
} dom_entity_t;

/* An open element. Name is kept as a slice of the source so the closing
   tag can be matched without copying. */
typedef struct
{
    nk_node_t node; /* effective parent for the next child */
    size_t name_off;
    size_t name_len;
} dom_open_t;

typedef struct
{
    nk_dom_t *dom;
    const char *src;
    size_t len;
    size_t pos;
    dom_open_t open[DOM_STACK_MAX];
    uint32_t depth;
} dom_parser_t;

/***************************************************************
** MARK: STATIC VARIABLES
***************************************************************/

static const dom_tag_map_t tag_map[] = {
    {"div", KIND_NODE, NK_TAG_DIV},
    {"p", KIND_NODE, NK_TAG_P},
    {"span", KIND_NODE, NK_TAG_SPAN},
    {"button", KIND_NODE, NK_TAG_BUTTON},
    {"canvas", KIND_NODE, NK_TAG_CANVAS},
    {"img", KIND_VOID_NODE, NK_TAG_IMG},
    {"input", KIND_VOID_NODE, NK_TAG_INPUT},
    {"textarea", KIND_STYLE, NK_TAG_TEXTAREA},
    {"svg", KIND_STYLE, NK_TAG_SVG},
    {"style", KIND_STYLE, NK_TAG_STYLE},
    {"script", KIND_STYLE, NK_TAG_SCRIPT},
    {"html", KIND_TRANSPARENT, NK_TAG_UNKNOWN},
    {"head", KIND_TRANSPARENT, NK_TAG_UNKNOWN},
    {"body", KIND_TRANSPARENT, NK_TAG_UNKNOWN},
    {"title", KIND_STYLE, NK_TAG_TITLE},
    {"meta", KIND_VOID, NK_TAG_UNKNOWN},
    {"link", KIND_VOID_NODE, NK_TAG_LINK},
    {"br", KIND_IGNORED, NK_TAG_UNKNOWN},
};

static const dom_entity_t entities[] = {
    {"amp", '&'},
    {"lt", '<'},
    {"gt", '>'},
    {"quot", '"'},
    {"apos", '\''},
    {"nbsp", 0xA0},
};

/***************************************************************
** MARK: STATIC FUNCTION DEFS
***************************************************************/

static bool is_space(char c)
{
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f';
}

static bool is_alpha(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

static bool is_digit(char c)
{
    return c >= '0' && c <= '9';
}

static bool is_name_char(char c)
{
    return is_alpha(c) || is_digit(c) || c == '-' || c == '_' || c == ':';
}

/* ASCII-only on purpose: locale-dependent tolower() would make parsing
   differ between machines. */
static char lower(char c)
{
    return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
}

static bool name_eq(const char *a, size_t an, const char *b, size_t bn, bool icase)
{
    if (an != bn)
    {
        return false;
    }
    for (size_t i = 0; i < an; i++)
    {
        char x = a[i];
        char y = b[i];
        if (icase)
        {
            x = lower(x);
            y = lower(y);
        }
        if (x != y)
        {
            return false;
        }
    }
    return true;
}

static size_t find_char(const char *s, size_t len, size_t from, char c)
{
    size_t i = from;
    while (i < len && s[i] != c)
    {
        i++;
    }
    return i;
}

/* Position of a "</name" (name = "style", "script", "textarea" or "svg") that is not followed by a
   name character, or len. */
static size_t find_raw_end(const char *s, size_t len, size_t from, const char *name)
{
    size_t nn = strlen(name);
    for (size_t i = from; i + 2 + nn <= len; i++)
    {
        if (s[i] == '<' && s[i + 1] == '/' && name_eq(s + i + 2, nn, name, nn, true) &&
            (i + 2 + nn == len || !is_name_char(s[i + 2 + nn])))
        {
            return i;
        }
    }
    return len;
}

/* Leaves one byte of headroom so a following NUL always fits. */
static bool pool_putc(nk_dom_t *dom, char c)
{
    if (dom->pool_used + 2 > NK_DOM_POOL_SIZE)
    {
        return false;
    }
    dom->pool[dom->pool_used++] = c;
    return true;
}

/* Terminates the string begun at `start` and reports it. */
static bool pool_finish(nk_dom_t *dom, uint32_t start, nk_str_t *out)
{
    if (dom->pool_used >= NK_DOM_POOL_SIZE)
    {
        return false;
    }
    out->off = start;
    out->len = dom->pool_used - start;
    dom->pool[dom->pool_used++] = '\0';
    return true;
}

static bool pool_utf8(nk_dom_t *dom, uint32_t cp)
{
    if (cp < 0x80)
    {
        return pool_putc(dom, (char)cp);
    }
    if (cp < 0x800)
    {
        return pool_putc(dom, (char)(0xC0 | (cp >> 6))) &&
               pool_putc(dom, (char)(0x80 | (cp & 0x3F)));
    }
    if (cp < 0x10000)
    {
        return pool_putc(dom, (char)(0xE0 | (cp >> 12))) &&
               pool_putc(dom, (char)(0x80 | ((cp >> 6) & 0x3F))) &&
               pool_putc(dom, (char)(0x80 | (cp & 0x3F)));
    }
    return pool_putc(dom, (char)(0xF0 | (cp >> 18))) &&
           pool_putc(dom, (char)(0x80 | ((cp >> 12) & 0x3F))) &&
           pool_putc(dom, (char)(0x80 | ((cp >> 6) & 0x3F))) &&
           pool_putc(dom, (char)(0x80 | (cp & 0x3F)));
}

static bool pool_lower(nk_dom_t *dom, const char *s, size_t b, size_t e, nk_str_t *out)
{
    uint32_t start = dom->pool_used;
    for (size_t i = b; i < e; i++)
    {
        if (!pool_putc(dom, lower(s[i])))
        {
            return false;
        }
    }
    return pool_finish(dom, start, out);
}

/* Raw copy, used for <style> bodies (no entity decoding, no collapsing). */
static bool pool_raw(nk_dom_t *dom, const char *s, size_t b, size_t e, nk_str_t *out)
{
    size_t n = e - b;
    if (n + dom->pool_used + 2 > NK_DOM_POOL_SIZE)
    {
        return false;
    }
    uint32_t start = dom->pool_used;
    memcpy(dom->pool + start, s + b, n);
    dom->pool_used += (uint32_t)n;
    return pool_finish(dom, start, out);
}

/* Decodes s[i] (which is '&') if it is a known or numeric entity. */
static bool decode_entity(const char *s, size_t i, size_t end, uint32_t *cp, size_t *used)
{
    size_t limit = i + DOM_ENTITY_MAX + 2;
    if (limit > end)
    {
        limit = end;
    }
    size_t j = i + 1;
    while (j < limit && s[j] != ';')
    {
        j++;
    }
    if (j >= limit)
    {
        return false;
    }

    const char *body = s + i + 1;
    size_t n = j - (i + 1);
    if (n == 0)
    {
        return false;
    }
    *used = n + 2;

    if (body[0] == '#')
    {
        size_t k = 1;
        bool hex = false;
        if (n > 1 && (body[1] == 'x' || body[1] == 'X'))
        {
            hex = true;
            k = 2;
        }
        if (k >= n)
        {
            return false;
        }
        uint32_t v = 0;
        for (; k < n; k++)
        {
            char c = body[k];
            uint32_t d;
            if (is_digit(c))
            {
                d = (uint32_t)(c - '0');
            }
            else if (hex && c >= 'a' && c <= 'f')
            {
                d = (uint32_t)(c - 'a' + 10);
            }
            else if (hex && c >= 'A' && c <= 'F')
            {
                d = (uint32_t)(c - 'A' + 10);
            }
            else
            {
                return false;
            }
            v = v * (hex ? 16u : 10u) + d;
            if (v > 0x10FFFFu)
            {
                return false;
            }
        }
        if (v == 0 || (v >= 0xD800 && v <= 0xDFFF))
        {
            return false;
        }
        *cp = v;
        return true;
    }

    for (size_t t = 0; t < sizeof(entities) / sizeof(entities[0]); t++)
    {
        if (name_eq(body, n, entities[t].name, strlen(entities[t].name), false))
        {
            *cp = entities[t].cp;
            return true;
        }
    }
    return false;
}

/* Appends decoded text (or attribute value) s[begin..end) to the pool.
   With `collapse`, runs of ASCII whitespace become one space. Sets
   *significant if anything other than whitespace was seen. */
static bool pool_decode(nk_dom_t *dom, const char *s, size_t begin, size_t end, bool collapse,
                        bool *significant, nk_str_t *out)
{
    uint32_t start = dom->pool_used;
    bool last_space = false;
    *significant = false;

    size_t i = begin;
    while (i < end)
    {
        char c = s[i];
        if (c == '&')
        {
            uint32_t cp = 0;
            size_t used = 0;
            if (decode_entity(s, i, end, &cp, &used))
            {
                if (!pool_utf8(dom, cp))
                {
                    return false;
                }
                *significant = true;
                last_space = false;
                i += used;
                continue;
            }
            /* Not an entity: the '&' is literal and falls through. */
        }

        if (collapse && is_space(c))
        {
            if (!last_space)
            {
                if (!pool_putc(dom, ' '))
                {
                    return false;
                }
                last_space = true;
            }
            i++;
            continue;
        }

        if (!pool_putc(dom, c))
        {
            return false;
        }
        if (!is_space(c))
        {
            *significant = true;
        }
        last_space = false;
        i++;
    }
    return pool_finish(dom, start, out);
}

static bool node_new(nk_dom_t *dom, nk_tag_t tag, nk_node_t parent, uint32_t attr_first,
                     uint32_t attr_count, nk_node_t *out)
{
    nk_node_t idx;
    if (dom->free_head != NK_NODE_NONE)
    {
        /* Recycle a slot freed by nk_dom_gc. */
        idx = dom->free_head;
        dom->free_head = dom->nodes[idx].next_sibling;
        dom->free_count--;
    }
    else if (dom->node_count < NK_DOM_MAX_NODES)
    {
        idx = dom->node_count++;
    }
    else
    {
        return false;
    }
    nk_dnode_t *n = &dom->nodes[idx];
    n->tag = tag;
    n->parent = parent;
    n->first_child = NK_NODE_NONE;
    n->last_child = NK_NODE_NONE;
    n->next_sibling = NK_NODE_NONE;
    n->text.off = 0;
    n->text.len = 0;
    n->attr_first = attr_first;
    n->attr_count = attr_count;
    *out = idx;
    if (parent == NK_NODE_NONE)
    {
        return true;
    }
    nk_dnode_t *p = &dom->nodes[parent];
    if (p->last_child == NK_NODE_NONE)
    {
        p->first_child = idx;
    }
    else
    {
        dom->nodes[p->last_child].next_sibling = idx;
    }
    p->last_child = idx;
    return true;
}

static nk_node_t top_node(const dom_parser_t *ps)
{
    return ps->open[ps->depth - 1].node;
}

static bool push_open(dom_parser_t *ps, nk_node_t node, size_t name_off, size_t name_len)
{
    if (ps->depth >= DOM_STACK_MAX)
    {
        return false;
    }
    ps->open[ps->depth].node = node;
    ps->open[ps->depth].name_off = name_off;
    ps->open[ps->depth].name_len = name_len;
    ps->depth++;
    return true;
}

static dom_kind_t classify(const char *s, size_t n, nk_tag_t *tag)
{
    for (size_t i = 0; i < sizeof(tag_map) / sizeof(tag_map[0]); i++)
    {
        if (name_eq(s, n, tag_map[i].name, strlen(tag_map[i].name), true))
        {
            *tag = tag_map[i].tag;
            return tag_map[i].kind;
        }
    }
    *tag = NK_TAG_UNKNOWN;
    return KIND_NODE;
}

static bool add_attr(dom_parser_t *ps, size_t nb, size_t ne, size_t vb, size_t ve)
{
    nk_dom_t *dom = ps->dom;
    if (dom->attr_count >= NK_DOM_MAX_ATTRS)
    {
        return false;
    }
    nk_attr_t *a = &dom->attrs[dom->attr_count];
    bool sig = false;
    if (!pool_lower(dom, ps->src, nb, ne, &a->name))
    {
        return false;
    }
    if (!pool_decode(dom, ps->src, vb, ve, false, &sig, &a->value))
    {
        return false;
    }
    dom->attr_count++;
    return true;
}

/* Parses attributes up to and including '>' (or end of input). Stops
   early only on capacity overflow. */
static bool parse_attrs(dom_parser_t *ps, bool *self_close)
{
    const char *s = ps->src;
    size_t len = ps->len;
    *self_close = false;

    for (;;)
    {
        while (ps->pos < len && is_space(s[ps->pos]))
        {
            ps->pos++;
        }
        if (ps->pos >= len)
        {
            return true;
        }

        char c = s[ps->pos];
        if (c == '>')
        {
            ps->pos++;
            return true;
        }
        if (c == '/')
        {
            ps->pos++;
            if (ps->pos < len && s[ps->pos] == '>')
            {
                *self_close = true;
                ps->pos++;
                return true;
            }
            continue;
        }

        size_t nb = ps->pos;
        while (ps->pos < len && !is_space(s[ps->pos]) && s[ps->pos] != '=' &&
               s[ps->pos] != '>' && s[ps->pos] != '/')
        {
            ps->pos++;
        }
        size_t ne = ps->pos;
        if (ne == nb)
        {
            /* Stray '=' with no name: skip it so the loop makes progress. */
            ps->pos++;
            continue;
        }

        while (ps->pos < len && is_space(s[ps->pos]))
        {
            ps->pos++;
        }

        size_t vb = ps->pos;
        size_t ve = ps->pos;
        if (ps->pos < len && s[ps->pos] == '=')
        {
            ps->pos++;
            while (ps->pos < len && is_space(s[ps->pos]))
            {
                ps->pos++;
            }
            if (ps->pos < len && (s[ps->pos] == '"' || s[ps->pos] == '\''))
            {
                char q = s[ps->pos++];
                vb = ps->pos;
                while (ps->pos < len && s[ps->pos] != q)
                {
                    ps->pos++;
                }
                ve = ps->pos;
                if (ps->pos < len)
                {
                    ps->pos++;
                }
            }
            else
            {
                vb = ps->pos;
                while (ps->pos < len && !is_space(s[ps->pos]) && s[ps->pos] != '>')
                {
                    ps->pos++;
                }
                ve = ps->pos;
            }
        }

        if (!add_attr(ps, nb, ne, vb, ve))
        {
            return false;
        }
    }
}

/* Start tag at ps->pos (which is '<'). */
static bool parse_open(dom_parser_t *ps)
{
    nk_dom_t *dom = ps->dom;
    const char *s = ps->src;
    size_t len = ps->len;

    size_t nb = ps->pos + 1;
    size_t ne = nb;
    while (ne < len && is_name_char(s[ne]))
    {
        ne++;
    }
    ps->pos = ne;

    nk_tag_t tag = NK_TAG_UNKNOWN;
    dom_kind_t kind = classify(s + nb, ne - nb, &tag);

    uint32_t attr_save = dom->attr_count;
    uint32_t pool_save = dom->pool_used;
    bool self_close = false;
    if (!parse_attrs(ps, &self_close))
    {
        return false;
    }

    nk_node_t parent = top_node(ps);
    if (kind == KIND_IGNORED || kind == KIND_TRANSPARENT || kind == KIND_VOID)
    {
        /* Their attributes are not kept, so roll the storage back. */
        dom->attr_count = attr_save;
        dom->pool_used = pool_save;
        if (kind == KIND_TRANSPARENT && !self_close)
        {
            return push_open(ps, parent, nb, ne - nb);
        }
        return true;
    }

    uint32_t attr_count = dom->attr_count - attr_save;
    nk_node_t node = NK_NODE_NONE;

    if (kind == KIND_VOID_NODE)
    {
        return node_new(dom, tag, parent, attr_save, attr_count, &node);
    }

    if (kind == KIND_STYLE)
    {
        if (!node_new(dom, tag, parent, attr_save, attr_count, &node))
        {
            return false;
        }
        if (self_close)
        {
            return true;
        }
        /* Body is raw text up to the matching "</style" / "</script" / "</textarea", not parsed for tags.
           A textarea drops one leading newline, as in HTML. */
        size_t cb = ps->pos;
        size_t ce = find_raw_end(s, len, cb, tag == NK_TAG_SCRIPT ? "script" : (tag == NK_TAG_TEXTAREA ? "textarea" : (tag == NK_TAG_SVG ? "svg" : tag == NK_TAG_TITLE ? "title" : "style")));
        size_t tb = cb;
        if (tag == NK_TAG_TEXTAREA && tb < ce && s[tb] == '\r') { tb++; }
        if (tag == NK_TAG_TEXTAREA && tb < ce && s[tb] == '\n') { tb++; }
        if (!pool_raw(dom, s, tb, ce, &dom->nodes[node].text))
        {
            return false;
        }
        ps->pos = find_char(s, len, ce, '>');
        ps->pos = (ps->pos < len) ? ps->pos + 1 : len;
        return true;
    }

    if (!node_new(dom, tag, parent, attr_save, attr_count, &node))
    {
        return false;
    }
    if (self_close)
    {
        return true;
    }
    return push_open(ps, node, nb, ne - nb);
}

/* End tag at ps->pos (which is "</"). Pops to the nearest matching open
   element; a closer with no match is ignored. */
static void parse_close(dom_parser_t *ps)
{
    const char *s = ps->src;
    size_t len = ps->len;

    size_t nb = ps->pos + 2;
    size_t ne = nb;
    while (ne < len && is_name_char(s[ne]))
    {
        ne++;
    }
    size_t gt = find_char(s, len, ne, '>');
    ps->pos = (gt < len) ? gt + 1 : len;

    if (ne == nb)
    {
        return;
    }
    /* Index 0 is the document root and is never closed by a tag. */
    for (uint32_t i = ps->depth; i > 1; i--)
    {
        const dom_open_t *o = &ps->open[i - 1];
        if (name_eq(s + o->name_off, o->name_len, s + nb, ne - nb, true))
        {
            ps->depth = i - 1;
            return;
        }
    }
}

/* "<!--...-->" comment or "<!DOCTYPE ...>" declaration, both skipped. */
static void parse_bang(dom_parser_t *ps)
{
    const char *s = ps->src;
    size_t len = ps->len;

    if (ps->pos + 3 < len && s[ps->pos + 2] == '-' && s[ps->pos + 3] == '-')
    {
        size_t i = ps->pos + 4;
        while (i + 3 <= len && !(s[i] == '-' && s[i + 1] == '-' && s[i + 2] == '>'))
        {
            i++;
        }
        ps->pos = (i + 3 <= len) ? i + 3 : len;
        return;
    }

    size_t gt = find_char(s, len, ps->pos, '>');
    ps->pos = (gt < len) ? gt + 1 : len;
}

/* Text run from ps->pos up to the next tag start. Whitespace-only runs
   are dropped. */
static bool parse_text(dom_parser_t *ps)
{
    nk_dom_t *dom = ps->dom;
    const char *s = ps->src;
    size_t len = ps->len;

    size_t b = ps->pos;
    size_t e = b + 1;
    while (e < len && !(s[e] == '<' && e + 1 < len &&
                        (is_alpha(s[e + 1]) || s[e + 1] == '/' || s[e + 1] == '!')))
    {
        e++;
    }
    ps->pos = e;

    uint32_t save = dom->pool_used;
    bool sig = false;
    nk_str_t text;
    if (!pool_decode(dom, s, b, e, true, &sig, &text))
    {
        return false;
    }
    if (!sig)
    {
        dom->pool_used = save;
        return true;
    }

    nk_node_t node = NK_NODE_NONE;
    if (!node_new(dom, NK_TAG_TEXT, top_node(ps), dom->attr_count, 0, &node))
    {
        return false;
    }
    dom->nodes[node].text = text;
    return true;
}

/***************************************************************
** MARK: PUBLIC FUNCTIONS
***************************************************************/

void nk_dom_init(nk_dom_t *dom)
{
    if (!dom)
    {
        return;
    }
    nk_dnode_t *root = &dom->nodes[0];
    root->tag = NK_TAG_ROOT;
    root->parent = NK_NODE_NONE;
    root->first_child = NK_NODE_NONE;
    root->last_child = NK_NODE_NONE;
    root->next_sibling = NK_NODE_NONE;
    root->text.off = 0;
    root->text.len = 0;
    root->attr_first = 0;
    root->attr_count = 0;

    dom->node_count = 1;
    dom->free_head = NK_NODE_NONE;
    dom->free_count = 0;
    dom->attr_count = 0;
    /* Offset 0 holds an empty string so {0,0} is a valid, empty nk_str_t. */
    dom->pool[0] = '\0';
    dom->pool_used = 1;
}

const char *nk_dom_str(const nk_dom_t *dom, nk_str_t s)
{
    if (!dom || s.off >= NK_DOM_POOL_SIZE)
    {
        return "";
    }
    return dom->pool + s.off;
}

const char *nk_dom_attr(const nk_dom_t *dom, nk_node_t node, const char *name)
{
    if (!dom || !name || node >= dom->node_count)
    {
        return NULL;
    }
    const nk_dnode_t *n = &dom->nodes[node];
    if (n->attr_first + n->attr_count > dom->attr_count)
    {
        return NULL;
    }
    for (uint32_t i = 0; i < n->attr_count; i++)
    {
        const nk_attr_t *a = &dom->attrs[n->attr_first + i];
        if (strcmp(nk_dom_str(dom, a->name), name) == 0)
        {
            return nk_dom_str(dom, a->value);
        }
    }
    return NULL;
}

bool nk_dom_has_class(const nk_dom_t *dom, nk_node_t node, const char *cls)
{
    const char *v = nk_dom_attr(dom, node, "class");
    if (!v || !cls)
    {
        return false;
    }
    size_t cn = strlen(cls);
    if (cn == 0)
    {
        return false;
    }

    const char *p = v;
    while (*p)
    {
        while (*p && is_space(*p))
        {
            p++;
        }
        const char *w = p;
        while (*p && !is_space(*p))
        {
            p++;
        }
        if ((size_t)(p - w) == cn && memcmp(w, cls, cn) == 0)
        {
            return true;
        }
    }
    return false;
}

bool nk_html_parse(nk_dom_t *dom, const char *src, size_t len)
{
    return nk_html_parse_into(dom, 0, src, len);
}

bool nk_html_parse_into(nk_dom_t *dom, nk_node_t parent, const char *src, size_t len)
{
    if (!dom || parent >= dom->node_count)
    {
        return false;
    }
    if (!src)
    {
        len = 0;
    }

    dom_parser_t ps;
    ps.dom = dom;
    ps.src = src;
    ps.len = len;
    ps.pos = 0;
    ps.depth = 1;
    ps.open[0].node = parent;
    ps.open[0].name_off = 0;
    ps.open[0].name_len = 0;

    while (ps.pos < len)
    {
        size_t pos = ps.pos;
        bool is_tag = src[pos] == '<' && pos + 1 < len &&
                      (is_alpha(src[pos + 1]) || src[pos + 1] == '/' || src[pos + 1] == '!');

        if (!is_tag)
        {
            if (!parse_text(&ps))
            {
                return false;
            }
        }
        else if (src[pos + 1] == '!')
        {
            parse_bang(&ps);
        }
        else if (src[pos + 1] == '/')
        {
            parse_close(&ps);
        }
        else if (!parse_open(&ps))
        {
            return false;
        }
    }
    return true;
}

/* ---- Mutation (used by the JS bridge). Strings live in the append-only pool;
   a replacement that fits the old slot is written in place so repeated edits
   (a counter label) do not eat the pool. ---- */

/* Store s[0..n) as a NUL-terminated pool string, reusing `old` when it fits. */
static bool pool_store(nk_dom_t *dom, nk_str_t *slot, const char *s, size_t n)
{
    if (slot->off != 0 && n <= slot->len)
    {
        memcpy(dom->pool + slot->off, s, n);
        dom->pool[slot->off + n] = '\0';
        slot->len = (uint32_t)n;
        return true;
    }
    if (dom->pool_used + n + 2 > NK_DOM_POOL_SIZE)
    {
        return false;
    }
    slot->off = dom->pool_used;
    slot->len = (uint32_t)n;
    memcpy(dom->pool + dom->pool_used, s, n);
    dom->pool_used += (uint32_t)n;
    dom->pool[dom->pool_used++] = '\0';
    return true;
}

bool nk_dom_set_text(nk_dom_t *dom, nk_node_t el, const char *utf8)
{
    if (!dom || el >= dom->node_count || !utf8)
    {
        return false;
    }
    nk_dnode_t *n = &dom->nodes[el];
    size_t len = strlen(utf8);
    if (n->tag == NK_TAG_TEXT || n->tag == NK_TAG_STYLE || n->tag == NK_TAG_SCRIPT || n->tag == NK_TAG_SVG || n->tag == NK_TAG_TITLE)
    {
        return pool_store(dom, &n->text, utf8, len);
    }
    /* Element: reuse a lone text child, otherwise detach all children and add one. */
    nk_node_t c = n->first_child;
    if (c != NK_NODE_NONE && c == n->last_child && dom->nodes[c].tag == NK_TAG_TEXT)
    {
        return pool_store(dom, &dom->nodes[c].text, utf8, len);
    }
    if (len == 0 && c == NK_NODE_NONE)
    {
        return true;
    }
    nk_node_t t = NK_NODE_NONE;
    if (len)
    {
        nk_str_t slot = {0, 0};
        if (dom->node_count >= NK_DOM_MAX_NODES || !pool_store(dom, &slot, utf8, len))
        {
            return false;
        }
        nk_dom_clear(dom, el);
        node_new(dom, NK_TAG_TEXT, el, dom->attr_count, 0, &t);
        dom->nodes[t].text = slot;
        return true;
    }
    nk_dom_clear(dom, el);
    return true;
}

bool nk_dom_set_attr(nk_dom_t *dom, nk_node_t el, const char *name, const char *value)
{
    if (!dom || el >= dom->node_count || !name || !name[0])
    {
        return false;
    }
    nk_dnode_t *n = &dom->nodes[el];
    size_t vl = value ? strlen(value) : 0;
    for (uint32_t i = 0; i < n->attr_count; i++)
    {
        nk_attr_t *a = &dom->attrs[n->attr_first + i];
        if (strcmp(nk_dom_str(dom, a->name), name) != 0)
        {
            continue;
        }
        if (!value)
        {
            for (uint32_t j = i + 1; j < n->attr_count; j++)
            {
                dom->attrs[n->attr_first + j - 1] = dom->attrs[n->attr_first + j];
            }
            n->attr_count--;
            return true;
        }
        return pool_store(dom, &a->value, value, vl);
    }
    if (!value)
    {
        return true;
    }
    /* New attribute: a node's attributes are contiguous, so move them to the end. */
    if (dom->attr_count + n->attr_count + 1 > NK_DOM_MAX_ATTRS && n->attr_first + n->attr_count != dom->attr_count)
    {
        return false;
    }
    nk_str_t nm = {0, 0}, vs = {0, 0};
    if (!pool_store(dom, &nm, name, strlen(name)) || !pool_store(dom, &vs, value, vl))
    {
        return false;
    }
    if (n->attr_first + n->attr_count != dom->attr_count)
    {
        for (uint32_t i = 0; i < n->attr_count; i++)
        {
            dom->attrs[dom->attr_count + i] = dom->attrs[n->attr_first + i];
        }
        n->attr_first = dom->attr_count;
        dom->attr_count += n->attr_count;
    }
    if (dom->attr_count >= NK_DOM_MAX_ATTRS)
    {
        return false;
    }
    dom->attrs[dom->attr_count].name = nm;
    dom->attrs[dom->attr_count].value = vs;
    dom->attr_count++;
    n->attr_count++;
    return true;
}

/* ---- Tree editing for the JS bridge (createElement/appendChild/innerHTML...). Nodes never
   move in memory: an edit relinks indices. Detached nodes stay allocated until nk_dom_gc
   finds them unreachable and unpinned. ---- */

nk_tag_t nk_dom_tag_for_name(const char *name)
{
    nk_tag_t tag = NK_TAG_UNKNOWN;
    dom_kind_t kind = classify(name, strlen(name), &tag);
    return (kind == KIND_NODE || kind == KIND_STYLE || kind == KIND_VOID_NODE) ? tag : NK_TAG_UNKNOWN;
}

bool nk_dom_create(nk_dom_t *dom, nk_tag_t tag, nk_node_t *out)
{
    return dom && node_new(dom, tag, NK_NODE_NONE, dom->attr_count, 0, out);
}

void nk_dom_detach(nk_dom_t *dom, nk_node_t child)
{
    if (!dom || child == 0 || child >= dom->node_count)
    {
        return;
    }
    nk_dnode_t *c = &dom->nodes[child];
    nk_node_t parent = c->parent;
    if (parent == NK_NODE_NONE)
    {
        c->next_sibling = NK_NODE_NONE;
        return;
    }
    nk_dnode_t *p = &dom->nodes[parent];
    nk_node_t prev = NK_NODE_NONE;
    for (nk_node_t k = p->first_child; k != NK_NODE_NONE && k != child; k = dom->nodes[k].next_sibling)
    {
        prev = k;
    }
    if (prev == NK_NODE_NONE)
    {
        p->first_child = c->next_sibling;
    }
    else
    {
        dom->nodes[prev].next_sibling = c->next_sibling;
    }
    if (p->last_child == child)
    {
        p->last_child = prev;
    }
    c->parent = NK_NODE_NONE;
    c->next_sibling = NK_NODE_NONE;
}

void nk_dom_clear(nk_dom_t *dom, nk_node_t el)
{
    if (!dom || el >= dom->node_count)
    {
        return;
    }
    nk_node_t c = dom->nodes[el].first_child;
    while (c != NK_NODE_NONE)
    {
        nk_node_t next = dom->nodes[c].next_sibling;
        dom->nodes[c].parent = NK_NODE_NONE;
        dom->nodes[c].next_sibling = NK_NODE_NONE;
        c = next;
    }
    dom->nodes[el].first_child = dom->nodes[el].last_child = NK_NODE_NONE;
}

bool nk_dom_contains(const nk_dom_t *dom, nk_node_t anc, nk_node_t n)
{
    for (; n != NK_NODE_NONE && n < dom->node_count; n = dom->nodes[n].parent)
    {
        if (n == anc)
        {
            return true;
        }
    }
    return false;
}

bool nk_dom_insert(nk_dom_t *dom, nk_node_t parent, nk_node_t child, nk_node_t ref)
{
    if (!dom || parent >= dom->node_count || child == 0 || child >= dom->node_count ||
        dom->nodes[child].tag == NK_TAG_FREE || nk_dom_contains(dom, child, parent))
    {
        return false;
    }
    if (ref == child)
    {
        ref = dom->nodes[child].next_sibling;
    }
    if (ref != NK_NODE_NONE && (ref >= dom->node_count || dom->nodes[ref].parent != parent))
    {
        return false;
    }
    nk_dom_detach(dom, child);
    nk_dnode_t *p = &dom->nodes[parent];
    nk_dnode_t *c = &dom->nodes[child];
    c->parent = parent;
    if (ref == NK_NODE_NONE)
    {
        c->next_sibling = NK_NODE_NONE;
        if (p->last_child == NK_NODE_NONE)
        {
            p->first_child = child;
        }
        else
        {
            dom->nodes[p->last_child].next_sibling = child;
        }
        p->last_child = child;
        return true;
    }
    c->next_sibling = ref;
    if (p->first_child == ref)
    {
        p->first_child = child;
        return true;
    }
    for (nk_node_t k = p->first_child; k != NK_NODE_NONE; k = dom->nodes[k].next_sibling)
    {
        if (dom->nodes[k].next_sibling == ref)
        {
            dom->nodes[k].next_sibling = child;
            break;
        }
    }
    return true;
}

bool nk_dom_set_html(nk_dom_t *dom, nk_node_t el, const char *src, size_t len)
{
    if (!dom || el >= dom->node_count)
    {
        return false;
    }
    nk_dom_clear(dom, el);
    return nk_html_parse_into(dom, el, src, len);
}

nk_node_t nk_dom_next(const nk_dom_t *dom, nk_node_t n, nk_node_t top)
{
    if (dom->nodes[n].first_child != NK_NODE_NONE)
    {
        return dom->nodes[n].first_child;
    }
    while (n != top && n != NK_NODE_NONE)
    {
        if (dom->nodes[n].next_sibling != NK_NODE_NONE)
        {
            return dom->nodes[n].next_sibling;
        }
        n = dom->nodes[n].parent;
    }
    return NK_NODE_NONE;
}

bool nk_dom_attached(const nk_dom_t *dom, nk_node_t n)
{
    return nk_dom_contains(dom, 0, n);
}

/* Scratch for compaction; static so the DOM keeps its no-allocation rule. */
static uint8_t g_mark[NK_DOM_MAX_NODES];
static char g_pool2[NK_DOM_POOL_SIZE];
static nk_attr_t g_attrs2[NK_DOM_MAX_ATTRS];

static void gc_mark_tree(const nk_dom_t *dom, nk_node_t top)
{
    for (nk_node_t n = top; n != NK_NODE_NONE; n = nk_dom_next(dom, n, top))
    {
        g_mark[n] = 1;
    }
}

uint32_t nk_dom_gc(nk_dom_t *dom, const uint8_t *keep)
{
    if (!dom)
    {
        return 0;
    }
    memset(g_mark, 0, dom->node_count);
    gc_mark_tree(dom, 0);
    for (nk_node_t n = 1; keep && n < dom->node_count; n++)
    {
        if (keep[n] && !g_mark[n] && dom->nodes[n].tag != NK_TAG_FREE)
        {
            /* A held node keeps its whole detached tree: JS can walk to any of it. */
            nk_node_t top = n;
            while (dom->nodes[top].parent != NK_NODE_NONE)
            {
                top = dom->nodes[top].parent;
            }
            gc_mark_tree(dom, top);
        }
    }
    uint32_t freed = 0;
    for (nk_node_t n = 1; n < dom->node_count; n++)
    {
        nk_dnode_t *d = &dom->nodes[n];
        if (g_mark[n] || d->tag == NK_TAG_FREE)
        {
            continue;
        }
        memset(d, 0, sizeof *d);
        d->tag = NK_TAG_FREE;
        d->parent = d->first_child = d->last_child = NK_NODE_NONE;
        d->next_sibling = dom->free_head;
        dom->free_head = n;
        dom->free_count++;
        freed++;
    }

    /* Compact strings and attributes of the live nodes. */
    uint32_t used = 1, na = 0;
    g_pool2[0] = '\0';
    for (nk_node_t n = 0; n < dom->node_count; n++)
    {
        nk_dnode_t *d = &dom->nodes[n];
        if (d->tag == NK_TAG_FREE)
        {
            continue;
        }
        if (d->text.off != 0)
        {
            memcpy(g_pool2 + used, dom->pool + d->text.off, d->text.len + 1);
            d->text.off = used;
            used += d->text.len + 1;
        }
        uint32_t first = na;
        for (uint32_t i = 0; i < d->attr_count; i++)
        {
            nk_attr_t a = dom->attrs[d->attr_first + i];
            nk_str_t *ss[2] = { &a.name, &a.value };
            for (int k = 0; k < 2; k++)
            {
                if (ss[k]->off != 0)
                {
                    memcpy(g_pool2 + used, dom->pool + ss[k]->off, ss[k]->len + 1);
                    ss[k]->off = used;
                    used += ss[k]->len + 1;
                }
            }
            g_attrs2[na++] = a;
        }
        d->attr_first = first;
    }
    memcpy(dom->pool, g_pool2, used);
    dom->pool_used = used;
    memcpy(dom->attrs, g_attrs2, na * sizeof(nk_attr_t));
    dom->attr_count = na;
    return freed;
}
