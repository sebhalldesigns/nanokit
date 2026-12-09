/* One-off check for the nanokit HTML parser. Not part of `all`:
   build with --target html_check and run it. Exit code is nonzero on failure. */
#include <dom/dom.h>

#include <stdio.h>
#include <string.h>

#define CHECK(c)                                                       \
    do                                                                 \
    {                                                                  \
        if (!(c))                                                      \
        {                                                              \
            fprintf(stderr, "line %d failed: %s\n", __LINE__, #c);     \
            fails++;                                                   \
        }                                                              \
    } while (0)

/* Static: nk_dom_t is ~360 KB, too big for the stack. */
static nk_dom_t dom;
static char big[NK_DOM_POOL_SIZE + 1000];
static int fails;

static nk_node_t first_child(nk_node_t n)
{
    return dom.nodes[n].first_child;
}

static const char *text_of(nk_node_t n)
{
    return nk_dom_str(&dom, dom.nodes[n].text);
}

static bool attr_eq(nk_node_t n, const char *name, const char *val)
{
    const char *v = nk_dom_attr(&dom, n, name);
    return v && strcmp(v, val) == 0;
}

/* Every link must point inside the node array (or be NONE). */
static bool tree_ok(void)
{
    for (nk_node_t i = 0; i < dom.node_count; i++)
    {
        const nk_dnode_t *n = &dom.nodes[i];
        nk_node_t links[] = {n->parent, n->first_child, n->last_child, n->next_sibling};
        for (size_t k = 0; k < sizeof(links) / sizeof(links[0]); k++)
        {
            if (links[k] != NK_NODE_NONE && links[k] >= dom.node_count)
            {
                return false;
            }
        }
    }
    return true;
}

int main(void)
{
    /* Nesting, attributes, transparent tags, doctype and comments. */
    nk_dom_init(&dom);
    const char *doc = "<!DOCTYPE html><!-- hi --><html><body>"
                      "<div id=\"a\" class=\"x  y\"><p class='z' data-k=v>Hi <span>there</span></p>"
                      "<button disabled>Go</button></div></body></html>";
    CHECK(nk_html_parse(&dom, doc, strlen(doc)));
    nk_node_t div = first_child(0);
    CHECK(dom.nodes[div].tag == NK_TAG_DIV && dom.nodes[div].parent == 0);
    CHECK(attr_eq(div, "id", "a"));
    CHECK(nk_dom_has_class(&dom, div, "x") && nk_dom_has_class(&dom, div, "y"));
    CHECK(!nk_dom_has_class(&dom, div, "xy"));
    nk_node_t p = first_child(div);
    CHECK(dom.nodes[p].tag == NK_TAG_P);
    CHECK(attr_eq(p, "class", "z") && attr_eq(p, "data-k", "v"));
    nk_node_t hi = first_child(p);
    CHECK(dom.nodes[hi].tag == NK_TAG_TEXT && strcmp(text_of(hi), "Hi ") == 0);
    nk_node_t span = dom.nodes[hi].next_sibling;
    CHECK(dom.nodes[span].tag == NK_TAG_SPAN && dom.nodes[span].parent == p);
    CHECK(strcmp(text_of(first_child(span)), "there") == 0);
    nk_node_t btn = dom.nodes[p].next_sibling;
    CHECK(dom.nodes[btn].tag == NK_TAG_BUTTON && attr_eq(btn, "disabled", ""));
    CHECK(dom.node_count == 8);

    /* Entities: named, decimal, hex, nbsp (UTF-8 C2 A0), unknown stays literal. */
    nk_dom_init(&dom);
    const char *ent = "<span>&amp;&lt;&gt;&quot;&apos;&nbsp;&#65;&#x42;&#x20AC;&bogus;</span>";
    CHECK(nk_html_parse(&dom, ent, strlen(ent)));
    CHECK(strcmp(text_of(first_child(first_child(0))),
                 "&<>\"'\xC2\xA0"
                 "AB\xE2\x82\xAC"
                 "&bogus;") == 0);

    /* Whitespace: runs collapse, whitespace-only text nodes vanish. */
    nk_dom_init(&dom);
    const char *ws = "<div>  a \n\t b  </div><div> <p>x</p>\n\n</div>";
    CHECK(nk_html_parse(&dom, ws, strlen(ws)));
    CHECK(strcmp(text_of(first_child(first_child(0))), " a b ") == 0);
    nk_node_t d2 = dom.nodes[first_child(0)].next_sibling;
    CHECK(dom.nodes[first_child(d2)].tag == NK_TAG_P);
    CHECK(dom.nodes[first_child(d2)].next_sibling == NK_NODE_NONE);

    /* Style body is raw: no entity decoding, no tag parsing. */
    nk_dom_init(&dom);
    const char *css = "<style>p > .a { color: &amp; } <b>x</style><p>y</p>";
    CHECK(nk_html_parse(&dom, css, strlen(css)));
    nk_node_t st = first_child(0);
    CHECK(dom.nodes[st].tag == NK_TAG_STYLE);
    CHECK(strcmp(text_of(st), "p > .a { color: &amp; } <b>x") == 0);
    CHECK(dom.nodes[st].first_child == NK_NODE_NONE);
    CHECK(dom.nodes[dom.nodes[st].next_sibling].tag == NK_TAG_P);

    /* Garbage and truncated input: must return true and leave a valid tree. */
    static const char *junk[] = {
        "<div <<<>>> <p class=\"unterminated", "</nope></div></div>", "<!-- never closed",
        "<", "&&&;;;#x;&#99999999;&#0;", "<!", "<style>", "<img/><br>x</span>",
        "<title>T</title><meta charset=x><link rel=a></head>", "<a b=\"\' c=>d</a >",
    };
    for (size_t i = 0; i < sizeof(junk) / sizeof(junk[0]); i++)
    {
        nk_dom_init(&dom);
        CHECK(nk_html_parse(&dom, junk[i], strlen(junk[i])));
        CHECK(tree_ok());
    }

    /* Capacity: node overflow, nesting overflow and pool overflow return false. */
    nk_dom_init(&dom);
    static char nodes_src[(NK_DOM_MAX_NODES + 1000) * 4];
    for (size_t i = 0; i < sizeof(nodes_src); i += 4)
    {
        memcpy(nodes_src + i, "<b/>", 4);
    }
    CHECK(!nk_html_parse(&dom, nodes_src, sizeof(nodes_src)));
    CHECK(dom.node_count == NK_DOM_MAX_NODES && tree_ok());

    nk_dom_init(&dom);
    static char deep[300 * 5];
    for (size_t i = 0; i < sizeof(deep); i += 5)
    {
        memcpy(deep + i, "<div>", 5);
    }
    CHECK(!nk_html_parse(&dom, deep, sizeof(deep)));
    CHECK(tree_ok());

    nk_dom_init(&dom);
    memset(big, 'x', sizeof(big));
    CHECK(!nk_html_parse(&dom, big, sizeof(big)));
    CHECK(tree_ok());

    if (fails)
    {
        fprintf(stderr, "html_check: %d failure(s)\n", fails);
        return 1;
    }
    printf("html_check: all checks passed\n");
    return 0;
}
