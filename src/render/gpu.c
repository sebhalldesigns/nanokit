/***************************************************************
**
** Nanokit Source File
**
** File         :  gpu.c
** Module       :  render
** Author       :  SH
** Created      :  2026-12-06 (YYYY-MM-DD)
** License      :  MIT
** Description  :  WebGPU device + window surface (SDL3: Windows HWND, macOS/iOS Metal layer)
**
***************************************************************/

/***************************************************************
** MARK: INCLUDES
***************************************************************/

#include <render/gpu.h>
#include <trace.h>

#include <SDL3/SDL.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <webgpu/wgpu.h>

/***************************************************************
** MARK: CONSTANTS & MACROS
***************************************************************/

#define MAX_FEATURES 64

/***************************************************************
** MARK: TYPEDEFS
***************************************************************/

typedef struct
{
    bool done;
    void *obj;
} wait_t;

/***************************************************************
** MARK: STATIC FUNCTION DEFS
***************************************************************/

static void on_adapter(WGPURequestAdapterStatus status, WGPUAdapter adapter, WGPUStringView msg, void *u1, void *u2)
{
    wait_t *w = u1;
    (void)u2;
    if (status != WGPURequestAdapterStatus_Success)
    {
        fprintf(stderr, "adapter: %.*s\n", (int)msg.length, msg.data);
    }
    w->obj = adapter;
    w->done = true;
}

static void on_device(WGPURequestDeviceStatus status, WGPUDevice device, WGPUStringView msg, void *u1, void *u2)
{
    wait_t *w = u1;
    (void)u2;
    if (status != WGPURequestDeviceStatus_Success)
    {
        fprintf(stderr, "device: %.*s\n", (int)msg.length, msg.data);
    }
    w->obj = device;
    w->done = true;
}

static void on_error(const WGPUDevice *dev, WGPUErrorType type, WGPUStringView msg, void *u1, void *u2)
{
    (void)dev; (void)u1; (void)u2;
    fprintf(stderr, "wgpu error %d: %.*s\n", (int)type, (int)msg.length, msg.data);
}

static void configure(nk_gpu_t *gpu)
{
    WGPUSurfaceConfiguration cfg = WGPU_SURFACE_CONFIGURATION_INIT;
    cfg.device = gpu->device;
    cfg.format = gpu->format;
    cfg.usage = WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_CopySrc;
#if defined(__APPLE__)
    /* Metal can present textures that are only drawn to (framebufferOnly) without decompressing them. */
    if (!gpu->readback) { cfg.usage = WGPUTextureUsage_RenderAttachment; }
#endif
    cfg.width = (uint32_t)gpu->width;
    cfg.height = (uint32_t)gpu->height;
    cfg.alphaMode = WGPUCompositeAlphaMode_Auto;
    cfg.presentMode = WGPUPresentMode_Fifo;
    if (gpu->low_latency)
    {
        /* The best non-blocking mode this surface offers. */
        if (gpu->present_modes & (1u << NK_PRESENT_NOW)) { cfg.presentMode = WGPUPresentMode_Immediate; }
        if (gpu->present_modes & (1u << NK_PRESENT_LATEST)) { cfg.presentMode = WGPUPresentMode_Mailbox; }
    }
    else if (gpu->present.mode == NK_PRESENT_LATEST) { cfg.presentMode = WGPUPresentMode_Mailbox; }
    else if (gpu->present.mode == NK_PRESENT_NOW) { cfg.presentMode = WGPUPresentMode_Immediate; }
    /* One frame in flight: with the default (2) older-size frames are still queued for
       the display while the window is being resized, and the OS shows them stretched. */
    WGPUSurfaceConfigurationExtras ce;
    memset(&ce, 0, sizeof(ce));
    ce.chain.sType = (WGPUSType)WGPUSType_SurfaceConfigurationExtras;
    ce.desiredMaximumFrameLatency = 1;
#if defined(__APPLE__)
    /* With one frame a slightly late one makes the next wait a whole refresh: scrolling stutters, most of all in
       Low Power Mode. Phones have no live resize, and on macOS its frames are shown in step with the window
       (host/nk_window_mac.m). */
    ce.desiredMaximumFrameLatency = 2;
#endif
    if (gpu->present.queue > 0) { ce.desiredMaximumFrameLatency = (uint32_t)(gpu->present.queue < 3 ? gpu->present.queue : 3); }
    cfg.nextInChain = &ce.chain;
    gpu->present_changed = false;
    nk_trace("configure begin");
    wgpuSurfaceConfigure(gpu->surface, &cfg);
    nk_trace("configure end");
    gpu->configured = true;
}

static void on_map(WGPUMapAsyncStatus status, WGPUStringView msg, void *u1, void *u2)
{
    (void)msg; (void)u2;
    *(int *)u1 = (status == WGPUMapAsyncStatus_Success) ? 1 : -1;
}

/* want's limits in WebGPU's terms: as asked, but never beyond what the adapter has. */
static void clamp_limits(WGPUAdapter adapter, const WGPULimits *want, WGPULimits *out, WGPUNativeLimits *native)
{
    WGPUNativeLimits has_native = WGPU_NATIVE_LIMITS_INIT;
    WGPULimits has = WGPU_LIMITS_INIT;
    has.nextInChain = &has_native.chain;
    wgpuAdapterGetLimits(adapter, &has);
#define RAISE(f, undefined) out->f = !want->f || want->f == undefined ? undefined : (want->f < has.f ? want->f : has.f)
#define LOWER(f) out->f = !want->f || want->f == WGPU_LIMIT_U32_UNDEFINED ? WGPU_LIMIT_U32_UNDEFINED : (want->f > has.f ? want->f : has.f)
    /* All of WGPULimits. */
    RAISE(maxTextureDimension1D, WGPU_LIMIT_U32_UNDEFINED);
    RAISE(maxTextureDimension2D, WGPU_LIMIT_U32_UNDEFINED);
    RAISE(maxTextureDimension3D, WGPU_LIMIT_U32_UNDEFINED);
    RAISE(maxTextureArrayLayers, WGPU_LIMIT_U32_UNDEFINED);
    RAISE(maxBindGroups, WGPU_LIMIT_U32_UNDEFINED);
    if (out->maxBindGroups < 3) { out->maxBindGroups = 3; }     /* nvg_wgpu.c uses three, whatever the app gets by with */
    RAISE(maxBindGroupsPlusVertexBuffers, WGPU_LIMIT_U32_UNDEFINED);
    RAISE(maxBindingsPerBindGroup, WGPU_LIMIT_U32_UNDEFINED);
    RAISE(maxDynamicUniformBuffersPerPipelineLayout, WGPU_LIMIT_U32_UNDEFINED);
    RAISE(maxDynamicStorageBuffersPerPipelineLayout, WGPU_LIMIT_U32_UNDEFINED);
    RAISE(maxSampledTexturesPerShaderStage, WGPU_LIMIT_U32_UNDEFINED);
    RAISE(maxSamplersPerShaderStage, WGPU_LIMIT_U32_UNDEFINED);
    RAISE(maxStorageBuffersPerShaderStage, WGPU_LIMIT_U32_UNDEFINED);
    RAISE(maxStorageTexturesPerShaderStage, WGPU_LIMIT_U32_UNDEFINED);
    RAISE(maxUniformBuffersPerShaderStage, WGPU_LIMIT_U32_UNDEFINED);
    RAISE(maxUniformBufferBindingSize, WGPU_LIMIT_U64_UNDEFINED);
    RAISE(maxStorageBufferBindingSize, WGPU_LIMIT_U64_UNDEFINED);
    LOWER(minUniformBufferOffsetAlignment);
    LOWER(minStorageBufferOffsetAlignment);
    RAISE(maxVertexBuffers, WGPU_LIMIT_U32_UNDEFINED);
    RAISE(maxBufferSize, WGPU_LIMIT_U64_UNDEFINED);
    RAISE(maxVertexAttributes, WGPU_LIMIT_U32_UNDEFINED);
    RAISE(maxVertexBufferArrayStride, WGPU_LIMIT_U32_UNDEFINED);
    RAISE(maxInterStageShaderVariables, WGPU_LIMIT_U32_UNDEFINED);
    RAISE(maxColorAttachments, WGPU_LIMIT_U32_UNDEFINED);
    RAISE(maxColorAttachmentBytesPerSample, WGPU_LIMIT_U32_UNDEFINED);
    RAISE(maxComputeWorkgroupStorageSize, WGPU_LIMIT_U32_UNDEFINED);
    RAISE(maxComputeInvocationsPerWorkgroup, WGPU_LIMIT_U32_UNDEFINED);
    RAISE(maxComputeWorkgroupSizeX, WGPU_LIMIT_U32_UNDEFINED);
    RAISE(maxComputeWorkgroupSizeY, WGPU_LIMIT_U32_UNDEFINED);
    RAISE(maxComputeWorkgroupSizeZ, WGPU_LIMIT_U32_UNDEFINED);
    RAISE(maxComputeWorkgroupsPerDimension, WGPU_LIMIT_U32_UNDEFINED);
    RAISE(maxImmediateSize, WGPU_LIMIT_U32_UNDEFINED);
#undef RAISE
#undef LOWER
    const WGPUNativeLimits *n = (const WGPUNativeLimits *)want->nextInChain;
    if (!n || n->chain.sType != (WGPUSType)WGPUSType_NativeLimits) { return; }
#define RAISE(f) native->f = !n->f || n->f == WGPU_LIMIT_U32_UNDEFINED ? WGPU_LIMIT_U32_UNDEFINED : (n->f < has_native.f ? n->f : has_native.f)
    RAISE(maxNonSamplerBindings);
    RAISE(maxBindingArrayElementsPerShaderStage);
    RAISE(maxBindingArraySamplerElementsPerShaderStage);
    RAISE(maxMultiviewViewCount);
#undef RAISE
    out->nextInChain = &native->chain;
}

static void drop_app_targets(nk_gpu_t *gpu)
{
    for (int i = 0; i < 2; i++)
    {
        if (gpu->app_view[i]) { wgpuTextureViewRelease(gpu->app_view[i]); }
        if (gpu->app_tex[i]) { wgpuTextureDestroy(gpu->app_tex[i]); wgpuTextureRelease(gpu->app_tex[i]); }
        gpu->app_view[i] = NULL;
        gpu->app_tex[i] = NULL;
    }
}

/***************************************************************
** MARK: PUBLIC FUNCTIONS
***************************************************************/

/* Instance + adapter + device. Slow (~200 ms), so it runs on a worker thread while the
   caller creates its window. The adapter is chosen without a surface: single-GPU or
   DWM-composited multi-GPU setups present fine either way. */
static int SDLCALL init_thread(void *arg)
{
    nk_gpu_t *gpu = arg;
    nk_trace("gpu: begin");
    /* Backends: set NK_GPU_BACKEND=vulkan to override. DX12 only by default: probing every
       backend costs hundreds of ms at startup. */
    WGPUInstanceExtras ex;
    memset(&ex, 0, sizeof(ex));
    ex.chain.sType = (WGPUSType)WGPUSType_InstanceExtras;
#if defined(__APPLE__)
    ex.backends = WGPUInstanceBackend_Metal;
#else
    const char *be = getenv("NK_GPU_BACKEND");
    ex.backends = (be && !strcmp(be, "vulkan")) ? WGPUInstanceBackend_Vulkan : WGPUInstanceBackend_DX12;
    ex.dx12ShaderCompiler = WGPUDx12Compiler_Fxc;
    /* DirectComposition visual swapchain: shown 1:1, never stretched by DWM while the window
       is being resized (the default HWND swapchain is). NK_GPU_PRESENT=hwnd or visual overrides the app. */
    const char *pr = getenv("NK_GPU_PRESENT");
    bool hwnd = pr ? !strcmp(pr, "hwnd") : gpu->want && gpu->want->window_swapchain;
    ex.dx12PresentationSystem = hwnd ? WGPUDx12SwapchainKind_DxgiFromHwnd : WGPUDx12SwapchainKind_DxgiFromVisual;
#endif
    WGPUInstanceDescriptor id = WGPU_INSTANCE_DESCRIPTOR_INIT;
    id.nextInChain = &ex.chain;
    gpu->instance = wgpuCreateInstance(&id);
    nk_trace("gpu: instance");
    if (!gpu->instance)
    {
        return 0;
    }

    wait_t w = { false, NULL };
    WGPURequestAdapterOptions ao = WGPU_REQUEST_ADAPTER_OPTIONS_INIT;
    ao.powerPreference = WGPUPowerPreference_HighPerformance;
    WGPURequestAdapterCallbackInfo aci = WGPU_REQUEST_ADAPTER_CALLBACK_INFO_INIT;
    aci.mode = WGPUCallbackMode_AllowSpontaneous;
    aci.callback = on_adapter;
    aci.userdata1 = &w;
    wgpuInstanceRequestAdapter(gpu->instance, &ao, aci);
    while (!w.done) { wgpuInstanceProcessEvents(gpu->instance); }
    gpu->adapter = w.obj;
    nk_trace("gpu: adapter");
    if (!gpu->adapter)
    {
        return 0;
    }

    w.done = false; w.obj = NULL;
    WGPUDeviceDescriptor dd = WGPU_DEVICE_DESCRIPTOR_INIT;
    dd.uncapturedErrorCallbackInfo.callback = on_error;
    WGPUFeatureName features[MAX_FEATURES];
    WGPULimits limits = WGPU_LIMITS_INIT;
    WGPUNativeLimits native = WGPU_NATIVE_LIMITS_INIT;
    if (gpu->want)
    {
        for (int i = 0; i < gpu->want->feature_count && dd.requiredFeatureCount < MAX_FEATURES; i++)
        {
            if (wgpuAdapterHasFeature(gpu->adapter, gpu->want->features[i])) { features[dd.requiredFeatureCount++] = gpu->want->features[i]; }
        }
        dd.requiredFeatures = features;
        clamp_limits(gpu->adapter, &gpu->want->limits, &limits, &native);
        dd.requiredLimits = &limits;
    }
    WGPURequestDeviceCallbackInfo dci = WGPU_REQUEST_DEVICE_CALLBACK_INFO_INIT;
    dci.mode = WGPUCallbackMode_AllowSpontaneous;
    dci.callback = on_device;
    dci.userdata1 = &w;
    wgpuAdapterRequestDevice(gpu->adapter, &dd, dci);
    while (!w.done) { wgpuInstanceProcessEvents(gpu->instance); }
    gpu->device = w.obj;
    nk_trace("gpu: device");
    if (gpu->device)
    {
        gpu->queue = wgpuDeviceGetQueue(gpu->device);
    }
    return 0;
}

void nk_gpu_start(nk_gpu_t *gpu, const nk_gpu_want_t *want)
{
    memset(gpu, 0, sizeof(*gpu));
    gpu->want = want;
    gpu->thread = SDL_CreateThread(init_thread, "gpu-init", gpu);
}

bool nk_gpu_attach(nk_gpu_t *gpu, SDL_Window *window, int width, int height)
{
    if (gpu->thread)
    {
        SDL_WaitThread(gpu->thread, NULL);
        gpu->thread = NULL;
    }
    nk_trace("gpu: init thread joined");
    if (!gpu->device)
    {
        return false;
    }
    gpu->window = window;

    if (!window)
    {
        gpu->format = WGPUTextureFormat_BGRA8Unorm;
        nk_gpu_resize(gpu, width, height);
        return true;
    }

#if defined(__APPLE__)
    /* Apple: wgpu presents through the CAMetalLayer of an SDL Metal view. */
    gpu->metal_view = SDL_Metal_CreateView(window);
    if (!gpu->metal_view)
    {
        fprintf(stderr, "SDL_Metal_CreateView: %s\n", SDL_GetError());
        return false;
    }
    WGPUSurfaceSourceMetalLayer src = WGPU_SURFACE_SOURCE_METAL_LAYER_INIT;
    src.layer = SDL_Metal_GetLayer(gpu->metal_view);
#else
    SDL_PropertiesID props = SDL_GetWindowProperties(window);
    WGPUSurfaceSourceWindowsHWND src = WGPU_SURFACE_SOURCE_WINDOWS_HWND_INIT;
    src.hwnd = SDL_GetPointerProperty(props, SDL_PROP_WINDOW_WIN32_HWND_POINTER, NULL);
    src.hinstance = SDL_GetPointerProperty(props, SDL_PROP_WINDOW_WIN32_INSTANCE_POINTER, NULL);
#endif
    WGPUSurfaceDescriptor sd = WGPU_SURFACE_DESCRIPTOR_INIT;
    sd.nextInChain = &src.chain;
    gpu->surface = wgpuInstanceCreateSurface(gpu->instance, &sd);
    nk_trace("gpu: surface");

    WGPUSurfaceCapabilities caps = WGPU_SURFACE_CAPABILITIES_INIT;
    wgpuSurfaceGetCapabilities(gpu->surface, gpu->adapter, &caps);
    gpu->format = WGPUTextureFormat_BGRA8Unorm; /* non-sRGB: CSS colours are specified in gamma space */
    for (size_t i = 0; i < caps.formatCount; i++)
    {
        if (caps.formats[i] == WGPUTextureFormat_BGRA8Unorm || caps.formats[i] == WGPUTextureFormat_RGBA8Unorm)
        {
            gpu->format = caps.formats[i];
            break;
        }
    }
    gpu->present_modes = 1u << NK_PRESENT_VSYNC;    /* every surface has it */
    for (size_t i = 0; i < caps.presentModeCount; i++)
    {
        if (caps.presentModes[i] == WGPUPresentMode_Mailbox) { gpu->present_modes |= 1u << NK_PRESENT_LATEST; }
        if (caps.presentModes[i] == WGPUPresentMode_Immediate) { gpu->present_modes |= 1u << NK_PRESENT_NOW; }
    }
    wgpuSurfaceCapabilitiesFreeMembers(caps);

    int w_px = 0, h_px = 0;
    SDL_GetWindowSizeInPixels(window, &w_px, &h_px);
    nk_gpu_resize(gpu, w_px, h_px);
    nk_trace("gpu: surface configured");
    return true;
}

bool nk_gpu_init(nk_gpu_t *gpu, SDL_Window *window, int width, int height)
{
    nk_gpu_start(gpu, NULL);
    return nk_gpu_attach(gpu, window, width, height);
}


void nk_gpu_set_low_latency(nk_gpu_t *gpu, bool on)
{
    if (gpu->low_latency == on) { return; }
    gpu->low_latency = on;
    if (gpu->surface && gpu->configured) { configure(gpu); }
}

bool nk_gpu_set_present(nk_gpu_t *gpu, const nk_present_t *present)
{
    nk_present_t p = *present;
    bool can = gpu->surface && (gpu->present_modes & (1u << p.mode));
    if (!can) { p.mode = NK_PRESENT_VSYNC; }
    bool same = p.mode == gpu->present.mode && p.queue == gpu->present.queue;
    gpu->present = p;
    if (!same && gpu->frame_tex) { gpu->present_changed = true; }
    else if (!same && gpu->surface && gpu->configured) { configure(gpu); }
    return can;
}

void nk_gpu_resize(nk_gpu_t *gpu, int width, int height)
{
    if (width <= 0 || height <= 0)
    {
        return;
    }
    /* Reconfiguring idles the GPU and recreates the swapchain buffers: skip no-ops. */
    if (width == gpu->width && height == gpu->height && (gpu->surface ? gpu->configured : gpu->off_tex != NULL))
    {
        return;
    }
    gpu->width = width;
    gpu->height = height;
    if (!gpu->surface)
    {
        if (gpu->off_view) { wgpuTextureViewRelease(gpu->off_view); }
        if (gpu->off_tex) { wgpuTextureDestroy(gpu->off_tex); wgpuTextureRelease(gpu->off_tex); }
        WGPUTextureDescriptor td = WGPU_TEXTURE_DESCRIPTOR_INIT;
        td.usage = WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_CopySrc;
        td.dimension = WGPUTextureDimension_2D;
        td.size.width = (uint32_t)width; td.size.height = (uint32_t)height; td.size.depthOrArrayLayers = 1;
        td.format = gpu->format;
        td.mipLevelCount = 1;
        td.sampleCount = 1;
        gpu->off_tex = wgpuDeviceCreateTexture(gpu->device, &td);
        gpu->off_view = wgpuTextureCreateView(gpu->off_tex, NULL);
        return;
    }
    configure(gpu);
}

WGPUTextureView nk_gpu_begin_frame(nk_gpu_t *gpu)
{
    if (!gpu->surface)
    {
        gpu->frame_tex = gpu->off_tex;
        return gpu->off_view;
    }

    /* Always match the real client size: during live resize the size events can
       lag the window, and presenting an old-size frame makes the OS stretch it. */
    int w = 0, h = 0;
    SDL_GetWindowSizeInPixels(gpu->window, &w, &h);
    if (w > 0 && h > 0 && (w != gpu->width || h != gpu->height))
    {
        nk_gpu_resize(gpu, w, h);
    }

    for (int attempt = 0; attempt < 3; attempt++)
    {
        WGPUSurfaceTexture st = WGPU_SURFACE_TEXTURE_INIT;
        wgpuSurfaceGetCurrentTexture(gpu->surface, &st);
        bool ok = st.status == WGPUSurfaceGetCurrentTextureStatus_SuccessOptimal ||
                  st.status == WGPUSurfaceGetCurrentTextureStatus_SuccessSuboptimal;
        bool stale = st.status == WGPUSurfaceGetCurrentTextureStatus_SuccessSuboptimal ||
                     st.status == WGPUSurfaceGetCurrentTextureStatus_Outdated ||
                     st.status == WGPUSurfaceGetCurrentTextureStatus_Lost;
        if (ok && !(stale && attempt < 2))
        {
            gpu->frame_tex = st.texture;
            gpu->frame_view = wgpuTextureCreateView(st.texture, NULL);
            return gpu->frame_view;
        }
        if (st.texture) { wgpuTextureRelease(st.texture); }
        if (!stale)
        {
            return NULL; /* timeout / error: skip this frame */
        }
        configure(gpu); /* surface no longer matches the window: reconfigure and retry */
    }
    return NULL;
}


nk_app_target_t nk_gpu_app_target(nk_gpu_t *gpu, WGPUTextureView view)
{
    nk_app_target_t t = { .color = view, .width = gpu->width, .height = gpu->height };
    int samples = gpu->want && gpu->want->samples > 1 ? gpu->want->samples : 1;
    WGPUTextureFormat depth = gpu->want ? gpu->want->depth_format : WGPUTextureFormat_Undefined;
    if (gpu->app_w != gpu->width || gpu->app_h != gpu->height)
    {
        drop_app_targets(gpu);
        gpu->app_w = gpu->width;
        gpu->app_h = gpu->height;
        for (int i = 0; i < 2; i++)
        {
            if (i == 0 ? samples == 1 : depth == WGPUTextureFormat_Undefined) { continue; }
            WGPUTextureDescriptor td = WGPU_TEXTURE_DESCRIPTOR_INIT;
            td.usage = WGPUTextureUsage_RenderAttachment;
            td.dimension = WGPUTextureDimension_2D;
            td.size.width = (uint32_t)gpu->width; td.size.height = (uint32_t)gpu->height; td.size.depthOrArrayLayers = 1;
            td.format = i == 0 ? gpu->format : depth;
            td.mipLevelCount = 1;
            td.sampleCount = (uint32_t)samples;
            gpu->app_tex[i] = wgpuDeviceCreateTexture(gpu->device, &td);
            gpu->app_view[i] = wgpuTextureCreateView(gpu->app_tex[i], NULL);
        }
    }
    if (samples > 1)
    {
        t.color = gpu->app_view[0];
        t.resolve = view;
    }
    t.depth = gpu->app_view[1];
    return t;
}

void nk_gpu_end_frame(nk_gpu_t *gpu)
{
    if (!gpu->frame_tex)
    {
        return;
    }
    if (!gpu->surface)
    {
        gpu->frame_tex = NULL; /* offscreen target persists */
        return;
    }
    wgpuSurfacePresent(gpu->surface);
    wgpuTextureViewRelease(gpu->frame_view);
    wgpuTextureRelease(gpu->frame_tex);
    gpu->frame_view = NULL;
    gpu->frame_tex = NULL;
    if (gpu->present_changed) { configure(gpu); }
}

void nk_gpu_shutdown(nk_gpu_t *gpu)
{
    drop_app_targets(gpu);
    if (gpu->off_view) { wgpuTextureViewRelease(gpu->off_view); }
    if (gpu->off_tex) { wgpuTextureDestroy(gpu->off_tex); wgpuTextureRelease(gpu->off_tex); }
    if (gpu->queue) { wgpuQueueRelease(gpu->queue); }
    if (gpu->device) { wgpuDeviceRelease(gpu->device); }
    if (gpu->adapter) { wgpuAdapterRelease(gpu->adapter); }
    if (gpu->surface) { wgpuSurfaceRelease(gpu->surface); }
    if (gpu->instance) { wgpuInstanceRelease(gpu->instance); }
    if (gpu->metal_view) { SDL_Metal_DestroyView(gpu->metal_view); }
    memset(gpu, 0, sizeof(*gpu));
}

bool nk_gpu_save_frame_bmp(nk_gpu_t *gpu, const char *path)
{
    if (!gpu->frame_tex)
    {
        return false;
    }
    uint32_t w = (uint32_t)gpu->width, h = (uint32_t)gpu->height;
    uint32_t bpr = (w * 4 + 255) & ~255u;
    WGPUBufferDescriptor bd = WGPU_BUFFER_DESCRIPTOR_INIT;
    bd.usage = WGPUBufferUsage_CopyDst | WGPUBufferUsage_MapRead;
    bd.size = (uint64_t)bpr * h;
    WGPUBuffer buf = wgpuDeviceCreateBuffer(gpu->device, &bd);

    WGPUCommandEncoder enc = wgpuDeviceCreateCommandEncoder(gpu->device, NULL);
    WGPUTexelCopyTextureInfo src = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT;
    src.texture = gpu->frame_tex;
    WGPUTexelCopyBufferInfo dst = WGPU_TEXEL_COPY_BUFFER_INFO_INIT;
    dst.buffer = buf;
    dst.layout.bytesPerRow = bpr;
    dst.layout.rowsPerImage = h;
    WGPUExtent3D ext = { w, h, 1 };
    wgpuCommandEncoderCopyTextureToBuffer(enc, &src, &dst, &ext);
    WGPUCommandBuffer cb = wgpuCommandEncoderFinish(enc, NULL);
    wgpuQueueSubmit(gpu->queue, 1, &cb);
    wgpuCommandBufferRelease(cb);
    wgpuCommandEncoderRelease(enc);

    int done = 0;
    WGPUBufferMapCallbackInfo mi = WGPU_BUFFER_MAP_CALLBACK_INFO_INIT;
    mi.mode = WGPUCallbackMode_AllowSpontaneous;
    mi.callback = on_map;
    mi.userdata1 = &done;
    wgpuBufferMapAsync(buf, WGPUMapMode_Read, 0, (size_t)bd.size, mi);
    while (!done) { wgpuDevicePoll(gpu->device, true, NULL); }

    bool ok = false;
    const uint8_t *px = done > 0 ? wgpuBufferGetConstMappedRange(buf, 0, (size_t)bd.size) : NULL;
    FILE *f = px ? fopen(path, "wb") : NULL;
    if (f)
    {
        bool bgra = gpu->format == WGPUTextureFormat_BGRA8Unorm || gpu->format == WGPUTextureFormat_BGRA8UnormSrgb;
        uint32_t hdr[14] = { 0x4D42 | 0, 0, 0, 54, 40, w, (uint32_t)(-(int32_t)h), (32u << 16) | 1u, 0, 0, 0, 0, 0, 0 };
        uint8_t fh[14] = { 'B', 'M' };
        uint32_t fsize = 54 + w * h * 4, off = 54;
        memcpy(fh + 2, &fsize, 4); memcpy(fh + 10, &off, 4);
        fwrite(fh, 1, 14, f);
        uint32_t ih[10] = { 40, w, (uint32_t)(-(int32_t)h), (32u << 16) | 1u, 0, w * h * 4, 0, 0, 0, 0 };
        fwrite(ih, 1, 40, f);
        (void)hdr;
        for (uint32_t y = 0; y < h; y++)
        {
            const uint8_t *row = px + (size_t)y * bpr;
            for (uint32_t x = 0; x < w; x++)
            {
                uint8_t o[4] = { bgra ? row[x*4+0] : row[x*4+2], row[x*4+1], bgra ? row[x*4+2] : row[x*4+0], 255 };
                fwrite(o, 1, 4, f);
            }
        }
        fclose(f);
        ok = true;
    }
    wgpuBufferUnmap(buf);
    wgpuBufferDestroy(buf);
    wgpuBufferRelease(buf);
    return ok;
}
