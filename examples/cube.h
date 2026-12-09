/* Demo viewport content: a lit, spinning cube rendered offscreen with WebGPU (4x MSAA + depth).
   Stands in for the app's real 3D view; the pattern is: render to a texture, hand the view to
   nanokit (nvg_wgpu_wrap_view + nk_canvas_set_image). */
#ifndef CUBE_H
#define CUBE_H

#include <webgpu/webgpu.h>
#include <stdbool.h>
#include <nanokit.h>
#include <render/nvg_wgpu.h>

typedef struct
{
    WGPUDevice device;
    WGPUQueue queue;
    WGPURenderPipeline pipe;
    WGPUBuffer vbuf, ibuf, ubuf;
    WGPUBindGroup bind;
    WGPUTexture color, msaa, depth;
    WGPUTextureView color_view, msaa_view, depth_view;
    int w, h;
    float yaw, pitch;
    bool manual; /* user has taken over the camera: stop auto-spin */
    int image; /* NanoVG image wrapping color_view */
} cube_t;

bool cube_init(cube_t *c, WGPUDevice device, WGPUQueue queue);
/* Resize the target if needed; true when the colour view changed (re-wrap it). */
bool cube_resize(cube_t *c, int w, int h);
/* Draw the cube rotated to time t (seconds) into the colour view. */
void cube_render(cube_t *c, float t);

/* Orbit by a pointer drag of (dx,dy) pixels. */
void cube_drag(cube_t *c, float dx, float dy);

/* Per frame, after nk_layout and before nk_paint: if the page has <canvas id="...">, size the cube
   to it (dpr = device pixels per page unit), render at time t, and bind it to the canvas.
   Returns true if the page has that canvas (i.e. it animates). */
bool cube_sync(cube_t *c, NVGcontext *vg, const char *id, float dpr, float t);

#endif
