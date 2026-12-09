/***************************************************************
**
** Nanokit Source File
**
** File         :  nk_host_ios.c
** Module       :  host
** Author       :  SH
** Created      :  2026-12-09 (YYYY-MM-DD)
** License      :  MIT
** Description  :  Generic iOS host for apps built with nanokit_add_app: SDL3 main
**                 callbacks (UIKit drives the loop), WebGPU on the window's Metal layer,
**                 page laid out inside the safe area, touch via SDL finger events (one
**                 finger drives the nanokit pointer; a cancelled touch never clicks),
**                 render on demand, no rendering while in the background.
**                 Launch args (simctl launch ... <args>): --tap X,Y (window points,
**                 repeatable) injects a synthetic touch after the first frame.
**
***************************************************************/

/***************************************************************
** MARK: INCLUDES
***************************************************************/

#define SDL_MAIN_USE_CALLBACKS 1
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <nanokit.h>
#include <trace.h>
#include <render/gpu.h>
#include <render/nvg_wgpu.h>
#include "nk_host_ios.h"
#include <stdio.h>
#include <string.h>

/***************************************************************
** MARK: CONSTANTS & MACROS
***************************************************************/

#define HOST_MAX_TAPS 16
#define HOST_EDGE 0.5f /* page strip (points) stretched over each unsafe edge */

/* Generated per app by nanokit_add_app (nk_embed_resources + an entry-page stub). */
extern const nk_resource_t app_res[];
extern const size_t app_res_count;
extern const char *const nk_app_entry;

/***************************************************************
** MARK: TYPEDEFS
***************************************************************/

typedef struct host_s
{
    SDL_Window *win;
    nk_gpu_t gpu;
    NVGcontext *vg;
    const nk_app_def_t *app;
    nk_app_gpu_t ag;
    SDL_Rect safe;      /* page rect inside the window, points */
    bool dirty;         /* something changed: render on the next display tick */
    bool animating;     /* the app's frame hook asked for continuous rendering */
    bool background;    /* app not visible: never touch the GPU surface */
    SDL_FingerID finger; /* the finger driving the pointer (0 = none) */
    int frames;
    int ntap, taps_sent;
    float tap_x[HOST_MAX_TAPS], tap_y[HOST_MAX_TAPS];
} host_t;

/***************************************************************
** MARK: STATIC VARIABLES
***************************************************************/

static host_t g_host;
static float g_page_x, g_page_y; /* page origin in window points (safe-area top-left) */

/***************************************************************
** MARK: STATIC FUNCTION DEFS
***************************************************************/

static void update_safe_area(host_t *h)
{
    SDL_Rect s;
    if (!SDL_GetWindowSafeArea(h->win, &s) || s.w <= 0 || s.h <= 0)
    {
        s.x = 0; s.y = 0;
        SDL_GetWindowSize(h->win, &s.w, &s.h);
    }
    h->safe = s;
    g_page_x = (float)s.x;
    g_page_y = (float)s.y;
}

/* Paint the page once more, scissored to an unsafe edge band, with the page's outermost strip
   (HOST_EDGE points) stretched across the band: the header and tab bar backgrounds then run
   under the status bar and home indicator, like a native app, whatever colours the page uses. */
static void paint_edge(float bx, float by, float bw, float bh, float tx, float ty, float sx, float sy, float ox, float oy)
{
    if (bw <= 0 || bh <= 0) return;
    nvgSave(g_host.vg);
    nvgScissor(g_host.vg, bx, by, bw, bh);
    nvgTranslate(g_host.vg, tx, ty);
    nvgScale(g_host.vg, sx, sy);
    nvgTranslate(g_host.vg, ox, oy);
    nk_paint();
    nvgRestore(g_host.vg);
}

static void frame(host_t *h)
{
    static const float clear[4] = { 0, 0, 0, 1 };
    WGPUTextureView v = nk_gpu_begin_frame(&h->gpu);
    if (!v) return;
    update_safe_area(h);
    float dpr = SDL_GetWindowPixelDensity(h->win);
    float vw = h->gpu.width / dpr, vh = h->gpu.height / dpr;
    float sx = (float)h->safe.x, sy = (float)h->safe.y, sw = (float)h->safe.w, sh = (float)h->safe.h;
    float top = sy, bottom = vh - (sy + sh), left = sx, right = vw - (sx + sw);
    nvg_wgpu_set_target(h->vg, v, h->gpu.width, h->gpu.height, clear);
    nvgBeginFrame(h->vg, vw, vh, dpr);
    nk_layout(sw, sh);
    h->animating = h->app->frame && h->app->frame(&h->ag, dpr, (double)SDL_GetTicks() / 1000.0, h->app->user_data);

    nvgSave(h->vg);
    nvgTranslate(h->vg, sx, sy);
    nk_paint();
    nvgRestore(h->vg);
    paint_edge(0, 0, vw, top, sx, 0, 1, top / HOST_EDGE, 0, 0);
    paint_edge(0, sy + sh, vw, bottom, sx, sy + sh, 1, bottom / HOST_EDGE, 0, -(sh - HOST_EDGE));
    paint_edge(0, 0, left, vh, 0, sy, left / HOST_EDGE, 1, 0, 0);
    paint_edge(sx + sw, 0, right, vh, sx + sw, sy, right / HOST_EDGE, 1, -(sw - HOST_EDGE), 0);

    nvgEndFrame(h->vg);
    nk_gpu_end_frame(&h->gpu);
    h->frames++;
    if (h->frames == 1)
    {
        SDL_Log("nanokit: first frame %dx%d px, dpr %.1f, safe area %d,%d %dx%d pt",
                h->gpu.width, h->gpu.height, dpr, h->safe.x, h->safe.y, h->safe.w, h->safe.h);
    }
}

/* Synthetic touch (finger down + up, as UIKit would deliver it), for launch-arg testing. */
static void push_tap(host_t *h, float x, float y)
{
    int w, ht;
    SDL_GetWindowSize(h->win, &w, &ht);
    SDL_Event e;
    SDL_zero(e);
    e.type = SDL_EVENT_FINGER_DOWN;
    e.tfinger.touchID = 1;
    e.tfinger.fingerID = 0x7a9;
    e.tfinger.windowID = SDL_GetWindowID(h->win);
    e.tfinger.x = x / (float)w;
    e.tfinger.y = y / (float)ht;
    e.tfinger.pressure = 1;
    SDL_PushEvent(&e);
    e.type = SDL_EVENT_FINGER_UP;
    SDL_PushEvent(&e);
}

/* Finger position (normalised to the window) in page points. */
static void finger_pos(host_t *h, const SDL_TouchFingerEvent *f, float *x, float *y)
{
    int w, ht;
    SDL_GetWindowSize(h->win, &w, &ht);
    *x = f->x * (float)w - g_page_x;
    *y = f->y * (float)ht - g_page_y;
}

/***************************************************************
** MARK: PUBLIC FUNCTIONS
***************************************************************/

void nk_host_request_redraw(void)
{
    g_host.dirty = true;
}

void nk_host_page_origin(float *x, float *y)
{
    *x = g_page_x;
    *y = g_page_y;
}

SDL_AppResult SDL_AppInit(void **appstate, int argc, char **argv)
{
    host_t *h = &g_host;
    *appstate = h;
    /* Touch comes in as finger events: no emulated mouse (its button-up would click on cancel). */
    SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "0");
    h->app = nk_app_def();
    for (int i = 1; i + 1 < argc; i++)
    {
        if (!strcmp(argv[i], "--tap") && h->ntap < HOST_MAX_TAPS)
        {
            if (sscanf(argv[++i], "%f,%f", &h->tap_x[h->ntap], &h->tap_y[h->ntap]) == 2) { h->ntap++; }
        }
    }
    nk_gpu_start(&h->gpu); /* adapter + device on a worker thread while SDL/UIKit set up the window */
    if (!SDL_Init(SDL_INIT_VIDEO))
    {
        SDL_Log("SDL_Init: %s", SDL_GetError());
        return SDL_APP_FAILURE;
    }
    /* Not fullscreen/borderless, so the status bar stays visible; the size is ignored on iOS. */
    h->win = SDL_CreateWindow(h->app->title ? h->app->title : "nanokit", 390, 844,
                              SDL_WINDOW_METAL | SDL_WINDOW_HIGH_PIXEL_DENSITY);
    if (!h->win || !nk_gpu_attach(&h->gpu, h->win, 0, 0))
    {
        SDL_Log("window/gpu init failed: %s", SDL_GetError());
        return SDL_APP_FAILURE;
    }
    h->vg = nvg_wgpu_create(h->gpu.device, h->gpu.queue, h->gpu.format);
    h->ag = (nk_app_gpu_t){ h->gpu.device, h->gpu.queue, h->vg };
    if (!nk_init(h->vg, NULL, NULL)) return SDL_APP_FAILURE;
    if (h->app->init) { h->app->init(h->app->user_data); }
    if (h->app->gpu_init) { h->app->gpu_init(&h->ag, h->app->user_data); }
    nk_set_resources(app_res, app_res_count);
    if (!nk_load_resource(nk_app_entry))
    {
        SDL_Log("load failed: %s", nk_app_entry);
        return SDL_APP_FAILURE;
    }
    update_safe_area(h);
    h->dirty = true;
    nk_trace("ios host ready");
    return SDL_APP_CONTINUE;
}

SDL_AppResult SDL_AppEvent(void *appstate, SDL_Event *e)
{
    host_t *h = appstate;
    const nk_app_def_t *app = h->app;
    float px, py;
    switch (e->type)
    {
    case SDL_EVENT_QUIT:
    case SDL_EVENT_TERMINATING:
        return SDL_APP_SUCCESS;
    case SDL_EVENT_WILL_ENTER_BACKGROUND:
        h->background = true;
        if (app->suspend) { app->suspend(app->user_data); }
        break;
    case SDL_EVENT_DID_ENTER_FOREGROUND:
        h->background = false;
        h->dirty = true;
        if (app->resume) { app->resume(app->user_data); }
        break;
    case SDL_EVENT_WINDOW_SAFE_AREA_CHANGED:
    case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
    case SDL_EVENT_WINDOW_RESIZED:
    case SDL_EVENT_WINDOW_EXPOSED:
    case SDL_EVENT_WINDOW_SHOWN:
    case SDL_EVENT_WINDOW_RESTORED:
        update_safe_area(h);
        h->dirty = true;
        break;
    /* One finger drives the nanokit pointer; extra fingers are ignored for now. */
    case SDL_EVENT_FINGER_DOWN:
        if (h->finger) break;
        h->finger = e->tfinger.fingerID;
        finger_pos(h, &e->tfinger, &px, &py);
        h->dirty |= nk_pointer_move(px, py);
        h->dirty |= nk_pointer_down(px, py);
        break;
    case SDL_EVENT_FINGER_MOTION:
        if (e->tfinger.fingerID != h->finger) break;
        finger_pos(h, &e->tfinger, &px, &py);
        h->dirty |= nk_pointer_move(px, py);
        break;
    case SDL_EVENT_FINGER_UP:
        if (e->tfinger.fingerID != h->finger) break;
        h->finger = 0;
        finger_pos(h, &e->tfinger, &px, &py);
        h->dirty |= nk_pointer_up(px, py);
        /* A lifted finger hovers nothing: drop :hover/:active state. */
        h->dirty |= nk_pointer_leave();
        break;
    case SDL_EVENT_FINGER_CANCELED:
        /* The system took the touch (gesture, scroll view, alert): cancel the press, no click. */
        if (e->tfinger.fingerID != h->finger) break;
        h->finger = 0;
        nk_pointer_leave();
        h->dirty = true;
        break;
    default:
        break;
    }
    return SDL_APP_CONTINUE;
}

/* Called by UIKit's display link every refresh: render only when something changed. */
SDL_AppResult SDL_AppIterate(void *appstate)
{
    host_t *h = appstate;
    if (h->background) return SDL_APP_CONTINUE;
    if (h->frames > 0 && h->taps_sent < h->ntap)
    {
        push_tap(h, h->tap_x[h->taps_sent], h->tap_y[h->taps_sent]);
        SDL_Log("nanokit: injected tap at %.0f,%.0f", h->tap_x[h->taps_sent], h->tap_y[h->taps_sent]);
        h->taps_sent++;
    }
    if (h->dirty || h->animating)
    {
        h->dirty = false;
        frame(h);
    }
    return SDL_APP_CONTINUE;
}

void SDL_AppQuit(void *appstate, SDL_AppResult result)
{
    host_t *h = appstate;
    (void)result;
    if (!h) return;
    if (h->vg) { nvg_wgpu_delete(h->vg); }
    nk_gpu_shutdown(&h->gpu);
}
