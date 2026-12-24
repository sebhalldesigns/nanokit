/***************************************************************
**
** Nanokit Header File
**
** File         :  nk_app.h
** Module       :  app
** Author       :  SH
** Created      :  2026-12-09 (YYYY-MM-DD)
** License      :  MIT
** Description  :  App-hosting API: an app describes itself with one nk_app_def_t and
**                 nanokit supplies main() on desktop and the module glue on the web
**
***************************************************************/

#ifndef NK_APP_H
#define NK_APP_H

#ifdef __cplusplus
extern "C" {
#endif

/***************************************************************
** MARK: INCLUDES
***************************************************************/

#include <stdbool.h>
#include <nanovg.h>

#ifndef __EMSCRIPTEN__
#include <webgpu/webgpu.h>
#endif

/***************************************************************
** MARK: TYPEDEFS
***************************************************************/

#ifdef __EMSCRIPTEN__
/* The browser owns the GPU on the web; the GPU hooks never run there. */
typedef void *WGPUDevice;
typedef void *WGPUQueue;
#endif

/* What the desktop host hands to the GPU hooks. */
typedef struct nk_app_gpu_t
{
    WGPUDevice device;
    WGPUQueue queue;
    NVGcontext *vg;
} nk_app_gpu_t;

/* Every hook is optional (NULL = none). */
typedef struct nk_app_def_t
{
    const char *title;
    int width, height;                      /* initial window size (0 = 900x600) */
    void *user_data;

    /* Register JS commands (nk_js_register) and start the app's core. Desktop and web. */
    void (*init)(void *user_data);

    /* Desktop: once the GPU is up, before the page loads. */
    void (*gpu_init)(const nk_app_gpu_t *gpu, void *user_data);

    /* Desktop: each frame after layout, before paint. Render <canvas> content here
       (nk_canvas_rect / nk_canvas_set_image). dpr = device pixels per page unit, t = seconds.
       Return true to keep animating (the host then renders continuously). */
    bool (*frame)(const nk_app_gpu_t *gpu, float dpr, double t, void *user_data);

    /* Desktop: a left-button drag that started inside a <canvas>; dx, dy in page units. */
    void (*canvas_drag)(const char *canvas_id, float dx, float dy, void *user_data);

    /* Mobile (iOS): the app is about to go to the background (rendering stops; save state
       here) and has come back to the foreground (the host redraws after this). */
    void (*suspend)(void *user_data);
    void (*resume)(void *user_data);

    /* Mobile (iOS): the page did not load. Point the resources somewhere else (nk_resources_set_dir) and
       return true to load it once more; false (or no hook) ends the app. */
    bool (*page_failed)(void *user_data);
    /* Mobile (iOS): the first frame of the page is on the screen. */
    void (*page_shown)(void *user_data);
} nk_app_def_t;

/***************************************************************
** MARK: FUNCTION DEFS
***************************************************************/

/* Thread-safe: run fn(user) on the UI thread soon (between events), then redraw. For background
   work (sync, sensors) that must touch the page, e.g. nk_js_emit. Desktop and iOS hosts. */
typedef void (*nk_app_post_fn)(void *user);
void nk_app_post(nk_app_post_fn fn, void *user);

/* Defined by the app, exactly once. Must return the same pointer every time. */
const nk_app_def_t *nk_app_def(void);

#ifdef __cplusplus
}
#endif

#endif /* NK_APP_H */
