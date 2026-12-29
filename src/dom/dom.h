/***************************************************************
**
** Nanokit Header File
**
** File         :  dom.h
** Module       :  dom
** Author       :  SH
** Created      :  2026-12-06 (YYYY-MM-DD)
** License      :  MIT
** Description  :  Nanokit flat DOM + HTML parser interface
**
***************************************************************/

#ifndef DOM_H
#define DOM_H

#ifdef __cplusplus
extern "C" {
#endif

/***************************************************************
** MARK: INCLUDES
***************************************************************/

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/***************************************************************
** MARK: CONSTANTS & MACROS
***************************************************************/

#define NK_DOM_MAX_NODES 4096
#define NK_DOM_MAX_ATTRS 8192
#define NK_DOM_POOL_SIZE (256 * 1024)
#define NK_NODE_NONE     UINT32_MAX

/***************************************************************
** MARK: TYPEDEFS
***************************************************************/

typedef uint32_t nk_node_t;

/* Offset+length into dom->pool. Every string in the pool is also NUL
   terminated, so nk_dom_str() can hand out a C string. */
typedef struct
{
    uint32_t off;
    uint32_t len;
} nk_str_t;

typedef enum
{
    NK_TAG_ROOT,    /* node 0: synthetic document root */
    NK_TAG_DIV,
    NK_TAG_P,
    NK_TAG_SPAN,
    NK_TAG_BUTTON,
    NK_TAG_STYLE,   /* text = raw stylesheet source */
    NK_TAG_LINK,    /* <link rel=stylesheet href=...>; attributes kept */
    NK_TAG_TEXT,    /* text = whitespace-collapsed content (entities decoded) */
    NK_TAG_UNKNOWN, /* behaves as div */
    NK_TAG_SCRIPT,  /* text = raw script source; attributes kept (src) */
    NK_TAG_CANVAS,  /* host-rendered viewport (see nk_canvas_*) */
    NK_TAG_INPUT,   /* <input type=text|password>: void, value in attributes/edit state */
    NK_TAG_TEXTAREA,/* text = raw initial value (like STYLE); edited value in edit state */
    NK_TAG_SVG,     /* text = raw markup inside <svg ...></svg>, drawn by render/svg.c; not elements */
    NK_TAG_TITLE,   /* the page's name: never drawn */
    NK_TAG_IMG,     /* <img src=...>: void, a picture from the resources */
    NK_TAG_FREE     /* recycled slot (on the free list, linked by next_sibling) */
} nk_tag_t;

typedef struct
{
    nk_str_t name;  /* lower-cased */
    nk_str_t value; /* entities decoded */
} nk_attr_t;

typedef struct
{
    nk_tag_t tag;
    nk_node_t parent;
    nk_node_t first_child;
    nk_node_t last_child;
    nk_node_t next_sibling;
    nk_str_t text;          /* TEXT and STYLE nodes only */
    uint32_t attr_first;    /* index into dom->attrs */
    uint32_t attr_count;
} nk_dnode_t;

/* Fixed capacity, no allocation. Caller owns it (usually a static). */
typedef struct
{
    nk_dnode_t nodes[NK_DOM_MAX_NODES];
    uint32_t node_count;    /* slots in use, including free-listed ones */
    nk_node_t free_head;    /* free list of recycled slots (NK_TAG_FREE) */
    uint32_t free_count;
    nk_attr_t attrs[NK_DOM_MAX_ATTRS];
    uint32_t attr_count;
    char pool[NK_DOM_POOL_SIZE];
    uint32_t pool_used;
} nk_dom_t;

/***************************************************************
** MARK: FUNCTION DEFS
***************************************************************/

/* Reset to just the root node (index 0). */
void nk_dom_init(nk_dom_t *dom);

/* NUL-terminated string from the pool. */
const char *nk_dom_str(const nk_dom_t *dom, nk_str_t s);

/* Value of attribute `name` (lowercase) or NULL. */
const char *nk_dom_attr(const nk_dom_t *dom, nk_node_t node, const char *name);

/* True if the node's class attribute contains the whole word `cls`. */
bool nk_dom_has_class(const nk_dom_t *dom, nk_node_t node, const char *cls);

/* Parse an HTML fragment/document into dom (appending under root).
   Returns false on capacity overflow (dom left valid but truncated). */
bool nk_html_parse(nk_dom_t *dom, const char *src, size_t len);

/* Mutation for the JS bridge. set_text: replaces an element's children by one text node
   (or a text/style/script node's own text). set_attr: adds/replaces `name` (lowercase);
   value NULL removes. Detached nodes get parent == NK_NODE_NONE. False on capacity overflow. */
bool nk_dom_set_text(nk_dom_t *dom, nk_node_t el, const char *utf8);
bool nk_dom_set_attr(nk_dom_t *dom, nk_node_t el, const char *name, const char *value);

/* Parse a fragment and append it under `parent`. */
bool nk_html_parse_into(nk_dom_t *dom, nk_node_t parent, const char *src, size_t len);

/* Tag for an element name (createElement): known tags, else NK_TAG_UNKNOWN. */
nk_tag_t nk_dom_tag_for_name(const char *name);
/* New detached node (parent NONE), reusing a freed slot when there is one. */
bool nk_dom_create(nk_dom_t *dom, nk_tag_t tag, nk_node_t *out);
/* Move `child` under `parent` before `ref` (NK_NODE_NONE = append). False if that would make a
   cycle, ref is not a child of parent, or child is the root / free. */
bool nk_dom_insert(nk_dom_t *dom, nk_node_t parent, nk_node_t child, nk_node_t ref);
void nk_dom_detach(nk_dom_t *dom, nk_node_t child);
void nk_dom_clear(nk_dom_t *dom, nk_node_t el);                    /* detach all children */
bool nk_dom_set_html(nk_dom_t *dom, nk_node_t el, const char *src, size_t len);   /* innerHTML = */
bool nk_dom_contains(const nk_dom_t *dom, nk_node_t anc, nk_node_t n);            /* inclusive */
bool nk_dom_attached(const nk_dom_t *dom, nk_node_t n);                           /* under the root */
/* Preorder successor of n within the subtree of `top` (document order), or NONE. */
nk_node_t nk_dom_next(const nk_dom_t *dom, nk_node_t n, nk_node_t top);
/* Free every node that is neither attached nor in the detached tree of a node with keep[n] != 0
   (keep may be NULL), then compact strings and attributes. Returns the number freed.
   Invalidates pointers from nk_dom_str/nk_dom_attr. */
uint32_t nk_dom_gc(nk_dom_t *dom, const uint8_t *keep);

#ifdef __cplusplus
}
#endif

#endif /* DOM_H */
