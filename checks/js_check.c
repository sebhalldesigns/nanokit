/* js_check [out.bmp]: one-off check of the JS bridge, headless (no window).
   The page's script asserts DOM behaviour itself and reports through nanokit.call. */
#include <nanokit.h>
#include <render/gpu.h>
#include <render/nvg_wgpu.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <time.h>

static int g_fail, g_calls;
static char g_ret[64];

static const char *cmd_check(const char *json, void *user)
{
    (void)user;
    if (strncmp(json, "\"FAIL", 5) == 0)
    {
        g_fail++;
        printf("  %s\n", json);
    }
    return NULL;
}

static const char *cmd_add(const char *json, void *user)
{
    int a = 0, b = 0;
    (void)user;
    g_calls++;
    sscanf(json, "{\"a\":%d,\"b\":%d}", &a, &b);
    snprintf(g_ret, sizeof g_ret, "{\"sum\":%d}", a + b);
    return g_ret;
}

static const char page[] =
    "<html><head><style>.a{width:200px;height:50px;background-color:#336}.hot{background-color:#c33}</style></head><body>"
    "<div class=\"a\" id=\"box\"><button id=\"b\" class=\"x y\" style=\"width:120px;height:40px\">0</button></div>"
    "<p class=\"t\">one</p><p class=\"t\">two</p>"
    "<script>"
    "function ck(c, m) { if (!c) nanokit.call('check', 'FAIL ' + m); }"
    "var b = document.getElementById('b'), n = 0, got = [];"
    "ck(b === document.querySelector('#box > button.x'), 'identity/selector');"
    "ck(document.querySelectorAll('.t').length === 2 && document.querySelectorAll('p, button').length === 3, 'queryAll');"
    "ck(b.textContent === '0' && b.tagName === 'BUTTON' && b.parentElement.id === 'box', 'props');"
    "b.classList.add('z'); b.classList.toggle('x'); ck(b.className === 'y z' && b.classList.contains('z'), 'classList ' + b.className);"
    "b.setAttribute('data-k', 'v'); ck(b.getAttribute('data-k') === 'v' && b.hasAttribute('data-k') && b.getAttribute('nope') === null, 'attr');"
    "b.style.backgroundColor = '#0a0'; b.style.width = '90px'; ck(b.style.width === '90px' && b.getAttribute('style').indexOf('height:40px') >= 0, 'style ' + b.getAttribute('style'));"
    "document.querySelector('.t').textContent = 'a longer paragraph'; ck(document.querySelector('.t').textContent === 'a longer paragraph', 'text');"
    "ck(nanokit.call('add', {a: 2, b: 3}).sum === 5, 'call');"
    "var threw = false; try { nanokit.call('nope'); } catch (e) { threw = true; } ck(threw, 'unknown cmd throws');"
    "nanokit.on('tick', function (v) { got.push(v.n); document.querySelector('.t').textContent = 'tick ' + v.n; });"
    "b.addEventListener('click', function (e) { n++; b.textContent = 'clicked ' + n; b.classList.add('hot'); ck(e.target === b && e.type === 'click', 'event'); });"
    "document.getElementById('box').addEventListener('pointerdown', function () { got.push('down'); });"
    "console.log('script ok');"
    "</script></body></html>";

int main(int argc, char **argv)
{
    static nk_gpu_t gpu;
    int w = 400, h = 200;
    if (!nk_gpu_init(&gpu, NULL, w, h)) { fprintf(stderr, "gpu init failed\n"); return 1; }
    NVGcontext *vg = nvg_wgpu_create(gpu.device, gpu.queue, gpu.format);
    if (!nk_init(vg, "C:/Windows/Fonts/segoeui.ttf", "C:/Windows/Fonts/segoeuib.ttf")) { fprintf(stderr, "font load failed\n"); return 1; }
    nk_js_register("check", cmd_check, NULL);
    nk_js_register("add", cmd_add, NULL);
    clock_t t0 = clock();
    if (!nk_load_html(page, sizeof page - 1)) { fprintf(stderr, "load failed\n"); return 1; }
    printf("load html + create JS context + run script: %.2f ms\n", 1000.0 * (clock() - t0) / CLOCKS_PER_SEC);
    nk_layout((float)w, (float)h);

    /* click the button (at 10,10 inside it), then emit an event, then verify through JS */
    bool c1 = nk_pointer_down(10, 10);
    bool c2 = nk_pointer_up(10, 10);
    bool c3 = nk_js_emit("tick", "{\"n\":7}");
    bool c4 = nk_js_emit("tick", NULL);     /* null payload -> undefined -> v.n throws inside the callback: logged, not fatal */
    nk_js_eval("var bt = document.getElementById('b');"
               "ck(bt.textContent === 'clicked 1' && bt.classList.contains('hot'), 'click handler ran once: ' + bt.textContent);"
               "ck(got.join() === 'down,7', 'got ' + got.join());"
               "ck(document.querySelector('.t').textContent === 'tick 7', 'emit text');"
               "nanokit.call('check', 'done');", "check2");
    nk_js_eval("syntax error here (", "bad.js");    /* must report, not crash */
    printf("changed flags: down=%d up=%d emit=%d emit-null=%d, add calls=%d\n", c1, c2, c3, c4, g_calls);
    if (!c2 || !c3 || g_calls != 1) { g_fail++; }

    if (argc > 1)
    {
        const float clear[4] = { 1, 1, 1, 1 };
        WGPUTextureView v = nk_gpu_begin_frame(&gpu);
        nvg_wgpu_set_target(vg, v, w, h, clear);
        nvgBeginFrame(vg, (float)w, (float)h, 1.0f);
        nk_paint();
        nvgEndFrame(vg);
        nk_gpu_save_frame_bmp(&gpu, argv[1]);
        nk_gpu_end_frame(&gpu);
    }
    printf(g_fail ? "js_check: %d FAILED\n" : "js_check: ok\n", g_fail);
    return g_fail ? 1 : 0;
}
