/***************************************************************
**
** Nanokit Source File
**
** File         :  nk_host_desktop.c
** Module       :  host
** Author       :  SH
** Created      :  2026-12-09 (YYYY-MM-DD)
** License      :  MIT
** Description  :  Generic desktop host (Windows, macOS; provides main) for apps built with
**                 nanokit_add_app: SDL3 window with page-drawn titlebar, WebGPU, live
**                 resize, plus headless rendering. What differs per system is behind
**                 nk_window.h (nk_window_win.c, nk_window_mac.m).
**                 nanokit_host [--page name.html] [--selftest out.bmp]
**                 nanokit_host --shot out.bmp [--size WxH] [--page name.html] [--touch]
**                              [--click X,Y | --wheel X,Y,DY | --drag X,Y,DY | --type TEXT | --key [Ctrl+][Shift+]NAME |
**                               --finger down|move|up|cancel,ID,X,Y]...
**                 --type types into the focused field (same path as SDL text input) and prints the
**                 per-keystroke cost; --key presses a key (nk_key_from_name: Enter, Backspace, Left, a...).
**                 --finger: one step of one of several fingers (canvas_touch, or the page's pointer).
**                 --touch: drag-to-scroll input mode (nk_set_touch_input), also in a window.
**
***************************************************************/

/***************************************************************
** MARK: INCLUDES
***************************************************************/

#include <SDL3/SDL.h>
#include <nanokit.h>
#include <trace.h>
#include <render/gpu.h>
#include <render/nvg_wgpu.h>
#include "nk_input.h"
#include "nk_post.h"
#include "nk_window.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/***************************************************************
** MARK: CONSTANTS & MACROS
***************************************************************/

#define HOST_DEFAULT_W 900
#define HOST_DEFAULT_H 600
#define HOST_MAX_CLICKS 64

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
    nk_gpu_t *gpu;
    NVGcontext *vg;
    int frames;
    int mismatches; /* frames whose texture size != window pixel size */
    const nk_app_def_t *app;
    nk_app_gpu_t ag;
    bool animating; /* the app's frame hook asked for continuous rendering */
    bool redraw;    /* nk_app_redraw */
    bool skipped;   /* the last frame had no texture to draw into */
    bool fullscreen, want_fullscreen;
    Uint64 next;    /* nk_present_t.max_fps: when the next frame is due (SDL_GetTicksNS) */
} host_t;

/***************************************************************
** MARK: STATIC VARIABLES
***************************************************************/

static host_t g_host;

/***************************************************************
** MARK: STATIC FUNCTION DEFS
***************************************************************/

/* Per-stage frame timing (ms accumulated), printed by --selftest. */
static double g_t[5];
static float g_shot_scale = 1.0f;   /* --scale: device pixels per page unit of --shot */
static double now_ms(void) { return (double)SDL_GetTicksNS() / 1e6; }

/* The app's own picture, which the page is then drawn over. */
static bool app_draw(const nk_app_def_t *app, const nk_app_gpu_t *ag, nk_gpu_t *gpu, WGPUTextureView v, float dpr, double t)
{
    if (!app->draw) { return false; }
    nk_app_target_t target = nk_gpu_app_target(gpu, v);
    target.dpr = dpr;
    target.t = t;
    return app->draw(ag, &target, app->user_data);
}

static nk_app_gpu_t app_gpu(const nk_gpu_t *gpu, NVGcontext *vg)
{
    return (nk_app_gpu_t){ .device = gpu->device, .queue = gpu->queue, .vg = vg, .adapter = gpu->adapter, .format = gpu->format };
}

static int frame(host_t *h, const char *shot)
{
    double t0 = now_ms(), t1, t2, t3, t4;
    h->redraw = false;
    if (h->app->draw && (SDL_GetWindowFlags(h->win) & SDL_WINDOW_MINIMIZED))
    {
        h->skipped = true;
        return 0;
    }
    static const float clear[4] = { 0.1f, 0.11f, 0.13f, 1 };
    WGPUTextureView v = nk_gpu_begin_frame(h->gpu);
    h->skipped = !v;
    if (!v) { return 0; }
    t1 = now_ms();
    int pw, ph;
    SDL_GetWindowSizeInPixels(h->win, &pw, &ph);
    if ((int)wgpuTextureGetWidth(h->gpu->frame_tex) != pw || (int)wgpuTextureGetHeight(h->gpu->frame_tex) != ph) { h->mismatches++; }
    float dpr = nk_window_scale(h->win);
    nvg_wgpu_set_target(h->vg, v, h->gpu->width, h->gpu->height, h->app->draw ? NULL : clear);
    nvgBeginFrame(h->vg, h->gpu->width / dpr, h->gpu->height / dpr, dpr);
    nk_layout(h->gpu->width / dpr, h->gpu->height / dpr);
    double t = (double)SDL_GetTicksNS() / 1e9;
    h->animating = h->app->frame && h->app->frame(&h->ag, dpr, t, h->app->user_data);
    h->animating |= app_draw(h->app, &h->ag, h->gpu, v, dpr, t);
    h->animating |= nk_tick(t);   /* scroll momentum, indicator fade */
    t2 = now_ms();
    nk_paint();
    t3 = now_ms();
    nvgEndFrame(h->vg);
    t4 = now_ms();
    if (shot) { nk_gpu_save_frame_bmp(h->gpu, shot); }
    nk_gpu_end_frame(h->gpu);
    g_t[0] += t1 - t0; g_t[1] += t2 - t1; g_t[2] += t3 - t2; g_t[3] += t4 - t3; g_t[4] += now_ms() - t4;
    h->frames++;
    return 1;
}

/* Page units per unit of SDL's window coordinates. */
static float page_unit(SDL_Window *win)
{
    return SDL_GetWindowPixelDensity(win) / nk_window_scale(win);
}

/* max_fps: wait until the next frame is due. Before the events are read, so that it draws the newest input. */
static void pace(host_t *h)
{
    float fps = h->gpu->present.max_fps;
    if (fps <= 0.0f) { return; }
    Uint64 now = SDL_GetTicksNS(), step = (Uint64)(1e9 / fps);
    if (h->next < now || h->next > now + step) { h->next = now; }     /* late, or the first */
    if (h->next > now) { SDL_DelayPrecise(h->next - now); }
    h->next += step;
}

/* Only between frames: the window changes, and draws, before the call returns. */
static void apply_fullscreen(host_t *h)
{
    if (h->fullscreen == h->want_fullscreen) { return; }
    h->fullscreen = h->want_fullscreen;
    if (!nk_window_set_fullscreen(h->win, h->want_fullscreen)) { fprintf(stderr, "full screen: %s\n", SDL_GetError()); }
}

/* --selftest, after the resizing: full screen and back must give the display's size and the old one; then how fast
   each way of presenting goes. */
static void selftest_present(host_t *h)
{
    static const char *const names[] = { "vsync", "latest", "now" };
    int w0 = h->gpu->width, h0 = h->gpu->height;
    for (int on = 1; on >= 0; on--)
    {
        h->want_fullscreen = on;
        apply_fullscreen(h);
        for (int k = 0; k < 100; k++) { SDL_PumpEvents(); SDL_Delay(10); }
        frame(h, NULL);
        const SDL_DisplayMode *m = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(h->win));
        printf("full screen %s: %dx%d (display %dx%d at %.2f Hz, before %dx%d), page scale %.2f\n", on ? "on" : "off", h->gpu->width, h->gpu->height,
               m ? m->w : 0, m ? m->h : 0, m ? (double)m->refresh_rate : 0.0, w0, h0, (double)nk_window_scale(h->win));
    }
    for (int mode = NK_PRESENT_VSYNC; mode <= NK_PRESENT_NOW; mode++)
    {
        if (!nk_gpu_set_present(h->gpu, &(nk_present_t){ .mode = (nk_present_mode_t)mode })) { printf("present %s: not available\n", names[mode]); continue; }
        double t0 = now_ms();
        for (int k = 0; k < 240; k++) { SDL_PumpEvents(); frame(h, NULL); }
        printf("present %s: %.1f frames per second\n", names[mode], 240e3 / (now_ms() - t0));
    }
    nk_gpu_set_present(h->gpu, &(nk_present_t){ .mode = NK_PRESENT_VSYNC, .max_fps = 50.0f });
    double t0 = now_ms();
    for (int k = 0; k < 100; k++) { pace(h); frame(h, NULL); }
    printf("max_fps 50: %.1f frames per second\n", 100e3 / (now_ms() - t0));
}

static void redraw(void *user)
{
    frame(user, NULL);
}

/* Called synchronously whenever SDL generates an event, including from inside the
   OS modal size/move loop where the normal event loop is blocked. */
static bool on_event(void *user, SDL_Event *e)
{
    host_t *h = user;
    /* One render per real size change; nk_gpu_begin_frame re-syncs the surface to the window. */
    if (e->type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED)
    {
        if (e->window.data1 != h->gpu->width || e->window.data2 != h->gpu->height)
        {
            frame(h, NULL);
        }
    }
    else if (e->type == SDL_EVENT_WINDOW_EXPOSED && (e->window.data1 != 1 || h->animating))
    {
        /* data1 == 1 is SDL's live-resize/move timer tick (~64/s). Nothing changed, so skip it,
           unless the page animates: the main loop is blocked inside the modal loop, so the tick
           is the only thing keeping a canvas moving while the window is dragged or resized. */
        frame(h, NULL);
    }
    return true;
}

/* Custom window chrome: the page draws the titlebar. SDL asks us what each point is. */
static SDL_HitTestResult hit_test(SDL_Window *win, const SDL_Point *p, void *user)
{
    (void)user;
    int w, h;
    /* Nothing to drag, and a press of a captured mouse is no press on what happens to be under it. */
    if ((SDL_GetWindowFlags(win) & SDL_WINDOW_FULLSCREEN) || SDL_GetWindowRelativeMouseMode(win)) { return SDL_HITTEST_NORMAL; }
    SDL_GetWindowSize(win, &w, &h);
    if (!(SDL_GetWindowFlags(win) & SDL_WINDOW_MAXIMIZED))
    {
        const int b = (int)(6.0f / page_unit(win));
        bool l = p->x < b, r = p->x >= w - b, t = p->y < b, bt = p->y >= h - b;
        if (t && l) { return SDL_HITTEST_RESIZE_TOPLEFT; }
        if (t && r) { return SDL_HITTEST_RESIZE_TOPRIGHT; }
        if (bt && l) { return SDL_HITTEST_RESIZE_BOTTOMLEFT; }
        if (bt && r) { return SDL_HITTEST_RESIZE_BOTTOMRIGHT; }
        if (t) { return SDL_HITTEST_RESIZE_TOP; }
        if (bt) { return SDL_HITTEST_RESIZE_BOTTOM; }
        if (l) { return SDL_HITTEST_RESIZE_LEFT; }
        if (r) { return SDL_HITTEST_RESIZE_RIGHT; }
    }
    float unit = page_unit(win);
    return nk_region_at((float)p->x * unit, (float)p->y * unit) == NK_REGION_DRAG ? SDL_HITTEST_DRAGGABLE : SDL_HITTEST_NORMAL;
}

static void on_action(const char *action, void *user)
{
    SDL_Window *win = user;
    if (!strcmp(action, "window-minimize")) { SDL_MinimizeWindow(win); }
    else if (!strcmp(action, "window-maximize"))
    {
        if (nk_app_is_fullscreen()) { nk_app_set_fullscreen(false); }
        else if (SDL_GetWindowFlags(win) & SDL_WINDOW_MAXIMIZED) { SDL_RestoreWindow(win); } else { SDL_MaximizeWindow(win); }
    }
    else if (!strcmp(action, "window-fullscreen")) { nk_app_set_fullscreen(!nk_app_is_fullscreen()); }
    else if (!strcmp(action, "window-close")) { SDL_Event q = { .type = SDL_EVENT_QUIT }; SDL_PushEvent(&q); }
}

/* SDL key -> nanokit key (NONE for keys nanokit doesn't use). */
static nk_key_t map_key(SDL_Keycode k)
{
    switch (k)
    {
    case SDLK_RETURN: case SDLK_KP_ENTER: return NK_KEY_ENTER;
    case SDLK_ESCAPE: return NK_KEY_ESCAPE;
    case SDLK_BACKSPACE: return NK_KEY_BACKSPACE;
    case SDLK_DELETE: return NK_KEY_DELETE;
    case SDLK_TAB: return NK_KEY_TAB;
    case SDLK_LEFT: return NK_KEY_LEFT;
    case SDLK_RIGHT: return NK_KEY_RIGHT;
    case SDLK_UP: return NK_KEY_UP;
    case SDLK_DOWN: return NK_KEY_DOWN;
    case SDLK_HOME: return NK_KEY_HOME;
    case SDLK_END: return NK_KEY_END;
    case SDLK_PAGEUP: return NK_KEY_PAGE_UP;
    case SDLK_PAGEDOWN: return NK_KEY_PAGE_DOWN;
    case SDLK_A: return NK_KEY_A;
    case SDLK_C: return NK_KEY_C;
    case SDLK_V: return NK_KEY_V;
    case SDLK_X: return NK_KEY_X;
    case SDLK_Z: return NK_KEY_Z;
    default: return NK_KEY_NONE;
    }
}

static unsigned map_mods(SDL_Keymod m)
{
    return ((m & SDL_KMOD_SHIFT) ? NK_MOD_SHIFT : 0u) | ((m & SDL_KMOD_CTRL) ? NK_MOD_CTRL : 0u) | ((m & SDL_KMOD_ALT) ? NK_MOD_ALT : 0u);
}

#if defined(__APPLE__)
/* The Mac's editing shortcuts in nanokit's (Windows) terms: Cmd+letter is Ctrl+letter, Option moves and deletes by
   word, Cmd+left/right go to the ends of the line and Cmd+up/down to those of the text. */
static void mac_shortcut(nk_key_t *key, unsigned *mods, SDL_Keymod m)
{
    bool cmd = (m & SDL_KMOD_GUI) != 0, letter = *key >= NK_KEY_A && *key <= NK_KEY_Z;
    if (cmd && letter) { *mods |= NK_MOD_CTRL; }
    else if (cmd && (*key == NK_KEY_LEFT || *key == NK_KEY_RIGHT)) { *key = *key == NK_KEY_LEFT ? NK_KEY_HOME : NK_KEY_END; }
    else if (cmd && (*key == NK_KEY_UP || *key == NK_KEY_DOWN)) { *key = *key == NK_KEY_UP ? NK_KEY_HOME : NK_KEY_END; *mods |= NK_MOD_CTRL; }
    else if ((*mods & NK_MOD_ALT) && (*key == NK_KEY_LEFT || *key == NK_KEY_RIGHT || *key == NK_KEY_BACKSPACE || *key == NK_KEY_DELETE))
    {
        *mods = (*mods & ~(unsigned)NK_MOD_ALT) | NK_MOD_CTRL;
    }
}
#endif

/* Copy the focused field's selection to the SDL clipboard. */
static bool copy_selection(void)
{
    size_t n = 0;
    const char *sel = nk_selection_text(&n);
    char *z = sel ? SDL_malloc(n + 1) : NULL;
    if (!z) { return false; }
    memcpy(z, sel, n);
    z[n] = '\0';
    SDL_SetClipboardText(z);
    SDL_free(z);
    return true;
}

/* A key press: JS keydown + editing in nanokit, then the clipboard shortcuts unless prevented. */
static bool handle_key(SDL_Keycode k, SDL_Keymod m)
{
    nk_key_t key = map_key(k);
    unsigned mods = map_mods(m);
    if (key == NK_KEY_NONE) { return false; }
#if defined(__APPLE__)
    mac_shortcut(&key, &mods, m);
#endif
    bool prevented = false;
    bool dirty = nk_key_down(key, mods, &prevented);
    if (prevented || !(mods & NK_MOD_CTRL)) { return dirty; }
    if (key == NK_KEY_C) { copy_selection(); }
    else if (key == NK_KEY_X) { if (copy_selection()) { dirty |= nk_text_input(""); } }
    else if (key == NK_KEY_V && SDL_HasClipboardText())
    {
        char *t = SDL_GetClipboardText();
        if (t) { dirty |= nk_text_input(t); SDL_free(t); }
    }
    return dirty;
}

/* SDL text input (IME, key repeat, layouts) runs only while a field is focused. */
static void sync_text_input(SDL_Window *win)
{
    nk_focus_info_t fi;
    bool want = nk_focus_info(&fi);
    if (want)
    {
        float s = 1.0f / page_unit(win);
        SDL_Rect r = { (int)(fi.content.x * s), (int)(fi.content.y * s), (int)(fi.content.w * s), (int)(fi.content.h * s) };
        if (!SDL_TextInputActive(win)) { SDL_StartTextInput(win); }
        SDL_SetTextInputArea(win, &r, 0);
    }
    else if (SDL_TextInputActive(win)) { SDL_StopTextInput(win); }
}

/* Parse "[Ctrl+][Shift+][Alt+]Name" for --key. */
static nk_key_t parse_key(const char *s, unsigned *mods)
{
    *mods = 0;
    for (;;)
    {
        if (!SDL_strncasecmp(s, "ctrl+", 5)) { *mods |= NK_MOD_CTRL; s += 5; }
        else if (!SDL_strncasecmp(s, "shift+", 6)) { *mods |= NK_MOD_SHIFT; s += 6; }
        else if (!SDL_strncasecmp(s, "alt+", 4)) { *mods |= NK_MOD_ALT; s += 4; }
        else { break; }
    }
    return nk_key_from_name(s);
}

/* One step of a finger, "phase,id,x,y": the canvas's, or the pointer of the page for the first finger on it. */
static void headless_finger(const char *step)
{
    static int page_finger = -1;
    static const struct { const char *name; Uint32 type; } phases[] =
    {
        { "down", SDL_EVENT_FINGER_DOWN }, { "move", SDL_EVENT_FINGER_MOTION }, { "up", SDL_EVENT_FINGER_UP }, { "cancel", SDL_EVENT_FINGER_CANCELED },
    };
    char name[16];
    int id;
    float x, y;
    Uint32 type = 0;
    bool redraw = false;
    if (sscanf(step, "%15[a-z],%d,%f,%f", name, &id, &x, &y) == 4)
    {
        for (int i = 0; i < 4; i++) { if (!strcmp(name, phases[i].name)) { type = phases[i].type; } }
    }
    if (!type) { fprintf(stderr, "--finger: '%s'\n", step); return; }
    if (nk_input_finger(type, 1, (Uint64)id, x, y, 1.0f, now_ms() / 1000.0, &redraw)) { return; }
    if (type == SDL_EVENT_FINGER_DOWN && page_finger < 0) { page_finger = id; nk_pointer_move(x, y); nk_pointer_down(x, y); return; }
    if (id != page_finger)      /* the others: their number is their pointerId */
    {
        if (type == SDL_EVENT_FINGER_DOWN) { nk_finger_down(id, x, y); }
        else if (type == SDL_EVENT_FINGER_MOTION) { nk_finger_move(id, x, y); }
        else { nk_finger_up(id, x, y, type == SDL_EVENT_FINGER_CANCELED); }
        return;
    }
    if (type == SDL_EVENT_FINGER_MOTION) { nk_pointer_move(x, y); return; }
    page_finger = -1;
    if (type == SDL_EVENT_FINGER_UP) { nk_pointer_up(x, y); nk_pointer_leave(); }
    else { nk_pointer_cancel(); }
}

/* One offscreen frame; returns the CPU ms spent in layout + paint + NanoVG flush. */
static double headless_render(nk_gpu_t *gpu, NVGcontext *vg, const nk_app_def_t *app, const nk_app_gpu_t *ag, int w, int h, const char *out)
{
    const float clear[4] = { 1, 1, 1, 1 };
    WGPUTextureView v = nk_gpu_begin_frame(gpu);
    nvg_wgpu_set_target(vg, v, gpu->width, gpu->height, app->draw ? NULL : clear);
    double t0 = now_ms();
    nvgBeginFrame(vg, (float)w, (float)h, g_shot_scale);
    nk_layout((float)w, (float)h);
    if (app->frame) { app->frame(ag, g_shot_scale, 0.7, app->user_data); }
    app_draw(app, ag, gpu, v, g_shot_scale, 0.7);
    nk_paint();
    nvgEndFrame(vg);
    double t1 = now_ms();
    if (out) { nk_gpu_save_frame_bmp(gpu, out); }
    nk_gpu_end_frame(gpu);
    return t1 - t0;
}

/* Headless: lay out and render the page offscreen (no window), save a BMP. Input steps run in
   order before the shot: --click X,Y (a left click, to check JS/hover states), --wheel X,Y,DY
   (a wheel scroll by DY page units), --drag X,Y,DY (press, move DY in steps, release). */
static int run_headless(const nk_app_def_t *app, const char *out, int w, int h, const char *page, const float *cx, const float *cy, const float *cd, const char *ck, const char *const *cs, int nclick)
{
    double t_start = now_ms();
    static nk_gpu_t gpu;
    nk_gpu_start(&gpu, app->gpu_want);
    if (!nk_gpu_attach(&gpu, NULL, (int)((float)w * g_shot_scale), (int)((float)h * g_shot_scale))) { fprintf(stderr, "gpu init failed\n"); return 1; }
    NVGcontext *vg = nvg_wgpu_create(gpu.device, gpu.queue, gpu.format);
    nk_app_gpu_t ag = app_gpu(&gpu, vg);
    nk_set_page_transparent(app->draw != NULL);
    if (!nk_init(vg, NULL, NULL)) { fprintf(stderr, "font load failed\n"); return 1; }
    /* nk_app_post works headless too: posts queue as SDL events and run during --wait. */
    if (SDL_InitSubSystem(SDL_INIT_EVENTS)) { nk_post_init(); }
    nk_input_init(app, NULL, 0.0);
    if (app->init) { app->init(app->user_data); }
    if (app->gpu_init) { app->gpu_init(&ag, app->user_data); }
    nk_set_resources(app_res, app_res_count);
    if (!nk_load_resource(page)) { fprintf(stderr, "load failed\n"); return 1; }
    nk_layout((float)w, (float)h);
    for (int i = 0; i < nclick; i++)
    {
        if (ck[i] == 'f') { headless_finger(cs[i]); }
        else if (ck[i] == 'w') { nk_wheel(cx[i], cy[i], 0.0f, cd[i]); }
        else if (ck[i] == 'W')
        {
            /* --wait MS: run posted callbacks (background work finishing) for MS milliseconds. */
            double until = now_ms() + cd[i];
            while (now_ms() < until)
            {
                SDL_Event e;
                while (SDL_PollEvent(&e)) { nk_post_dispatch(&e); }
                SDL_Delay(5);
            }
        }
        else if (ck[i] == 't')
        {
            /* One code point per keystroke, each followed by a full offscreen frame, like a real typist. */
            double edit_ms = 0.0, paint_ms = 0.0, worst = 0.0;
            int keys = 0;
            for (const char *p = cs[i]; *p;)
            {
                char cp[8] = { 0 };
                int n = 1;
                while (n < 4 && ((unsigned char)p[n] & 0xC0) == 0x80) { n++; }
                memcpy(cp, p, (size_t)n);
                p += n;
                double t0 = now_ms();
                nk_text_input(cp);
                double t1 = now_ms();
                double pm = headless_render(&gpu, vg, app, &ag, w, h, NULL);
                edit_ms += t1 - t0;
                paint_ms += pm;
                worst = (t1 - t0 + pm) > worst ? (t1 - t0 + pm) : worst;
                keys++;
            }
            if (keys) { printf("--type: %d keys, per key: edit %.3f ms + layout/paint %.3f ms (worst %.3f ms)\n", keys, edit_ms / keys, paint_ms / keys, worst); }
        }
        else if (ck[i] == 'k')
        {
            unsigned mods;
            nk_key_t key = parse_key(cs[i], &mods);
            if (key == NK_KEY_NONE) { fprintf(stderr, "--key: unknown key '%s'\n", cs[i]); }
            double t0 = now_ms();
            nk_key_down(key, mods, NULL);
            double t1 = now_ms();
            double pm = headless_render(&gpu, vg, app, &ag, w, h, NULL);
            printf("--key %s: %.3f ms + layout/paint %.3f ms\n", cs[i], t1 - t0, pm);
        }
        else if (ck[i] == 'd')
        {
            nk_pointer_move(cx[i], cy[i]); nk_pointer_down(cx[i], cy[i]);
            for (int k = 1; k <= 10; k++) { nk_pointer_move(cx[i], cy[i] + cd[i] * (float)k / 10.0f); }
            nk_pointer_up(cx[i], cy[i] + cd[i]);
        }
        else { nk_pointer_move(cx[i], cy[i]); nk_pointer_down(cx[i], cy[i]); nk_pointer_up(cx[i], cy[i]); }
        nk_layout((float)w, (float)h);
    }
    headless_render(&gpu, vg, app, &ag, w, h, out);
    double mb, peak_mb;
    nk_window_memory(&mb, &peak_mb);
    printf("peak working set: %.1f MB, process time to frame: %.0f ms\n", peak_mb, now_ms() - t_start);
    return 0;
}

/***************************************************************
** MARK: PUBLIC FUNCTIONS
***************************************************************/

void nk_app_redraw(void)
{
    g_host.redraw = true;
}

bool nk_app_set_present(const nk_present_t *present)
{
    return g_host.gpu && nk_gpu_set_present(g_host.gpu, present);
}

bool nk_app_can_present(nk_present_mode_t mode)
{
    return g_host.gpu && (g_host.gpu->present_modes & (1u << mode)) != 0;
}

float nk_app_refresh_rate(void)
{
    const SDL_DisplayMode *m = g_host.win ? SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(g_host.win)) : NULL;
    return m ? m->refresh_rate : 0.0f;
}

void nk_app_set_fullscreen(bool on)
{
    g_host.want_fullscreen = on;
}

bool nk_app_is_fullscreen(void)
{
    return g_host.win && (SDL_GetWindowFlags(g_host.win) & SDL_WINDOW_FULLSCREEN) != 0;
}

int main(int argc, char **argv)
{
    nk_window_console();
    double t0 = now_ms();
    const nk_app_def_t *app = nk_app_def();
    const int win_w = app->width > 0 ? app->width : HOST_DEFAULT_W, win_h = app->height > 0 ? app->height : HOST_DEFAULT_H;
    const char *shot = NULL, *page = nk_app_entry, *headless = NULL; /* --selftest out.bmp, --shot out.bmp, --page name.html */
    int sw = win_w, sh = win_h, nclick = 0;
    float cx[HOST_MAX_CLICKS], cy[HOST_MAX_CLICKS], cd[HOST_MAX_CLICKS];
    char ck[HOST_MAX_CLICKS];
    const char *cs[HOST_MAX_CLICKS] = { 0 };
    for (int i = 1; i < argc; i++)
    {
        if (!strcmp(argv[i], "--touch")) { nk_set_touch_input(true); continue; }
        if (i + 1 >= argc) { break; }
        if (!strcmp(argv[i], "--selftest")) { shot = argv[++i]; }
        else if (!strcmp(argv[i], "--shot")) { headless = argv[++i]; }
        else if (!strcmp(argv[i], "--size")) { sscanf(argv[++i], "%dx%d", &sw, &sh); }
        else if (!strcmp(argv[i], "--scale")) { float s = (float)atof(argv[++i]); g_shot_scale = SDL_clamp(s, 0.25f, 8.0f); }
        else if (!strcmp(argv[i], "--page")) { page = argv[++i]; }
        else if (!strcmp(argv[i], "--click") && nclick < HOST_MAX_CLICKS) { ck[nclick] = 'c'; sscanf(argv[++i], "%f,%f", &cx[nclick], &cy[nclick]); nclick++; }
        else if ((!strcmp(argv[i], "--type") || !strcmp(argv[i], "--key") || !strcmp(argv[i], "--finger")) && nclick < HOST_MAX_CLICKS)
        {
            ck[nclick] = argv[i][2];
            cs[nclick++] = argv[++i];
        }
        else if (!strcmp(argv[i], "--wait") && nclick < HOST_MAX_CLICKS)
        {
            ck[nclick] = 'W';
            cd[nclick++] = (float)atof(argv[++i]);
        }
        else if ((!strcmp(argv[i], "--wheel") || !strcmp(argv[i], "--drag")) && nclick < HOST_MAX_CLICKS)
        {
            ck[nclick] = argv[i][2];
            cd[nclick] = 0.0f;
            sscanf(argv[++i], "%f,%f,%f", &cx[nclick], &cy[nclick], &cd[nclick]);
            nclick++;
        }
    }
    if (headless) { return run_headless(app, headless, sw, sh, page, cx, cy, cd, ck, cs, nclick); }
    nk_trace("main entered");
    static nk_gpu_t gpu;
    nk_gpu_start(&gpu, app->gpu_want); /* adapter + device (~200 ms) init on a worker thread while we set up the window */
    SDL_SetHint(SDL_HINT_WINDOWS_ERASE_BACKGROUND_MODE, "2"); /* strip revealed while growing is black, not white */
    if (!SDL_Init(SDL_INIT_VIDEO)) { return 1; }
    nk_post_init();
    nk_trace("sdl init");
    gpu.readback = shot != NULL;
    SDL_Window *win = nk_window_create(app->title ? app->title : "nanokit", win_w, win_h, app->scale_page);
    if (!win || !nk_gpu_attach(&gpu, win, 0, 0)) { fprintf(stderr, "gpu init failed\n"); return 1; }
    nk_trace("gpu ready");
    host_t *h = &g_host;
    *h = (host_t){ .win = win, .gpu = &gpu, .vg = nvg_wgpu_create(gpu.device, gpu.queue, gpu.format), .app = app };
    h->ag = app_gpu(&gpu, h->vg);
    nk_set_page_transparent(app->draw != NULL);
    if (!nk_init(h->vg, NULL, NULL)) { return 1; }
    nk_trace("nvg created");
    nk_input_init(app, win, 0.0);
    if (app->init) { app->init(app->user_data); }
    if (app->gpu_init) { app->gpu_init(&h->ag, app->user_data); }
    nk_set_resources(app_res, app_res_count);
    if (!nk_load_resource(page)) { fprintf(stderr, "load failed\n"); return 1; }

    nk_trace("page loaded");
    nk_window_set_page_chrome(win, nk_has_action("window-close"));
    frame(h, NULL);
    nk_trace("first frame presented");
    SDL_ShowWindow(win); /* shown only once there is something to see: no black-window phase */
    nk_trace("window shown");
    double mb, peak_mb;
    nk_window_memory(&mb, &peak_mb);
    printf("process start -> first frame: %.0f ms, working set: %.1f MB\n", now_ms() - t0, mb);
    nk_window_ready(win, &gpu, redraw, h);
    SDL_AddEventWatch(on_event, h);
    SDL_SetWindowHitTest(win, hit_test, NULL);
    nk_set_action_handler(on_action, win);
    nk_input_start_gamepads();

    if (shot)
    {
        int before = h->frames;
        for (int i = 0; i < 60; i++)
        {
            nk_window_set_size(win, win_w - i * 5, win_h - i * 3);
            for (int k = 0; k < 10; k++) { SDL_PumpEvents(); SDL_Delay(10); }
        }
        int nf = h->frames - before;
        printf("per frame ms: begin %.2f layout %.2f paint %.2f nvg-flush %.2f present %.2f\n", g_t[0] / nf, g_t[1] / nf, g_t[2] / nf, g_t[3] / nf, g_t[4] / nf);
        printf("frames rendered by the live-resize watch during 4 resizes: %d, final size %dx%d, size mismatches: %d\n", h->frames - before, gpu.width, gpu.height, h->mismatches);
        selftest_present(h);
        frame(h, shot);
        return 0;
    }
    bool run = true;
    while (run)
    {
        SDL_Event e;
        apply_fullscreen(h);
        bool dirty = h->redraw;
        /* An app whose frame hook returns true animates: wake every ms and let vsync (Fifo) pace the frames. */
        /* A focused text field needs a frame at each caret blink (~2/s), not continuous rendering. */
        int wake = nk_wake_ms();
        /* An app that draws the window itself doesn't wait at all: its display may show a frame every few ms. */
        /* No frame while the window is covered or minimised: then don't spin. */
        if (h->animating && !h->skipped) { pace(h); }
        bool poll = dirty || (h->animating && h->app->draw && !h->skipped);
        bool got = poll ? SDL_PollEvent(&e) : h->animating ? SDL_WaitEventTimeout(&e, h->skipped ? 10 : 1) : (wake >= 0 ? SDL_WaitEventTimeout(&e, wake) : SDL_WaitEvent(&e));
        if (!got) { if (dirty || h->animating || wake >= 0) { frame(h, NULL); continue; } break; }
        do
        {
            if (nk_post_dispatch(&e)) { dirty = true; continue; }
            nk_input_to_page(&e, page_unit(win));
            if (nk_input_event(&e, &dirty)) { continue; }
            switch (e.type)
            {
            case SDL_EVENT_QUIT: run = false; break;
            case SDL_EVENT_MOUSE_MOTION:
                dirty |= nk_pointer_move(e.motion.x, e.motion.y);
                break;
            case SDL_EVENT_MOUSE_BUTTON_DOWN:
                if (e.button.button == SDL_BUTTON_LEFT) { dirty |= nk_pointer_down(e.button.x, e.button.y); }
                break;
            case SDL_EVENT_MOUSE_BUTTON_UP:
                if (e.button.button == SDL_BUTTON_LEFT) { dirty |= nk_pointer_up(e.button.x, e.button.y); }
                break;
            case SDL_EVENT_WINDOW_ENTER_FULLSCREEN:
            case SDL_EVENT_WINDOW_LEAVE_FULLSCREEN:
                /* also what the system did by itself (the Mac's green button) */
                h->fullscreen = h->want_fullscreen = e.type == SDL_EVENT_WINDOW_ENTER_FULLSCREEN;
                nk_js_emit("fullscreen", e.type == SDL_EVENT_WINDOW_ENTER_FULLSCREEN ? "true" : "false");
                dirty = true;
                break;
            case SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED: dirty = true; break;
            case SDL_EVENT_WINDOW_MOUSE_LEAVE: dirty |= nk_pointer_leave(); break;
            case SDL_EVENT_KEY_DOWN: dirty |= handle_key(e.key.key, e.key.mod); break;
            case SDL_EVENT_TEXT_INPUT: dirty |= nk_text_input(e.text.text); break;
            case SDL_EVENT_MOUSE_WHEEL:
            {
                /* SDL: positive y = away from the user = scroll up. ~3 lines of 16 px per notch, as browsers. */
                float sgn = e.wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -1.0f : 1.0f;
                dirty |= nk_wheel(e.wheel.mouse_x, e.wheel.mouse_y, sgn * e.wheel.x * 48.0f, -sgn * e.wheel.y * 48.0f);
                break;
            }
            default: break;
            }
        } while (SDL_PollEvent(&e));
        apply_fullscreen(h);
        sync_text_input(win);
        if (dirty || h->redraw || h->animating || !h->frames) { frame(h, NULL); }
    }
    SDL_RemoveEventWatch(on_event, h);
    nvg_wgpu_delete(h->vg);
    nk_gpu_shutdown(&gpu);
    SDL_Quit();
    return 0;
}
