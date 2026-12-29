/***************************************************************
**
** Nanokit Header File
**
** File         :  gpu.h
** Module       :  render
** Author       :  SH
** Created      :  2026-12-06 (YYYY-MM-DD)
** License      :  MIT
** Description  :  WebGPU device + window surface (SDL3)
**
***************************************************************/

#ifndef GPU_H
#define GPU_H

#ifdef __cplusplus
extern "C" {
#endif

/***************************************************************
** MARK: INCLUDES
***************************************************************/

#include <stdbool.h>
#include <webgpu/webgpu.h>
#include <nk_app.h>

/***************************************************************
** MARK: TYPEDEFS
***************************************************************/

typedef struct SDL_Window SDL_Window;
typedef struct SDL_Thread SDL_Thread;

typedef struct
{
    SDL_Window *window;         /* NULL when headless */
    void *metal_view;           /* Apple: SDL_MetalView whose CAMetalLayer backs the surface */
    WGPUInstance instance;
    WGPUSurface surface;
    WGPUAdapter adapter;
    WGPUDevice device;
    WGPUQueue queue;
    WGPUTextureFormat format;
    int width, height; /* current surface size in pixels */
    bool configured;
    nk_present_t present;       /* as nk_gpu_set_present left it */
    bool present_changed;       /* during a frame: configure after it */
    unsigned present_modes;     /* what the surface can do: bit nk_present_mode_t */
    bool low_latency;           /* present without waiting for vblank (used while live-resizing) */
    SDL_Thread *thread;         /* device init worker, until attach */
    WGPUTexture frame_tex;
    WGPUTextureView frame_view;
    WGPUTexture off_tex;        /* headless: persistent offscreen target */
    WGPUTextureView off_view;
    const nk_gpu_want_t *want;  /* what the app asked for, or NULL */
    bool readback;              /* set between start and attach: nk_gpu_save_frame_bmp of a window's frame */
    WGPUTexture app_tex[2];     /* nk_gpu_app_target: multisampled colour, depth */
    WGPUTextureView app_view[2];
    int app_w, app_h;
} nk_gpu_t;

/***************************************************************
** MARK: FUNCTION DEFS
***************************************************************/

/* window == NULL: headless, renders to an offscreen texture of width x height
   (no window, no surface); use nk_gpu_save_frame_bmp to look at the result. */
bool nk_gpu_init(nk_gpu_t *gpu, SDL_Window *window, int width, int height);

/* Same, in two steps so the slow part (adapter + device, ~200 ms) overlaps window creation:
   nk_gpu_start() returns at once; do other startup work; then nk_gpu_attach() waits for the
   device and binds the window (or headless width x height when window == NULL).
   want (may be NULL) must stay valid. */
void nk_gpu_start(nk_gpu_t *gpu, const nk_gpu_want_t *want);
bool nk_gpu_attach(nk_gpu_t *gpu, SDL_Window *window, int width, int height);
void nk_gpu_resize(nk_gpu_t *gpu, int width, int height);

/* Live resize: true = Mailbox/Immediate present (never blocks on vblank), false = Fifo. Reconfigures. */
void nk_gpu_set_low_latency(nk_gpu_t *gpu, bool on);

/* The app's choice; low latency overrides its mode while on. False: not available, vsync instead. */
bool nk_gpu_set_present(nk_gpu_t *gpu, const nk_present_t *present);

/* Acquire the next frame; returns its view (valid until nk_gpu_end_frame), or NULL if skipped. */
WGPUTextureView nk_gpu_begin_frame(nk_gpu_t *gpu);
void nk_gpu_end_frame(nk_gpu_t *gpu);

/* Between begin (which returned view) and end: what the app's draw hook gets, without dpr and t. */
nk_app_target_t nk_gpu_app_target(nk_gpu_t *gpu, WGPUTextureView view);
void nk_gpu_shutdown(nk_gpu_t *gpu);

/* Debug: write the current frame (call between begin and end) as a 32-bit BMP. */
bool nk_gpu_save_frame_bmp(nk_gpu_t *gpu, const char *path);

#ifdef __cplusplus
}
#endif

#endif /* GPU_H */
