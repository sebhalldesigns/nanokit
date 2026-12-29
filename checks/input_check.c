/***************************************************************
**
** Nanokit Source File
**
** File         :  input_check.c
** Module       :  checks
** Author       :  SH
** Created      :  2026-12-29 (YYYY-MM-DD)
** License      :  MIT
** Description  :  Check of host/nk_input.c: which finger, press and key goes to the
**                 page and which to the canvas, with a panel over the canvas. No
**                 window, no display.
**
***************************************************************/

/***************************************************************
** MARK: INCLUDES
***************************************************************/

#include <nanokit.h>
#include <nk_input.h>
#include <render/gpu.h>
#include <render/nvg_wgpu.h>
#include <SDL3/SDL.h>
#include <stdio.h>
#include <string.h>

/***************************************************************
** MARK: CONSTANTS & MACROS
***************************************************************/

#define CHECK(c) do { if (!(c)) { g_fail++; printf("FAIL line %d: %s  [%s]\n", __LINE__, #c, g_log); } g_log[0] = 0; } while (0)
#define GOT(s) (!strcmp(g_log, s))

/***************************************************************
** MARK: TYPEDEFS
***************************************************************/

/***************************************************************
** MARK: STATIC VARIABLES
***************************************************************/

static int g_fail;
static char g_log[512];         /* what the hooks were told since the last CHECK */

/* A full-size canvas with a panel over it at 0,0 200x100, holding a text field. */
static const char g_page[] =
    "<html><head><style>*{margin:0;padding:0} html,body{width:100%;height:100%} .root{position:relative;height:100%;display:flex}"
    "canvas{flex:1} .hud{position:absolute;top:0;left:0;right:0;bottom:0;pointer-events:none}"
    ".panel{width:200px;height:100px;pointer-events:auto} input{width:100px;height:30px}</style></head>"
    "<body><div class=\"root\"><canvas id=\"view\"></canvas><div class=\"hud\"><div class=\"panel\"><input id=\"name\"></div></div></div></body></html>";

/***************************************************************
** MARK: STATIC FUNCTION DEFS
***************************************************************/

static void log_add(const char *s)
{
    if (g_log[0]) { SDL_strlcat(g_log, " ", sizeof g_log); }
    SDL_strlcat(g_log, s, sizeof g_log);
}

static bool on_touch(const nk_touch_t *t, void *user)
{
    (void)user;
    char s[64];
    snprintf(s, sizeof s, "%c%d:%g,%g%+g%+g", "bmec"[t->phase], t->id, t->x, t->y, t->dx, t->dy);
    log_add(strcmp(t->canvas_id, "view") ? "wrong-canvas" : s);
    return true;
}

static bool on_mouse(const nk_mouse_t *m, void *user)
{
    (void)user;
    char s[64];
    snprintf(s, sizeof s, "%s%d/%u", (const char *[]){ "move", "down", "up", "wheel", "pinch", "left" }[m->kind], m->button, m->buttons);
    log_add(strcmp(m->canvas_id, "view") ? "wrong-canvas" : s);
    return true;
}

static bool on_key(const nk_key_event_t *k, void *user)
{
    (void)user;
    char s[32];
    snprintf(s, sizeof s, "%s%d%s", k->down ? "+" : "-", k->code, k->repeat ? "r" : "");
    log_add(s);
    return false;
}

static void on_drag(const char *id, float dx, float dy, void *user)
{
    (void)user; (void)dx; (void)dy;
    log_add(strcmp(id, "view") ? "wrong-canvas" : "drag");
}

/* Each returns true when the app took it. */
static bool finger(Uint32 type, Uint64 id, float x, float y)
{
    bool redraw = false;
    return nk_input_finger(type, 1, id, x, y, 1.0f, 0.0, &redraw);
}

static bool button(int b, bool down, float x, float y)
{
    bool redraw = false;
    SDL_Event e = { .button = { .type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP, .button = (Uint8)b, .down = down, .clicks = 1, .x = x, .y = y } };
    return nk_input_event(&e, &redraw);
}

static bool motion(float x, float y)
{
    bool redraw = false;
    SDL_Event e = { .motion = { .type = SDL_EVENT_MOUSE_MOTION, .x = x, .y = y } };
    return nk_input_event(&e, &redraw);
}

static void key(int code, bool down)
{
    bool redraw = false;
    SDL_Event e = { .key = { .type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP, .scancode = (SDL_Scancode)code, .down = down } };
    nk_input_event(&e, &redraw);
}

/***************************************************************
** MARK: PUBLIC FUNCTIONS
***************************************************************/

int main(void)
{
    static nk_gpu_t gpu;
    if (!nk_gpu_init(&gpu, NULL, 64, 64)) { return 1; }
    NVGcontext *vg = nvg_wgpu_create(gpu.device, gpu.queue, gpu.format);
    if (!nk_init(vg, NULL, NULL) || !nk_load_html(g_page, sizeof g_page - 1)) { return 1; }
    nk_layout(800, 600);
    nk_focus_info_t fi;

    nk_app_def_t app = { .canvas_touch = on_touch, .canvas_mouse = on_mouse, .key = on_key, .canvas_drag = on_drag };
    nk_input_init(&app, NULL, 0.0);

    /* Two fingers on the canvas and one on the panel between them, all at once; a finger keeps its owner. */
    CHECK(finger(SDL_EVENT_FINGER_DOWN, 71, 400, 300) && GOT("b0:400,300+0+0"));
    CHECK(!finger(SDL_EVENT_FINGER_DOWN, 72, 150, 80) && GOT(""));
    CHECK(finger(SDL_EVENT_FINGER_DOWN, 73, 500, 300) && GOT("b1:500,300+0+0"));
    CHECK(finger(SDL_EVENT_FINGER_MOTION, 71, 100, 50) && GOT("m0:100,50-300-250"));
    CHECK(!finger(SDL_EVENT_FINGER_MOTION, 72, 600, 300) && GOT(""));
    CHECK(finger(SDL_EVENT_FINGER_UP, 71, 100, 50) && GOT("e0:100,50+0+0"));
    CHECK(finger(SDL_EVENT_FINGER_DOWN, 74, 300, 300) && GOT("b0:300,300+0+0"));
    CHECK(finger(SDL_EVENT_FINGER_CANCELED, 73, 500, 301) && GOT("c1:500,301+0+1"));
    CHECK(!finger(SDL_EVENT_FINGER_UP, 73, 500, 300) && !finger(SDL_EVENT_FINGER_UP, 72, 600, 300) && GOT(""));
    CHECK(finger(SDL_EVENT_FINGER_UP, 74, 300, 300));
    for (int i = 0; i < NK_TOUCH_MAX + 2; i++) { finger(SDL_EVENT_FINGER_DOWN, 100 + (Uint64)i, 400, 300); }
    for (int i = 0; i < NK_TOUCH_MAX + 2; i++) { finger(SDL_EVENT_FINGER_UP, 100 + (Uint64)i, 400, 300); }
    g_log[0] = 0;
    CHECK(finger(SDL_EVENT_FINGER_DOWN, 1, 400, 300) && finger(SDL_EVENT_FINGER_UP, 1, 400, 300) && GOT("b0:400,300+0+0 e0:400,300+0+0"));

    /* Mouse: passing over is for both, a press for one, until its last button is up. canvas_drag still works. */
    CHECK(!motion(400, 300) && GOT("move0/0"));
    CHECK(!motion(100, 80) && GOT("left0/0"));
    CHECK(button(1, true, 400, 300) && GOT("down1/2"));
    CHECK(motion(100, 80) && GOT("drag move0/2"));
    CHECK(button(3, true, 100, 80) && GOT("down3/10"));
    CHECK(button(1, false, 100, 80) && GOT("up1/8"));
    CHECK(button(3, false, 100, 80) && GOT("up3/0 left0/0"));
    CHECK(!button(1, true, 100, 80) && !motion(400, 300) && !button(1, false, 400, 300) && GOT(""));

    /* Keys: not while typing, but never a key left hanging. A press on the canvas ends the typing. */
    key(NK_CODE_W, true);
    CHECK(GOT("+26"));
    nk_pointer_down(50, 15);
    nk_pointer_up(50, 15);
    CHECK(nk_focus_info(&fi));
    key(NK_CODE_A, true); key(NK_CODE_A, false); key(NK_CODE_W, false);
    CHECK(GOT("-26"));
    CHECK(finger(SDL_EVENT_FINGER_DOWN, 1, 400, 300) && finger(SDL_EVENT_FINGER_UP, 1, 400, 300) && !nk_focus_info(&fi));
    key(NK_CODE_A, true); key(NK_CODE_A, false);
    CHECK(GOT("+4 -4"));

    /* Windows with a scaled page (150 %): the window's pixels become page units. */
    SDL_Event e = { .motion = { .type = SDL_EVENT_MOUSE_MOTION, .x = 600, .y = 450, .xrel = 3 } };
    nk_input_to_page(&e, 1.0f / 1.5f);
    CHECK(e.motion.x > 399.9f && e.motion.x < 400.1f && e.motion.y > 299.9f && e.motion.y < 300.1f && e.motion.xrel > 1.9f && e.motion.xrel < 2.1f);
    nk_input_to_page(&e, 1.0f);

    /* An app without these hooks: everything is the page's, as before. */
    nk_app_def_t plain = { .canvas_drag = on_drag };
    nk_input_init(&plain, NULL, 0.0);
    CHECK(!finger(SDL_EVENT_FINGER_DOWN, 1, 400, 300) && !nk_input_takes_touch(400, 300));
    CHECK(!button(1, true, 400, 300) && !motion(410, 300) && !button(1, false, 410, 300) && !motion(420, 300) && GOT("drag"));

    printf(g_fail ? "input_check: %d failure(s)\n" : "input_check: ok\n", g_fail);
    return g_fail != 0;
}
