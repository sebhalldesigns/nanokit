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
    "<p class=\"t\">one</p><p class=\"t\">two</p><img id=\"pic\" src=\"none.png\">"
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
    "ck(document.getElementById('pic') && document.getElementById('pic').tagName === 'IMG', 'img');"
    "ck(nanokit.call('add', {a: 2, b: 3}).sum === 5, 'call');"
    "['down', 'move', 'up'].forEach(function (k) { document.getElementById('box').addEventListener('pointer' + k, function (e) { if (!e.isPrimary) got.push(k + e.pointerId + '@' + e.clientX); }); });"
    "nanokit.on('fingers', function (v) { ck(got.join() === v.want, 'fingers ' + got.join()); got = []; });"
    "var threw = false; try { nanokit.call('nope'); } catch (e) { threw = true; } ck(threw, 'unknown cmd throws');"
    "nanokit.on('tick', function (v) { got.push(v.n); document.querySelector('.t').textContent = 'tick ' + v.n; });"
    "b.addEventListener('click', function (e) { n++; b.textContent = 'clicked ' + n; b.classList.add('hot'); ck(e.target === b && e.type === 'click', 'event'); });"
    "document.getElementById('box').addEventListener('pointerdown', function () { got.push('down'); });"
    "console.log('script ok');"
    "</script></body></html>";


/* Dynamic DOM + scrolling: tree edits, lifetime of wrappers of removed nodes across node GC,
   and the scroll offset in hit testing. */
static const char page2[] =
    "<html><head><style>.l{height:100px;overflow:auto}.r{height:20px}</style></head><body>"
    "<div class=\"l\" id=\"l\"></div>"
    "<script>"
    "function ck(c, m) { if (!c) nanokit.call('check', 'FAIL ' + m); }"
    "var l = document.getElementById('l'), hits = [];"
    "for (var i = 0; i < 50; i++) { var r = document.createElement('div'); r.className = 'r'; r.textContent = 'row ' + i;"
    "  (function (k) { r.addEventListener('click', function () { hits.push(k); }); })(i); l.appendChild(r); }"
    "ck(l.children.length === 50 && l.firstElementChild.textContent === 'row 0', 'append');"
    "var x = document.createElement('div'); x.textContent = 'x'; l.insertBefore(x, l.children[1]);"
    "ck(l.children[1] === x && l.children[2].textContent === 'row 1' && x.nextElementSibling === l.children[2], 'insertBefore');"
    "ck(l.removeChild(x) === x && x.parentNode === null && l.children.length === 50, 'removeChild');"
    "var thrown = false; try { l.removeChild(x); } catch (e) { thrown = true; } ck(thrown, 'removeChild non-child throws');"
    "thrown = false; try { x.appendChild(document.body); } catch (e) { thrown = true; } ck(thrown, 'cycle throws');"
    "var kept = l.children[49]; kept.remove(); ck(!kept.isConnected && l.children.length === 49, 'remove');"
    "</script></body></html>";

int main(int argc, char **argv)
{
    static nk_gpu_t gpu;
    int w = 400, h = 200;
    if (!nk_gpu_init(&gpu, NULL, w, h)) { fprintf(stderr, "gpu init failed\n"); return 1; }
    NVGcontext *vg = nvg_wgpu_create(gpu.device, gpu.queue, gpu.format);
    if (!nk_init(vg, NULL, NULL)) { fprintf(stderr, "font load failed\n"); return 1; }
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
    /* A second and third finger beside the pointer: their own ids, the element they came down on, and no click. */
    nk_pointer_down(20, 20);
    nk_finger_down(2, 150, 10); nk_finger_down(3, 160, 10); nk_finger_move(2, 190, 300);
    nk_finger_up(3, 161, 10, false); nk_finger_up(2, 191, 300, false); nk_finger_down(NK_FINGERS + 1, 1, 1);
    nk_js_emit("fingers", "{\"want\":\"down2@150,down,down3@160,down,move2@190,up3@161,up2@191\"}");
    nk_pointer_cancel();
    nk_js_eval("syntax error here (", "bad.js");    /* must report, not crash */
    printf("changed flags: down=%d up=%d emit=%d emit-null=%d, add calls=%d\n", c1, c2, c3, c4, g_calls);
    if (!c2 || !c3 || g_calls != 1) { g_fail++; }


    /* ---- page 2: dynamic DOM + scroll ---- */
    if (!nk_load_html(page2, sizeof page2 - 1)) { fprintf(stderr, "load2 failed\n"); return 1; }
    nk_layout((float)w, (float)h);
    nk_wheel(10, 50, 0, 205);          /* list is 100px high: rows 10.25.. visible */
    nk_pointer_down(10, 50); nk_pointer_up(10, 50);     /* page y 50 -> content y 255 -> row 12 */
    nk_js_eval("ck(hits.join() === '12', 'hit test with scroll offset: ' + hits.join());"
               "ck(l.scrollTop === 205, 'scrollTop ' + l.scrollTop);"
               "l.scrollTop = 100000;", "check3");
    nk_js_refresh();
    nk_js_eval("ck(l.scrollTop === 880, 'scrollTop clamped ' + l.scrollTop);", "check4");
    /* Churn: rebuild 60x via innerHTML (far beyond the node capacity without reclamation), while a
       wrapper of a removed node stays alive and usable. */
    for (int i = 0; i < 60; i++)
    {
        nk_js_eval("var s = ''; for (var i = 0; i < 40; i++) s += '<div class=\"r\"><span>a</span> b ' + i + '</div>';"
                   "l.innerHTML = s; l.firstElementChild.addEventListener('click', function () { hits.push('f'); });", "churn");
        nk_js_refresh();
    }
    nk_js_eval("ck(l.children.length === 40 && l.lastElementChild.textContent === 'a b 39', 'innerHTML ' + l.children.length);"
               "kept.textContent = 'still here'; kept.className = 'r'; ck(kept.textContent === 'still here' && !kept.isConnected, 'stale wrapper');"
               "l.appendChild(kept); ck(l.lastElementChild === kept, 'reattach');"
               "l.innerHTML = ''; ck(l.children.length === 0 && l.firstElementChild === null, 'innerHTML clear');"
               "nanokit.call('check', 'done2');", "check5");
    nk_js_refresh();
    nk_pointer_down(10, 10); nk_pointer_up(10, 10);    /* nothing there any more: must not crash */

    /* ---- page 3: a captured pointer, the element's rectangle, cancel ---- */
    static const char page3[] = "<html><body><div id=\"h\" style=\"width:50px;height:20px;margin-left:30px;touch-action:none\"><p>x</p></div><div id=\"o\" style=\"height:100px\"></div>"
        "<script>function ck(c, m) { if (!c) nanokit.call('check', 'FAIL ' + m); } var h = document.getElementById('h'), log = [];"
        "h.addEventListener('pointerdown', function (e) { h.setPointerCapture(e.pointerId); });"
        "['pointermove', 'pointerup', 'pointercancel', 'click'].forEach(function (t) { h.addEventListener(t, function (e) { log.push(t[7] || t[0]); }); });"
        "document.getElementById('o').addEventListener('pointermove', function () { log.push('other'); });</script></body></html>";
    if (!nk_load_html(page3, sizeof page3 - 1)) { fprintf(stderr, "load3 failed\n"); return 1; }
    nk_layout((float)w, (float)h);
    nk_pointer_down(40, 10); nk_pointer_move(200, 90); nk_pointer_up(200, 90); nk_pointer_move(200, 90);
    nk_pointer_down(40, 10); nk_pointer_move(200, 90); nk_pointer_cancel(); nk_pointer_move(200, 90);
    nk_js_eval("ck(log.join() === 'm,u,c,other,m,c,other', 'capture ' + log.join());"
               "var r = h.getBoundingClientRect(); ck(r.left === 30 && r.width === 50 && r.bottom === 20, 'rect ' + JSON.stringify(r));", "check6");
    if (!nk_touch_action_none_at(40, 10) || nk_touch_action_none_at(200, 90)) { g_fail++; printf("  touch-action\n"); }

    /* ---- page 4: nothing of the page before is left, and a second page hears of the safe area ---- */
    static const char page4[] = "<html><head><title>T</title><style>@font-face{font-family:Mine;src:url(none.ttf)} #a{height:10px;opacity:0;transition:opacity 30ms;font-family:Mine,Inter} .on{opacity:1}"
        "</style></head><body><div id=\"a\"></div><img id=\"i\" src=\"none.png\" style=\"width:20px;height:20px\">"
        "<script>function ck(c, m) { if (!c) nanokit.call('check', 'FAIL ' + m); } var a = document.getElementById('a'), ends = 0, safe = null;"
        "a.addEventListener('transitionend', function () { ends++; }); nanokit.on('safearea', function (s) { safe = s; });</script></body></html>";
    for (int round = 0; round < 2; round++)
    {
        if (!nk_load_html(page4, sizeof page4 - 1)) { fprintf(stderr, "load4 failed\n"); return 1; }
        nk_js_emit("safearea", "{\"top\":7}");
        nk_layout((float)w, (float)h);
        nk_js_eval("a.className = 'on';", "fade");
        nk_js_refresh();
        for (int i = 0; i < 10; i++) { nk_tick(10.0 + round + i * 0.016); }
        nk_js_eval("ck(ends === 1, 'transitionend ' + ends); ck(a.getBoundingClientRect().top === 0, 'title takes room');"
                   "ck(document.getElementById('i').getBoundingClientRect().height === 20, 'img');", "check7");
    }
    if (!nk_load_html(page4, sizeof page4 - 1)) { return 1; }
    nk_js_eval("ck(safe && safe.top === 7, 'safearea of a second page');", "check8");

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
