/***************************************************************
**
** Nanokit Check Program
**
** File         :  css_check.c
** Module       :  css
** Author       :  SH
** Created      :  2026-12-06 (YYYY-MM-DD)
** License      :  MIT
** Description  :  One-off check for the CSS parser (selectors, shorthands,
**                 values, garbage tolerance). Returns nonzero on failure.
**
***************************************************************/

/***************************************************************
** MARK: INCLUDES
***************************************************************/

#include <css/css.h>

#include <stdio.h>
#include <string.h>

/***************************************************************
** MARK: CONSTANTS & MACROS
***************************************************************/

#define CHECK(c)                                                       \
    do                                                                 \
    {                                                                  \
        if (!(c))                                                      \
        {                                                              \
            printf("FAIL line %d: %s\n", __LINE__, #c);               \
            g_fails++;                                                 \
        }                                                              \
    } while (0)

/* Sheet is ~100 KB: keep it static, never on the stack. */
static nk_sheet_t g_sheet;
static int g_fails = 0;

/***************************************************************
** MARK: TYPEDEFS
***************************************************************/

/***************************************************************
** MARK: STATIC FUNCTION DEFS
***************************************************************/

static bool float_eq(float a, float b)
{
    return a - b < 1e-4f && b - a < 1e-4f;
}

static const nk_css_value_t *val(const nk_decl_t *d, uint32_t n, nk_prop_t p)
{
    for (uint32_t i = 0; i < n; i++)
    {
        if (d[i].prop == p)
        {
            return &d[i].value;
        }
    }
    return NULL;
}

static bool is(const nk_css_value_t *v, nk_unit_t u, float num)
{
    return v && v->unit == u && float_eq(v->num, num);
}

static uint32_t rgba_of(const nk_decl_t *d, uint32_t n, nk_prop_t p)
{
    const nk_css_value_t *v = val(d, n, p);
    return (v && v->unit == NK_UNIT_COLOR) ? v->rgba : 0xDEADBEEFu;
}

static uint32_t inl(const char *s, nk_decl_t *d)
{
    return nk_css_parse_inline(s, strlen(s), d, 16);
}

static void test_selectors(void)
{
    const char *css = "div.a.b#c:hover, p > span {color: red}  a b c {x:y}  *{width:1px}"
                      "  .k a:visited, #z{height:2px}";
    nk_sheet_init(&g_sheet);
    CHECK(nk_css_parse(&g_sheet, css, strlen(css)));
    const nk_selector_t *s = g_sheet.selectors;
    CHECK(g_sheet.rule_count == 4);
    CHECK(g_sheet.selector_count == 5);
    CHECK(s[0].count == 1 && s[0].parts[0].tag == NK_TAG_DIV);
    CHECK(s[0].parts[0].class_count == 2);
    CHECK(strcmp(nk_sheet_str(&g_sheet, s[0].parts[0].classes[1]), "b") == 0);
    CHECK(strcmp(nk_sheet_str(&g_sheet, s[0].parts[0].id), "c") == 0);
    CHECK(s[0].specificity == 0x10301u);
    CHECK(s[1].count == 2 && s[1].parts[1].comb == NK_COMB_CHILD);
    CHECK(s[1].parts[0].tag == NK_TAG_P && s[1].parts[1].tag == NK_TAG_SPAN);
    CHECK(s[1].specificity == 2 && s[1].rule == 0);
    CHECK(s[2].count == 3 && s[2].parts[1].comb == NK_COMB_DESCENDANT && s[2].rule == 1);
    CHECK(s[3].parts[0].tag == -1 && s[3].specificity == 0);
    CHECK(s[4].rule == 3 && s[4].specificity == 0x10000u);
    CHECK(strcmp(nk_sheet_str(&g_sheet, s[4].parts[0].id), "z") == 0);
    CHECK(g_sheet.rules[0].order == 0 && g_sheet.rules[3].order == 3);
    CHECK(g_sheet.rules[0].decl_count == 1);
    CHECK(g_sheet.decls[g_sheet.rules[0].decl_first].prop == NK_PROP_COLOR);
    CHECK(g_sheet.rules[1].decl_count == 0);

    /* Source order continues across calls. */
    CHECK(nk_css_parse(&g_sheet, "#q{}", 4));
    CHECK(g_sheet.rule_count == 5 && g_sheet.rules[4].order == 4);
}

static void test_garbage(void)
{
    /* Unterminated comment at EOF must not lose the rules before it. */
    const char *css = "@media print { div { color: red } p { width: 1px } }\n"
                      "@import url(x.css);\n"
                      "} } ;; ^^^ { color: red }\n"
                      "span { bogus: 1; color: blurp; width: 3pt; height: 4px !important; }\n"
                      "p[x] { color: red } div:first-child { color: red } a::before { color: red }\n"
                      "/* open";
    nk_sheet_init(&g_sheet);
    CHECK(nk_css_parse(&g_sheet, css, strlen(css)));
    CHECK(g_sheet.selector_count == 1);
    CHECK(g_sheet.selectors[0].parts[0].tag == NK_TAG_SPAN);
    CHECK(g_sheet.rules[0].decl_count == 1);
    CHECK(is(val(&g_sheet.decls[g_sheet.rules[0].decl_first], 1, NK_PROP_HEIGHT), NK_UNIT_PX, 4));

    /* Binary-ish junk must never crash. */
    const char junk[] = "{{{{}}}}}@@@;;;:::::/*/*/ a{ : ; ::: } ]]]";
    nk_sheet_init(&g_sheet);
    CHECK(nk_css_parse(&g_sheet, junk, sizeof junk - 1));
}

static void test_shorthands(void)
{
    nk_decl_t d[16];
    uint32_t n;

    n = inl("margin: 1px 2px 3px", d);
    CHECK(n == 4);
    CHECK(is(val(d, n, NK_PROP_MARGIN_TOP), NK_UNIT_PX, 1));
    CHECK(is(val(d, n, NK_PROP_MARGIN_RIGHT), NK_UNIT_PX, 2));
    CHECK(is(val(d, n, NK_PROP_MARGIN_BOTTOM), NK_UNIT_PX, 3));
    CHECK(is(val(d, n, NK_PROP_MARGIN_LEFT), NK_UNIT_PX, 2));

    n = inl("margin: 0 auto", d);
    CHECK(is(val(d, n, NK_PROP_MARGIN_LEFT), NK_UNIT_AUTO, 0));
    CHECK(is(val(d, n, NK_PROP_MARGIN_TOP), NK_UNIT_PX, 0));

    n = inl("padding: 1px 2px 3px 4px", d);
    CHECK(n == 4 && is(val(d, n, NK_PROP_PADDING_LEFT), NK_UNIT_PX, 4));

    n = inl("border: 2px solid #fff", d);
    CHECK(n == 5);
    CHECK(is(val(d, n, NK_PROP_BORDER_LEFT_WIDTH), NK_UNIT_PX, 2));
    CHECK(rgba_of(d, n, NK_PROP_BORDER_COLOR) == 0xFFFFFFFFu);
    n = inl("border: none", d);
    CHECK(n == 4 && is(val(d, n, NK_PROP_BORDER_TOP_WIDTH), NK_UNIT_PX, 0));

    n = inl("flex: 1", d);
    CHECK(n == 3);
    CHECK(is(val(d, n, NK_PROP_FLEX_GROW), NK_UNIT_NUMBER, 1));
    CHECK(is(val(d, n, NK_PROP_FLEX_SHRINK), NK_UNIT_NUMBER, 1));
    CHECK(is(val(d, n, NK_PROP_FLEX_BASIS), NK_UNIT_PX, 0));
    n = inl("flex: none", d);
    CHECK(is(val(d, n, NK_PROP_FLEX_BASIS), NK_UNIT_AUTO, 0));
    n = inl("flex: 2 0 100px", d);
    CHECK(is(val(d, n, NK_PROP_FLEX_SHRINK), NK_UNIT_NUMBER, 0));
    CHECK(is(val(d, n, NK_PROP_FLEX_BASIS), NK_UNIT_PX, 100));

    n = inl("gap: 4px 8px", d);
    CHECK(n == 2 && is(val(d, n, NK_PROP_COLUMN_GAP), NK_UNIT_PX, 8));
}

static void test_values(void)
{
    nk_decl_t d[16];
    uint32_t n;

    CHECK(rgba_of(d, inl("color: #f00", d), NK_PROP_COLOR) == 0xFF0000FFu);
    CHECK(rgba_of(d, inl("color: #11223380", d), NK_PROP_COLOR) == 0x11223380u);
    CHECK(rgba_of(d, inl("color: #abc", d), NK_PROP_COLOR) == 0xAABBCCFFu);
    CHECK(rgba_of(d, inl("color: rgba(0, 0, 255, 0.5)", d), NK_PROP_COLOR) == 0x0000FF80u);
    CHECK(rgba_of(d, inl("color: rgb(100%, 0%, 50%)", d), NK_PROP_COLOR) == 0xFF0080FFu);
    CHECK(rgba_of(d, inl("color: rgb(300,0,0)", d), NK_PROP_COLOR) == 0xFF0000FFu);
    CHECK(rgba_of(d, inl("color: gray", d), NK_PROP_COLOR) == 0x808080FFu);
    CHECK(rgba_of(d, inl("color: transparent", d), NK_PROP_COLOR) == 0x00000000u);
    CHECK(inl("color: #12", d) == 0);
    CHECK(inl("color: nope", d) == 0);

    n = inl("width: 50%; height: 2rem; line-height: 1.5; flex-grow: 2", d);
    CHECK(n == 4);
    CHECK(is(val(d, n, NK_PROP_WIDTH), NK_UNIT_PERCENT, 50));
    CHECK(is(val(d, n, NK_PROP_HEIGHT), NK_UNIT_REM, 2));
    CHECK(is(val(d, n, NK_PROP_LINE_HEIGHT), NK_UNIT_NUMBER, 1.5f));
    CHECK(is(val(d, n, NK_PROP_FLEX_GROW), NK_UNIT_NUMBER, 2));
    n = inl("font-size: 1.5em", d);
    CHECK(is(val(d, n, NK_PROP_FONT_SIZE), NK_UNIT_EM, 1.5f));
    n = inl("width: 0", d);
    CHECK(is(val(d, n, NK_PROP_WIDTH), NK_UNIT_PX, 0));
    CHECK(inl("width: -3px", d) == 0);
    CHECK(inl("width: 3pt", d) == 0);
    CHECK(inl("font-weight: 50", d) == 0);
    CHECK(inl("font-weight: 700", d) == 1 && is(&d[0].value, NK_UNIT_NUMBER, 700));
    CHECK(inl("font-weight: bold", d) == 1 && d[0].value.kw == NK_KW_BOLD);
    CHECK(inl("display: none !important", d) == 1 && d[0].value.kw == NK_KW_DISPLAY_NONE);
    CHECK(inl("justify-content: space-between", d) == 1 && d[0].value.kw == NK_KW_SPACE_BETWEEN);
    CHECK(inl("display: inline", d) == 0);
    CHECK(inl("color/*x*/:/*y*/red; padding:4px", d) == 5);
    CHECK(inl("color:; :red; width", d) == 0);
}

static void test_units_and_fallbacks(void)
{
    nk_sheet_init(&g_sheet);
    const char *css = "div { color: red; color: 0; width: 10px }";
    CHECK(nk_css_parse(&g_sheet, css, strlen(css)));
    CHECK(g_sheet.rules[0].decl_count == 2);

    /* Unsupported selector items: only the valid item survives. */
    const char *sel = "a:visited, b > c d e f g, span {margin: 0}";
    nk_sheet_init(&g_sheet);
    CHECK(nk_css_parse(&g_sheet, sel, strlen(sel)));
    CHECK(g_sheet.selector_count == 1);
    CHECK(g_sheet.selectors[0].parts[0].tag == NK_TAG_SPAN);
}

/* A sheet grows: nothing is lost or moved wrongly past the first allocation, and init keeps its memory. */
static void test_growth(void)
{
    char rule[64];
    nk_sheet_init(&g_sheet);
    for (int i = 0; i < 5000; i++)
    {
        int n = snprintf(rule, sizeof rule, ".c%d,.d%d{width:%dpx;margin:%dpx}", i, i, i, i);
        CHECK(nk_css_parse(&g_sheet, rule, (size_t)n));
    }
    CHECK(g_sheet.rule_count == 5000 && g_sheet.selector_count == 10000 && g_sheet.decl_count == 25000);
    CHECK(strcmp(nk_sheet_str(&g_sheet, g_sheet.selectors[9999].parts[0].classes[0]), "d4999") == 0);
    CHECK(g_sheet.rules[2500].decl_first == 12500 && g_sheet.decls[12500].value.num == 2500.0f);
    uint32_t cap = g_sheet.rule_cap;
    nk_sheet_init(&g_sheet);
    CHECK(g_sheet.rule_count == 0 && g_sheet.rule_cap == cap);
}

int main(void)
{
    test_growth();
    test_selectors();
    test_garbage();
    test_shorthands();
    test_values();
    test_units_and_fallbacks();
    if (g_fails)
    {
        printf("css_check: %d failure(s)\n", g_fails);
        return 1;
    }
    printf("css_check: all checks passed\n");
    return 0;
}
