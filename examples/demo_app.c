/***************************************************************
**
** Nanokit Example File
**
** File         :  demo_app.c
** Module       :  examples
** Author       :  SH
** Created      :  2026-12-09 (YYYY-MM-DD)
** License      :  MIT
** Description  :  Demo app: defines nk_app_def() for the pages in examples/pages. A JS command
**                 (demo.clicked) counts button clicks; on desktop a spinning WebGPU cube
**                 (cube.c) fills <canvas id="view"> and orbits when dragged.
**                 On the web, pages/cube.js draws the cube instead.
**
***************************************************************/

/***************************************************************
** MARK: INCLUDES
***************************************************************/

#include <nanokit.h>

#include <stdio.h>

#ifndef __EMSCRIPTEN__
#include "cube.h"
#endif

/***************************************************************
** MARK: CONSTANTS & MACROS
***************************************************************/

/***************************************************************
** MARK: TYPEDEFS
***************************************************************/

/***************************************************************
** MARK: STATIC VARIABLES
***************************************************************/

static int g_total;
static char g_json[32];

#ifndef __EMSCRIPTEN__
static cube_t g_cube;
#endif

/***************************************************************
** MARK: STATIC FUNCTION DEFS
***************************************************************/

/* demo.clicked: {count} in, {total} out. Shows a JS -> C round trip. */
static const char *cmd_clicked(const char *args_json, void *user)
{
    (void)args_json;
    (void)user;
    g_total++;
    snprintf(g_json, sizeof(g_json), "{\"total\":%d}", g_total);
    return g_json;
}

static void app_init(void *user)
{
    (void)user;
    nk_js_register("demo.clicked", cmd_clicked, NULL);
}

#ifndef __EMSCRIPTEN__
static void app_gpu_init(const nk_app_gpu_t *gpu, void *user)
{
    (void)user;
    cube_init(&g_cube, gpu->device, gpu->queue);
}

static bool app_frame(const nk_app_gpu_t *gpu, float dpr, double t, void *user)
{
    (void)user;
    return cube_sync(&g_cube, gpu->vg, "view", dpr, (float)t);
}

static void app_canvas_drag(const char *canvas_id, float dx, float dy, void *user)
{
    (void)canvas_id;
    (void)user;
    cube_drag(&g_cube, dx, dy);
}
#endif

/***************************************************************
** MARK: PUBLIC FUNCTIONS
***************************************************************/

const nk_app_def_t *nk_app_def(void)
{
    static const nk_app_def_t def =
    {
        .title = "nanokit",
        .width = 900,
        .height = 600,
        .init = app_init,
#ifndef __EMSCRIPTEN__
        .gpu_init = app_gpu_init,
        .frame = app_frame,
        .canvas_drag = app_canvas_drag,
#endif
    };
    return &def;
}
