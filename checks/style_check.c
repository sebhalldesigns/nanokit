/***************************************************************
**
** Nanokit Check Program
**
** File         :  style_check.c
** Module       :  style
** Author       :  SH
** Created      :  2026-12-06 (YYYY-MM-DD)
** License      :  MIT
** Description  :  One-off check for selector matching, cascade, inheritance
**                 and font-size. Returns nonzero on failure.
**
***************************************************************/

/***************************************************************
** MARK: INCLUDES
***************************************************************/

#include <css/css.h>
#include <style/style.h>
#include <stdio.h>
#include <string.h>
/***************************************************************
** MARK: CONSTANTS & MACROS
***************************************************************/

#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); g_fails++; } } while (0)
#define HOVER_HTML "<div id=\"hv\" class=\"h\"><span id=\"hs\">x</span></div>"

/***************************************************************
** MARK: TYPEDEFS
***************************************************************/

/***************************************************************
** MARK: STATIC VARIABLES
***************************************************************/

static nk_dom_t g_dom;   /* static: too big for the stack */
static nk_sheet_t g_sheet;
static nk_style_t g_st[NK_DOM_MAX_NODES];
static uint32_t g_ua; static int g_fails = 0;

/***************************************************************
** MARK: STATIC FUNCTION DEFS
***************************************************************/

static void build(const char *html, const char *css, nk_node_t hover)
{
    nk_sheet_init(&g_sheet);
    nk_css_parse(&g_sheet, nk_ua_css, strlen(nk_ua_css));
    g_ua = g_sheet.rule_count;
    nk_css_parse(&g_sheet, css, strlen(css));
    nk_dom_init(&g_dom);
    nk_html_parse(&g_dom, html, strlen(html));
    nk_style_resolve(&g_dom, &g_sheet, g_ua, hover, NK_NODE_NONE, g_st);
}

static nk_node_t by_id(const char *id)
{
    for (nk_node_t n = 0; n < g_dom.node_count; n++)
    {
        const char *v = nk_dom_attr(&g_dom, n, "id");
        if (v && strcmp(v, id) == 0)
        {
            return n;
        }
    }
    return NK_NODE_NONE;
}

static uint32_t color_of(const char *id, nk_prop_t p)
{
    nk_node_t n = by_id(id);
    return n == NK_NODE_NONE ? 0xDEADBEEFu : g_st[n].v[p].rgba;
}

static float px_of(const char *id)
{
    nk_node_t n = by_id(id);
    return n == NK_NODE_NONE ? -1.0f : g_st[n].v[NK_PROP_FONT_SIZE].num;
}


/***************************************************************
** MARK: PUBLIC FUNCTIONS
***************************************************************/

int main(void)
{
    /* Specificity beats order (#a is first and still wins); order breaks ties. */
    build("<div id=\"a\" class=\"k\"></div>", "#a{color:#ff0000} .k{color:#00ff00}", NK_NODE_NONE);
    CHECK(color_of("a", NK_PROP_COLOR) == 0xFF0000FFu);
    build("<div id=\"a\" class=\"k\"></div>", ".k{color:#ff0000} .k{color:#00ff00}", NK_NODE_NONE);
    CHECK(color_of("a", NK_PROP_COLOR) == 0x00FF00FFu);

    /* UA loses to author even at lower specificity (UA button:hover beats button). */
    build("<button id=\"b\">x</button>", "button{background-color:#00ff00}", 2);
    CHECK(color_of("b", NK_PROP_BACKGROUND_COLOR) == 0x00FF00FFu);

    /* Inline style beats an id rule. */
    build("<div id=\"i\" style=\"color:#0000ff\"></div>", "#i{color:#ff0000}", NK_NODE_NONE);
    CHECK(color_of("i", NK_PROP_COLOR) == 0x0000FFFFu);

    /* Child combinator: direct parent only; descendant reaches through. */
    build("<div class=\"a\"><span id=\"s1\">x</span><div><span id=\"s2\">y</span></div></div>",
          ".a > span{color:#ff0000} .a span{background-color:#0000ff}", NK_NODE_NONE);
    CHECK(color_of("s1", NK_PROP_COLOR) == 0xFF0000FFu);
    CHECK(color_of("s2", NK_PROP_COLOR) == 0x000000FFu);
    CHECK(color_of("s2", NK_PROP_BACKGROUND_COLOR) == 0x0000FFFFu);

    /* Inheritance of color and font-size; text nodes inherit too. */
    build("<div id=\"p\" style=\"color:#00ff00;font-size:20px\"><p id=\"q\"><span id=\"r\">t</span></p></div>",
          "", NK_NODE_NONE);
    CHECK(color_of("r", NK_PROP_COLOR) == 0x00FF00FFu);
    CHECK(px_of("r") == 20.0f);
    {
        nk_node_t tn = g_dom.nodes[by_id("r")].first_child;
        CHECK(tn != NK_NODE_NONE && g_dom.nodes[tn].tag == NK_TAG_TEXT);
        CHECK(g_st[tn].v[NK_PROP_COLOR].rgba == 0x00FF00FFu);
        CHECK(g_st[tn].v[NK_PROP_FONT_SIZE].num == 20.0f);
    }

    /* rem vs 16px root; em and % vs parent size (all exact in float). */
    build("<div id=\"e0\" style=\"font-size:1rem\"></div>"
          "<div id=\"e1\" style=\"font-size:2rem\"><div id=\"e2\" style=\"font-size:1.5em\">"
          "<span id=\"e3\" style=\"font-size:50%\">x</span></div></div>",
          "", NK_NODE_NONE);
    CHECK(px_of("e0") == 16.0f && px_of("e1") == 32.0f);
    CHECK(px_of("e2") == 48.0f && px_of("e3") == 24.0f);

    /* :hover on an ancestor of the hovered span (node 2), and not without hover. */
    build(HOVER_HTML, ".h:hover{background-color:#00ff00}", 2);
    CHECK(color_of("hv", NK_PROP_BACKGROUND_COLOR) == 0x00FF00FFu);
    build(HOVER_HTML, ".h:hover{background-color:#00ff00}", NK_NODE_NONE);
    CHECK(color_of("hv", NK_PROP_BACKGROUND_COLOR) != 0x00FF00FFu);

    /* body{} styles the root (html/body map to NK_TAG_ROOT); inherits down. */
    build("<div id=\"n\"><p><span id=\"x\">t</span></p></div>", "body{color:#ff00ff}", NK_NODE_NONE);
    CHECK(g_st[0].v[NK_PROP_COLOR].rgba == 0xFF00FFFFu && color_of("n", NK_PROP_COLOR) == 0xFF00FFFFu);
    CHECK(color_of("x", NK_PROP_COLOR) == 0xFF00FFFFu);

    if (g_fails)
    {
        printf("style_check: %d failure(s)\n", g_fails);
        return 1;
    }
    printf("style_check: all passed\n");
    return 0;
}
