/***************************************************************
**
** Nanokit Header File
**
** File         :  nvg_wgpu.h
** Module       :  render
** Author       :  SH
** Created      :  2026-12-06 (YYYY-MM-DD)
** License      :  MIT
** Description  :  NanoVG render backend on WebGPU (webgpu.h)
**
***************************************************************/

#ifndef NVG_WGPU_H
#define NVG_WGPU_H

#ifdef __cplusplus
extern "C" {
#endif

/***************************************************************
** MARK: INCLUDES
***************************************************************/

#include <nanovg.h>
#include <webgpu/webgpu.h>

/***************************************************************
** MARK: FUNCTION DEFS
***************************************************************/

/* Create a NanoVG context that draws with the given device. color_format is
   the format of the target views you pass to nvg_wgpu_set_target(). */
NVGcontext *nvg_wgpu_create(WGPUDevice device, WGPUQueue queue, WGPUTextureFormat color_format);
void nvg_wgpu_delete(NVGcontext *ctx);

/* Call before nvgEndFrame(): where the frame is drawn. width/height are in
   physical pixels. clear_rgba: premultiplied clear colour; NULL: draw over what is there. */
void nvg_wgpu_set_target(NVGcontext *ctx, WGPUTextureView view, int width, int height, const float clear_rgba[4]);

/* Expose a caller-owned RGBA8 texture view (premultiplied) as a NanoVG image, e.g. a viewport
   rendered offscreen. The view must outlive the image; nvgDeleteImage() only drops our bind group. */
int nvg_wgpu_wrap_view(NVGcontext *ctx, WGPUTextureView view, int w, int h);

#ifdef __cplusplus
}
#endif

#endif /* NVG_WGPU_H */
