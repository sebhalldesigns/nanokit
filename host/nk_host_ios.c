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
**                 finger drives the nanokit pointer, those on a canvas are the app's if it
**                 wants them (nk_input.c); a cancelled touch never clicks),
**                 render on demand, no rendering while in the background.
**                 Launch args (simctl launch ... <args>): --tap X,Y (window points,
**                 repeatable) injects a synthetic touch after the first frame;
**                 --finger down|move|up|cancel,ID,X,Y one step of one of several fingers, one step per frame;
**                 --page NAME loads another embedded page; --type-native TEXT types into the native text editor once one shows;
**                 --orientation portrait|upside-down|landscape-left|landscape-right asks UIKit to rotate
**                 after the first frame (headless rotation tests);
**                 --type-bench N types N characters (one per 100 ms) and logs the cost of each key and frame.
**                 Text fields are edited by native UIKit views (nk_text_ios.m).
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
#include "nk_scroll_ios.h"
#include "nk_text_ios.h"
#include "nk_orient_ios.h"
#include "nk_input.h"
#include "nk_post.h"
#include <CoreFoundation/CoreFoundation.h>
#include <QuartzCore/CABase.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/***************************************************************
** MARK: CONSTANTS & MACROS
***************************************************************/

#define HOST_MAX_TAPS 64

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
    SDL_Rect safe;      /* safe area inside the window, points (sent to the page as insets) */
    int corner_left, corner_right;  /* the same for a bar along the top, clear of an iPad window's buttons */
    int safe_w, safe_h; /* the window's size it was sent for */
    bool dirty;         /* something changed: render on the next display tick */
    bool animating;     /* the app's frame hook asked for continuous rendering */
    bool tick;          /* a display refresh happened: draw at the end of this pass of the run loop */
    bool background;    /* app not visible: never touch the GPU surface */
    SDL_FingerID finger; /* the finger driving the pointer (0 = none) */
    SDL_FingerID fingers[NK_FINGERS + 1];       /* the others on the page, from 2 */
    int frames;
    int ntap, taps_sent;
    Uint64 taps_from;       /* --wait MS before the first: none before this time */
    int tap_wait[HOST_MAX_TAPS];        /* --wait MS between them: that long after the one before */
    const char *orient;     /* --orientation: requested once, after the first frame */
    float tap_x[HOST_MAX_TAPS], tap_y[HOST_MAX_TAPS];
    Uint32 tap_type[HOST_MAX_TAPS];     /* --finger: SDL_EVENT_FINGER_*; 0 = a whole tap */
    int tap_id[HOST_MAX_TAPS];
} host_t;

/***************************************************************
** MARK: STATIC VARIABLES
***************************************************************/

static host_t g_host;
static float g_page_x, g_page_y; /* page origin in window points (safe-area top-left) */
static const char *g_page;      /* --page NAME: load another embedded page than the entry (testing) */

/***************************************************************
** MARK: STATIC FUNCTION DEFS
***************************************************************/

static void scroll_redraw(void *user)
{
    (void)user;
    g_host.dirty = true;
}

static void update_safe_area(host_t *h)
{
    SDL_Rect s;
    if (!SDL_GetWindowSafeArea(h->win, &s) || s.w <= 0 || s.h <= 0)
    {
        s.x = 0; s.y = 0;
        SDL_GetWindowSize(h->win, &s.w, &s.h);
    }
    int ww, wh;
    SDL_GetWindowSize(h->win, &ww, &wh);
    float left = (float)s.x, right = (float)(ww - (s.x + s.w));
    void *uiwindow = SDL_GetPointerProperty(SDL_GetWindowProperties(h->win), SDL_PROP_WINDOW_UIKIT_WINDOW_POINTER, NULL);
    if (uiwindow) { nk_orient_ios_corners(uiwindow, &left, &right); }
    if (s.x == h->safe.x && s.y == h->safe.y && s.w == h->safe.w && s.h == h->safe.h && ww == h->safe_w && wh == h->safe_h
        && (int)left == h->corner_left && (int)right == h->corner_right) return;
    h->safe = s;
    h->safe_w = ww;
    h->safe_h = wh;
    h->corner_left = (int)left;
    h->corner_right = (int)right;
    /* Page coordinates are window points: the page covers the whole screen. */
    g_page_x = 0;
    g_page_y = 0;
    nk_scroll_ios_set_page_origin(0, 0);
    char json[160];
    snprintf(json, sizeof(json), "{\"top\":%d,\"right\":%d,\"bottom\":%d,\"left\":%d,\"cornerLeft\":%d,\"cornerRight\":%d}",
             s.y, ww - (s.x + s.w), wh - (s.y + s.h), s.x, h->corner_left, h->corner_right);
    if (nk_js_emit("safearea", json)) { h->dirty = true; }
}

extern double nk_frame_target;  /* SDL_sysmain_callbacks.m */
extern void nk_frame_rate(float fps);

static bool g_trace_frames;    /* env NK_TRACE_FRAMES=1: log each frame's cost */

static void frame(host_t *h)
{
    static const float clear[4] = { 0, 0, 0, 1 };
    Uint64 t0 = SDL_GetTicksNS();
    WGPUTextureView v = nk_gpu_begin_frame(&h->gpu);
    Uint64 t1 = SDL_GetTicksNS();
    if (!v) return;
    update_safe_area(h);
    float dpr = SDL_GetWindowPixelDensity(h->win);
    float vw = h->gpu.width / dpr, vh = h->gpu.height / dpr;
    nvg_wgpu_set_target(h->vg, v, h->gpu.width, h->gpu.height, h->app->draw ? NULL : clear);
    nvgBeginFrame(h->vg, vw, vh, dpr);
    /* The page fills the whole screen, like a web page with viewport-fit=cover; it pads itself
       using the insets from the "safearea" event, so its backgrounds run under the status bar and
       home indicator. */
    nk_layout(vw, vh);
    /* The time this frame will be seen, not the time it is being made: that varies, and motion would shake with it */
    double t = nk_frame_target > 0.0 ? nk_frame_target : (double)SDL_GetTicksNS() / 1e9;
    h->animating = h->app->frame && h->app->frame(&h->ag, dpr, t, h->app->user_data);
    if (h->app->draw)
    {
        /* The app's own picture, which the page is then drawn over. */
        nk_app_target_t target = nk_gpu_app_target(&h->gpu, v);
        target.dpr = dpr;
        target.t = t;
        h->animating |= h->app->draw(&h->ag, &target, h->app->user_data);
    }
    /* Scroll indicator fade (and nanokit's own momentum, unused on iOS: UIKit drives touch scrolling). */
    h->animating |= nk_tick(t);
    nk_text_ios_sync();     /* native editor follows the focused field (and scrolling) */
    nk_paint();

    Uint64 t2 = SDL_GetTicksNS();
    nvgEndFrame(h->vg);
    Uint64 t3 = SDL_GetTicksNS();
    nk_gpu_end_frame(&h->gpu);
    h->frames++;
    if (g_trace_frames)
    {
        Uint64 t4 = SDL_GetTicksNS();
        SDL_Log("frame %.4f: acquire %.2f ms, layout+paint %.2f, nvg end %.2f, present %.2f, offset %.2f, finger %d", t0 / 1e9,
                (t1 - t0) / 1e6, (t2 - t1) / 1e6, (t3 - t2) / 1e6, (t4 - t3) / 1e6, nk_scroll_ios_offset(), h->finger != 0);
    }
    if (h->frames == 1)
    {
        SDL_Log("nanokit: first frame %dx%d px, dpr %.1f, safe area %d,%d %dx%d pt",
                h->gpu.width, h->gpu.height, dpr, h->safe.x, h->safe.y, h->safe.w, h->safe.h);
        if (h->app->page_shown) { h->app->page_shown(h->app->user_data); }
        nk_input_start_gamepads();
    }
}

/* Draw once everything due at this display refresh has run. UIKit moves a scroll view that was let go from its own
   display link, which fires after SDL's: drawn from SDL's callback, the first frame after every release repeated the
   offset of the one before (a visible hitch) and the rest ran a frame behind. */
static void end_of_pass(CFRunLoopObserverRef o, CFRunLoopActivity a, void *user)
{
    (void)o; (void)a;
    host_t *h = user;
    if (!h->tick) return;
    h->tick = false;
    if (!h->background && (h->dirty || h->animating))
    {
        h->dirty = false;
        frame(h);
    }
}

/* Synthetic touch (as UIKit would deliver it; type 0: finger down + up), for launch-arg testing. */
static void push_finger(host_t *h, Uint32 type, int id, float x, float y)
{
    int w, ht;
    SDL_GetWindowSize(h->win, &w, &ht);
    SDL_Event e;
    SDL_zero(e);
    e.type = type ? type : SDL_EVENT_FINGER_DOWN;
    e.tfinger.timestamp = SDL_GetTicksNS();
    e.tfinger.touchID = 1;
    e.tfinger.fingerID = 0x7a9 + (SDL_FingerID)id;
    e.tfinger.windowID = SDL_GetWindowID(h->win);
    e.tfinger.x = x / (float)w;
    e.tfinger.y = y / (float)ht;
    e.tfinger.pressure = 1;
    SDL_PushEvent(&e);
    if (type) return;
    e.type = SDL_EVENT_FINGER_UP;
    SDL_PushEvent(&e);
}

/* What to add to SDL's time to get nk_frame_target's (SDL's also runs while the device sleeps). */
static double frame_clock(void)
{
    return CACurrentMediaTime() - (double)SDL_GetTicksNS() / 1e9;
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

/* UIKit's display link paces the frames, and the app always fills the screen. */
bool nk_app_set_present(const nk_present_t *present)
{
    nk_frame_rate(present->max_fps);
    return present->mode == NK_PRESENT_VSYNC;
}
bool nk_app_can_present(nk_present_mode_t mode) { return mode == NK_PRESENT_VSYNC; }
void nk_app_set_fullscreen(bool on) { (void)on; }
bool nk_app_is_fullscreen(void) { return true; }

float nk_app_refresh_rate(void)
{
    const SDL_DisplayMode *m = SDL_GetCurrentDisplayMode(SDL_GetPrimaryDisplay());
    return m ? m->refresh_rate : 0.0f;
}

void nk_app_redraw(void)
{
    g_host.dirty = true;
}

void nk_host_page_origin(float *x, float *y)
{
    *x = g_page_x;
    *y = g_page_y;
}

/* Touches the scroll view must leave alone */
static bool never_scrolls(float x, float y) { return nk_input_takes_touch(x, y) || nk_touch_action_none_at(x, y); }

SDL_AppResult SDL_AppInit(void **appstate, int argc, char **argv)
{
    host_t *h = &g_host;
    *appstate = h;
    /* Touch comes in as finger events: no emulated mouse (its button-up would click on cancel). */
    SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "0");
    SDL_SetHint(SDL_HINT_PEN_MOUSE_EVENTS, "0");
    /* SDL's view controller otherwise derives the allowed orientations from the (ignored) window
       size, i.e. portrait only. Allow all four: UIKit intersects them with the Info.plist lists. */
    SDL_SetHint(SDL_HINT_ORIENTATIONS, "Portrait PortraitUpsideDown LandscapeLeft LandscapeRight");
    h->app = nk_app_def();
    for (int i = 1; i + 1 < argc; i++)
    {
        if (!strcmp(argv[i], "--tap") && h->ntap < HOST_MAX_TAPS)
        {
            if (sscanf(argv[++i], "%f,%f", &h->tap_x[h->ntap], &h->tap_y[h->ntap]) == 2) { h->ntap++; }
        }
        else if (!strcmp(argv[i], "--finger") && h->ntap < HOST_MAX_TAPS)
        {
            char c;
            if (sscanf(argv[++i], "%c%*[a-z],%d,%f,%f", &c, &h->tap_id[h->ntap], &h->tap_x[h->ntap], &h->tap_y[h->ntap]) == 4)
            {
                h->tap_type[h->ntap++] = c == 'd' ? SDL_EVENT_FINGER_DOWN : (c == 'm' ? SDL_EVENT_FINGER_MOTION :
                                         (c == 'u' ? SDL_EVENT_FINGER_UP : SDL_EVENT_FINGER_CANCELED));
            }
        }
        else if (!strcmp(argv[i], "--wait"))
        {
            const int ms = atoi(argv[++i]);
            if (h->ntap == 0) { h->taps_from = SDL_GetTicks() + (Uint64)ms; }
            else if (h->ntap < HOST_MAX_TAPS) { h->tap_wait[h->ntap] = ms; }
        }
        else if (!strcmp(argv[i], "--page"))
        {
            g_page = argv[++i];
        }
        else if (!strcmp(argv[i], "--orientation"))
        {
            h->orient = argv[++i];
        }
        else if (!strcmp(argv[i], "--type-native"))
        {
            nk_text_ios_debug_type(argv[++i]);
        }
        else if (!strcmp(argv[i], "--type-bench"))
        {
            nk_text_ios_debug_bench(atoi(argv[++i]));
            g_trace_frames = true;
        }
    }
    if (SDL_getenv("NK_TRACE_FRAMES")) { g_trace_frames = true; }
    nk_gpu_start(&h->gpu, h->app->gpu_want); /* adapter + device on a worker thread while SDL/UIKit set up the window */
    if (!SDL_Init(SDL_INIT_VIDEO))
    {
        SDL_Log("SDL_Init: %s", SDL_GetError());
        return SDL_APP_FAILURE;
    }
    nk_post_init();
    /* Not fullscreen/borderless, so the status bar stays visible; the size is ignored on iOS. */
    h->win = SDL_CreateWindow(h->app->title ? h->app->title : "nanokit", 390, 844,
                              SDL_WINDOW_METAL | SDL_WINDOW_HIGH_PIXEL_DENSITY);
    if (!h->win || !nk_gpu_attach(&h->gpu, h->win, 0, 0))
    {
        SDL_Log("window/gpu init failed: %s", SDL_GetError());
        return SDL_APP_FAILURE;
    }
    h->vg = nvg_wgpu_create(h->gpu.device, h->gpu.queue, h->gpu.format);
    h->ag = (nk_app_gpu_t){ .device = h->gpu.device, .queue = h->gpu.queue, .vg = h->vg, .adapter = h->gpu.adapter, .format = h->gpu.format };
    nk_set_page_transparent(h->app->draw != NULL);
    if (!nk_init(h->vg, NULL, NULL)) return SDL_APP_FAILURE;
    nk_input_init(h->app, h->win, frame_clock());
    if (h->app->init) { h->app->init(h->app->user_data); }
    if (h->app->gpu_init) { h->app->gpu_init(&h->ag, h->app->user_data); }
    nk_set_resources(app_res, app_res_count);
    if (!nk_load_resource(g_page ? g_page : nk_app_entry))
    {
        SDL_Log("load failed: %s", g_page ? g_page : nk_app_entry);
        if (!h->app->page_failed || !h->app->page_failed(h->app->user_data) || !nk_load_resource(nk_app_entry))
        {
            return SDL_APP_FAILURE;
        }
    }
    /* Touch scrolling: a hidden UIScrollView's pan recognizer on the UIWindow drives nanokit's
       scroll offsets (native deceleration, rubber band, tap-vs-scroll cancellation). */
    void *uiwindow = SDL_GetPointerProperty(SDL_GetWindowProperties(h->win), SDL_PROP_WINDOW_UIKIT_WINDOW_POINTER, NULL);
    if (uiwindow)
    {
        nk_scroll_ios_init(uiwindow, scroll_redraw, NULL);
        nk_scroll_ios_set_filter(never_scrolls);
        nk_text_ios_init(uiwindow, scroll_redraw, NULL);
    }
    nk_set_finger_input(true);
    CFRunLoopObserverContext ctx = { .info = h };
    CFRunLoopObserverRef o = CFRunLoopObserverCreate(NULL, kCFRunLoopBeforeWaiting, true, 0, end_of_pass, &ctx);
    CFRunLoopAddObserver(CFRunLoopGetMain(), o, kCFRunLoopCommonModes);
    CFRelease(o);
    update_safe_area(h);
    h->dirty = true;
    nk_trace("ios host ready");
    return SDL_APP_CONTINUE;
}

/* The number of a finger after the first, or 0. */
static int extra_finger(const host_t *h, const SDL_Event *e)
{
    for (int i = 2; i <= NK_FINGERS; i++) { if (h->fingers[i] && h->fingers[i] == e->tfinger.fingerID) { return i; } }
    return 0;
}

SDL_AppResult SDL_AppEvent(void *appstate, SDL_Event *e)
{
    host_t *h = appstate;
    const nk_app_def_t *app = h->app;
    float px, py;
    int i;
    if (nk_post_dispatch(e))
    {
        h->dirty = true;
        return SDL_APP_CONTINUE;
    }
    if (nk_input_event(e, &h->dirty)) return SDL_APP_CONTINUE;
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
        nk_input_set_clock(frame_clock());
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
    /* The first finger on the page drives the nanokit pointer, the others only JS. */
    case SDL_EVENT_FINGER_DOWN:
        finger_pos(h, &e->tfinger, &px, &py);
        if (h->finger)
        {
            for (int i = 2; i <= NK_FINGERS; i++)
            {
                if (!h->fingers[i]) { h->fingers[i] = e->tfinger.fingerID; h->dirty |= nk_finger_down(i, px, py); break; }
            }
            break;
        }
        if (nk_scroll_ios_catches(px, py)) break;
        h->finger = e->tfinger.fingerID;
        h->dirty |= nk_pointer_move(px, py);
        h->dirty |= nk_pointer_down(px, py);
        break;
    case SDL_EVENT_FINGER_MOTION:
        finger_pos(h, &e->tfinger, &px, &py);
        if ((i = extra_finger(h, e))) { h->dirty |= nk_finger_move(i, px, py); }
        if (e->tfinger.fingerID != h->finger) break;
        h->dirty |= nk_pointer_move(px, py);
        break;
    case SDL_EVENT_FINGER_UP:
        finger_pos(h, &e->tfinger, &px, &py);
        if ((i = extra_finger(h, e))) { h->fingers[i] = 0; h->dirty |= nk_finger_up(i, px, py, false); }
        if (e->tfinger.fingerID != h->finger) break;
        h->finger = 0;
        h->dirty |= nk_pointer_up(px, py);
        /* A lifted finger hovers nothing: drop :hover/:active state. */
        h->dirty |= nk_pointer_leave();
        break;
    case SDL_EVENT_FINGER_CANCELED:
        /* The system took the touch (gesture, scroll view, alert): cancel the press, no click. */
        if ((i = extra_finger(h, e))) { h->fingers[i] = 0; h->dirty |= nk_finger_up(i, 0, 0, true); }
        if (e->tfinger.fingerID != h->finger) break;
        h->finger = 0;
        nk_pointer_cancel();
        h->dirty = true;
        break;
    /* A mouse or trackpad, for apps that ask for it in their Info.plist (its clicks come as touches otherwise). UIKit
       scrolls the page with its wheel. */
    case SDL_EVENT_MOUSE_MOTION:
        h->dirty |= nk_pointer_move(e->motion.x, e->motion.y);
        break;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
        if (e->button.button != SDL_BUTTON_LEFT) break;
        h->dirty |= nk_pointer_move(e->button.x, e->button.y);
        h->dirty |= nk_pointer_down(e->button.x, e->button.y);
        break;
    case SDL_EVENT_MOUSE_BUTTON_UP:
        if (e->button.button == SDL_BUTTON_LEFT) { h->dirty |= nk_pointer_up(e->button.x, e->button.y); }
        break;
    default:
        break;
    }
    return SDL_APP_CONTINUE;
}

/* Called by UIKit's display link every refresh. */
SDL_AppResult SDL_AppIterate(void *appstate)
{
    host_t *h = appstate;
    if (h->background) return SDL_APP_CONTINUE;
    void *fit = SDL_GetPointerProperty(SDL_GetWindowProperties(h->win), SDL_PROP_WINDOW_UIKIT_WINDOW_POINTER, NULL);
    if (fit && nk_orient_ios_fit(fit)) { h->dirty = true; }
    if (h->frames > 0 && h->taps_sent < h->ntap && SDL_GetTicks() >= h->taps_from)
    {
        int i = h->taps_sent;
        push_finger(h, h->tap_type[i], h->tap_id[i], h->tap_x[i], h->tap_y[i]);
        if (!h->tap_type[i]) { SDL_Log("nanokit: injected tap at %.0f,%.0f", h->tap_x[i], h->tap_y[i]); }
        h->taps_sent++;
        if (h->taps_sent < h->ntap && h->tap_wait[h->taps_sent]) { h->taps_from = SDL_GetTicks() + (Uint64)h->tap_wait[h->taps_sent]; }
    }
    if (h->frames > 0 && h->orient)
    {
        void *uiwindow = SDL_GetPointerProperty(SDL_GetWindowProperties(h->win), SDL_PROP_WINDOW_UIKIT_WINDOW_POINTER, NULL);
        SDL_Log("nanokit: orientation request %s: %d", h->orient, uiwindow && nk_orient_ios_request(uiwindow, h->orient));
        h->orient = NULL;
    }
    h->tick = true;     /* end_of_pass draws */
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
