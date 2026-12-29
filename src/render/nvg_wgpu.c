/***************************************************************
**
** Nanokit Source File
**
** File         :  nvg_wgpu.c
** Module       :  render
** Author       :  SH
** Created      :  2026-12-06 (YYYY-MM-DD)
** License      :  MIT
** Description  :  NanoVG render backend on WebGPU
**
** Same drawing model as NanoVG's reference backends: convex fills are
** drawn directly, concave fills use stencil-then-cover, strokes and the
** anti-aliasing fringe are triangle strips, text is textured triangles.
** Only source-over compositing is supported.
**
***************************************************************/

/***************************************************************
** MARK: INCLUDES
***************************************************************/

#include <render/nvg_wgpu.h>
#include <trace.h>

#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

/***************************************************************
** MARK: CONSTANTS & MACROS
***************************************************************/

#define MAX_TEXTURES 16

#define SV(s) ((WGPUStringView){ (s), WGPU_STRLEN })

enum { CALL_FILL, CALL_CONVEXFILL, CALL_STROKE, CALL_TRIANGLES };
enum { SHADER_GRAD = 0, SHADER_IMG = 1, SHADER_SIMPLE = 2, SHADER_TRIS = 3 };
enum { MODE_NONE, MODE_STENCIL_WRITE, MODE_EQ0, MODE_NEQ0_CLEAR, MODE_COUNT };

static const char *k_wgsl =
    "struct View { size : vec2<f32> };\n"
    "struct Frag {\n"
    "  scissorMat : array<vec4<f32>, 3>, paintMat : array<vec4<f32>, 3>,\n"
    "  innerCol : vec4<f32>, outerCol : vec4<f32>,\n"
    "  scissorExt : vec2<f32>, scissorScale : vec2<f32>, extent : vec2<f32>,\n"
    "  radius : f32, feather : f32, strokeMult : f32, strokeThr : f32,\n"
    "  texType : f32, shaderType : f32 };\n"
    "@group(0) @binding(0) var<uniform> view : View;\n"
    "@group(0) @binding(1) var samp : sampler;\n"
    "@group(1) @binding(0) var<uniform> f : Frag;\n"
    "@group(2) @binding(0) var tex : texture_2d<f32>;\n"
    "struct VOut { @builtin(position) pos : vec4<f32>, @location(0) fpos : vec2<f32>, @location(1) uv : vec2<f32> };\n"
    "@vertex fn vs(@location(0) p : vec2<f32>, @location(1) uv : vec2<f32>) -> VOut {\n"
    "  var o : VOut;\n"
    "  o.pos = vec4<f32>(2.0 * p.x / view.size.x - 1.0, 1.0 - 2.0 * p.y / view.size.y, 0.0, 1.0);\n"
    "  o.fpos = p; o.uv = uv; return o; }\n"
    "fn m3(m : array<vec4<f32>, 3>, p : vec2<f32>) -> vec2<f32> {\n"
    "  return vec2<f32>(m[0].x * p.x + m[1].x * p.y + m[2].x, m[0].y * p.x + m[1].y * p.y + m[2].y); }\n"
    "fn sdroundrect(pt : vec2<f32>, ext : vec2<f32>, rad : f32) -> f32 {\n"
    "  let e2 = ext - vec2<f32>(rad, rad); let d = abs(pt) - e2;\n"
    "  return min(max(d.x, d.y), 0.0) + length(max(d, vec2<f32>(0.0, 0.0))) - rad; }\n"
    "fn scissorMask(p : vec2<f32>) -> f32 {\n"
    "  var sc = abs(m3(f.scissorMat, p)) - f.scissorExt;\n"
    "  sc = vec2<f32>(0.5, 0.5) - sc * f.scissorScale;\n"
    "  return clamp(sc.x, 0.0, 1.0) * clamp(sc.y, 0.0, 1.0); }\n"
    "@fragment fn fs(in : VOut) -> @location(0) vec4<f32> {\n"
    "  let scissor = scissorMask(in.fpos);\n"
    "  let sa = min(1.0, (1.0 - abs(in.uv.x * 2.0 - 1.0)) * f.strokeMult) * min(1.0, in.uv.y);\n"
    "  if (sa < f.strokeThr) { discard; }\n"
    "  let t = i32(f.shaderType + 0.5);\n"
    "  if (t == 0) {\n"
    "    let pt = m3(f.paintMat, in.fpos);\n"
    "    let d = clamp((sdroundrect(pt, f.extent, f.radius) + f.feather * 0.5) / f.feather, 0.0, 1.0);\n"
    "    return mix(f.innerCol, f.outerCol, d) * (sa * scissor);\n"
    "  } else if (t == 1) {\n"
    "    let pt = m3(f.paintMat, in.fpos) / f.extent;\n"
    "    var c = textureSampleLevel(tex, samp, pt, 0.0);\n"
    "    if (f.texType < 0.5) { } else if (f.texType < 1.5) { c = vec4<f32>(c.xyz * c.w, c.w); } else { c = vec4<f32>(c.x, c.x, c.x, c.x); }\n"
    "    return c * f.innerCol * (sa * scissor);\n"
    "  } else if (t == 2) {\n"
    "    return vec4<f32>(1.0, 1.0, 1.0, 1.0);\n"
    "  }\n"
    "  var c = textureSampleLevel(tex, samp, in.uv, 0.0);\n"
    "  if (f.texType < 0.5) { } else if (f.texType < 1.5) { c = vec4<f32>(c.xyz * c.w, c.w); } else { c = vec4<f32>(c.x, c.x, c.x, c.x); }\n"
    "  return c * scissor * f.innerCol;\n"
    "}\n";

/***************************************************************
** MARK: TYPEDEFS
***************************************************************/

typedef struct
{
    float scissor_mat[12];
    float paint_mat[12];
    float inner[4];
    float outer[4];
    float scissor_ext[2];
    float scissor_scale[2];
    float extent[2];
    float radius, feather, stroke_mult, stroke_thr, tex_type, shader_type;
} frag_t; /* 176 bytes, matches WGSL Frag */

typedef struct
{
    int fill_off, fill_count;
    int stroke_off, stroke_count;
} path_t;

typedef struct
{
    int type;
    int image;
    int path_off, path_count;
    int tri_off, tri_count;
    int uniform; /* index of first frag_t; FILL uses uniform and uniform+1 */
} call_t;

typedef struct
{
    WGPUTexture tex;
    WGPUTextureView view;
    WGPUBindGroup bind;
    int w, h, type, flags;
    bool used;
    bool external; /* view owned by the caller (see nvg_wgpu_wrap_view) */
} texture_t;

typedef struct
{
    WGPUDevice device;
    WGPUQueue queue;
    WGPUTextureFormat format;

    WGPUShaderModule shader;
    WGPUBindGroupLayout bgl[3];
    WGPUPipelineLayout layout;
    WGPURenderPipeline pipe[2][MODE_COUNT]; /* [0]=list [1]=strip */
    WGPUSampler sampler;
    WGPUBuffer view_buf;
    WGPUBindGroup view_bind;

    WGPUBuffer vbuf;  size_t vbuf_cap;
    WGPUBuffer ubuf;  size_t ubuf_cap;
    WGPUBindGroup ubind;
    uint32_t ustride;

    texture_t textures[MAX_TEXTURES];
    texture_t dummy;

    WGPUTexture stencil_tex;
    WGPUTextureView stencil_view;
    int stencil_w, stencil_h;

    WGPUTextureView target;
    int target_w, target_h;
    float clear[4];
    bool keep;                  /* draw over what the target has */
    float view_w, view_h;

    NVGvertex *verts; int nverts, cverts;
    call_t *calls;    int ncalls, ccalls;
    path_t *paths;    int npaths, cpaths;
    frag_t *frags;    int nfrags, cfrags;
} gpu_t;

/***************************************************************
** MARK: STATIC FUNCTION DEFS
***************************************************************/

static void *grow(void *p, int *cap, int need, size_t elem)
{
    if (need <= *cap)
    {
        return p;
    }
    int n = *cap ? *cap : 256;
    while (n < need)
    {
        n *= 2;
    }
    void *np = realloc(p, (size_t)n * elem);
    if (!np)
    {
        return p;
    }
    *cap = n;
    return np;
}

static NVGvertex *alloc_verts(gpu_t *g, int n)
{
    g->verts = grow(g->verts, &g->cverts, g->nverts + n, sizeof(NVGvertex));
    NVGvertex *v = &g->verts[g->nverts];
    g->nverts += n;
    return v;
}

static frag_t *alloc_frag(gpu_t *g)
{
    g->frags = grow(g->frags, &g->cfrags, g->nfrags + 1, sizeof(frag_t));
    frag_t *f = &g->frags[g->nfrags++];
    memset(f, 0, sizeof(*f));
    return f;
}

static void xform_to_mat3x4(float *m, const float *t)
{
    m[0] = t[0]; m[1] = t[1]; m[2] = 0; m[3] = 0;
    m[4] = t[2]; m[5] = t[3]; m[6] = 0; m[7] = 0;
    m[8] = t[4]; m[9] = t[5]; m[10] = 1; m[11] = 0;
}

static void premul(float *dst, NVGcolor c)
{
    dst[0] = c.r * c.a; dst[1] = c.g * c.a; dst[2] = c.b * c.a; dst[3] = c.a;
}

static texture_t *find_texture(gpu_t *g, int id)
{
    if (id <= 0 || id > MAX_TEXTURES || !g->textures[id - 1].used)
    {
        return NULL;
    }
    return &g->textures[id - 1];
}

static void convert_paint(gpu_t *g, frag_t *f, NVGpaint *paint, NVGscissor *scissor,
                          float width, float fringe, float stroke_thr)
{
    float inv[6];

    premul(f->inner, paint->innerColor);
    premul(f->outer, paint->outerColor);

    if (scissor->extent[0] < -0.5f)
    {
        memset(f->scissor_mat, 0, sizeof(f->scissor_mat));
        f->scissor_ext[0] = 1; f->scissor_ext[1] = 1;
        f->scissor_scale[0] = 1; f->scissor_scale[1] = 1;
    }
    else
    {
        nvgTransformInverse(inv, scissor->xform);
        xform_to_mat3x4(f->scissor_mat, inv);
        f->scissor_ext[0] = scissor->extent[0];
        f->scissor_ext[1] = scissor->extent[1];
        f->scissor_scale[0] = sqrtf(scissor->xform[0] * scissor->xform[0] + scissor->xform[2] * scissor->xform[2]) / fringe;
        f->scissor_scale[1] = sqrtf(scissor->xform[1] * scissor->xform[1] + scissor->xform[3] * scissor->xform[3]) / fringe;
    }
    f->extent[0] = paint->extent[0];
    f->extent[1] = paint->extent[1];
    f->stroke_mult = (width * 0.5f + fringe * 0.5f) / fringe;
    f->stroke_thr = stroke_thr;

    if (paint->image != 0)
    {
        texture_t *t = find_texture(g, paint->image);
        f->shader_type = SHADER_IMG;
        f->tex_type = (t && t->type == NVG_TEXTURE_RGBA) ? ((t->flags & NVG_IMAGE_PREMULTIPLIED) ? 0.0f : 1.0f) : 2.0f;
    }
    else
    {
        f->shader_type = SHADER_GRAD;
        f->radius = paint->radius;
        f->feather = paint->feather;
    }
    nvgTransformInverse(inv, paint->xform);
    xform_to_mat3x4(f->paint_mat, inv);
}

static WGPUBindGroup make_tex_bind(gpu_t *g, WGPUTextureView view)
{
    WGPUBindGroupEntry e = WGPU_BIND_GROUP_ENTRY_INIT;
    e.binding = 0;
    e.textureView = view;
    WGPUBindGroupDescriptor d = WGPU_BIND_GROUP_DESCRIPTOR_INIT;
    d.layout = g->bgl[2];
    d.entryCount = 1;
    d.entries = &e;
    return wgpuDeviceCreateBindGroup(g->device, &d);
}

static void make_texture(gpu_t *g, texture_t *t, int w, int h, int type, int flags, const unsigned char *data)
{
    WGPUTextureDescriptor d = WGPU_TEXTURE_DESCRIPTOR_INIT;
    d.usage = WGPUTextureUsage_TextureBinding | WGPUTextureUsage_CopyDst;
    d.dimension = WGPUTextureDimension_2D;
    d.size.width = (uint32_t)w; d.size.height = (uint32_t)h; d.size.depthOrArrayLayers = 1;
    d.format = (type == NVG_TEXTURE_RGBA) ? WGPUTextureFormat_RGBA8Unorm : WGPUTextureFormat_R8Unorm;
    d.mipLevelCount = 1;
    d.sampleCount = 1;
    t->tex = wgpuDeviceCreateTexture(g->device, &d);
    t->view = wgpuTextureCreateView(t->tex, NULL);
    t->bind = make_tex_bind(g, t->view);
    t->w = w; t->h = h; t->type = type; t->flags = flags;
    t->used = true;
    if (data)
    {
        int bpp = (type == NVG_TEXTURE_RGBA) ? 4 : 1;
        WGPUTexelCopyTextureInfo dst = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT;
        dst.texture = t->tex;
        WGPUTexelCopyBufferLayout lay = WGPU_TEXEL_COPY_BUFFER_LAYOUT_INIT;
        lay.bytesPerRow = (uint32_t)(w * bpp);
        lay.rowsPerImage = (uint32_t)h;
        WGPUExtent3D ext = { (uint32_t)w, (uint32_t)h, 1 };
        wgpuQueueWriteTexture(g->queue, &dst, data, (size_t)(w * h * bpp), &lay, &ext);
    }
}

static void free_texture(texture_t *t)
{
    if (t->bind) { wgpuBindGroupRelease(t->bind); }
    if (!t->external)
    {
        if (t->view) { wgpuTextureViewRelease(t->view); }
        if (t->tex) { wgpuTextureDestroy(t->tex); wgpuTextureRelease(t->tex); }
    }
    memset(t, 0, sizeof(*t));
}

static WGPUBindGroupLayoutEntry bgl_buffer(uint32_t binding, WGPUShaderStage vis, bool dynamic)
{
    WGPUBindGroupLayoutEntry e = WGPU_BIND_GROUP_LAYOUT_ENTRY_INIT;
    e.binding = binding;
    e.visibility = vis;
    e.buffer.type = WGPUBufferBindingType_Uniform;
    e.buffer.hasDynamicOffset = dynamic;
    return e;
}

static WGPURenderPipeline make_pipeline(gpu_t *g, int strip, int mode)
{
    WGPUVertexAttribute attrs[2] = { WGPU_VERTEX_ATTRIBUTE_INIT, WGPU_VERTEX_ATTRIBUTE_INIT };
    attrs[0].format = WGPUVertexFormat_Float32x2; attrs[0].offset = 0; attrs[0].shaderLocation = 0;
    attrs[1].format = WGPUVertexFormat_Float32x2; attrs[1].offset = 8; attrs[1].shaderLocation = 1;
    WGPUVertexBufferLayout vl = WGPU_VERTEX_BUFFER_LAYOUT_INIT;
    vl.stepMode = WGPUVertexStepMode_Vertex;
    vl.arrayStride = sizeof(NVGvertex);
    vl.attributeCount = 2;
    vl.attributes = attrs;

    WGPUBlendState blend = WGPU_BLEND_STATE_INIT;
    blend.color.operation = WGPUBlendOperation_Add;
    blend.color.srcFactor = WGPUBlendFactor_One;
    blend.color.dstFactor = WGPUBlendFactor_OneMinusSrcAlpha;
    blend.alpha = blend.color;

    WGPUColorTargetState ct = WGPU_COLOR_TARGET_STATE_INIT;
    ct.format = g->format;
    ct.blend = &blend;
    ct.writeMask = (mode == MODE_STENCIL_WRITE) ? WGPUColorWriteMask_None : WGPUColorWriteMask_All;

    WGPUDepthStencilState ds = WGPU_DEPTH_STENCIL_STATE_INIT;
    ds.format = WGPUTextureFormat_Stencil8;
    ds.depthWriteEnabled = WGPUOptionalBool_False;
    ds.depthCompare = WGPUCompareFunction_Always;
    WGPUStencilFaceState keep = WGPU_STENCIL_FACE_STATE_INIT;
    keep.compare = WGPUCompareFunction_Always;
    keep.failOp = keep.depthFailOp = keep.passOp = WGPUStencilOperation_Keep;
    ds.stencilFront = ds.stencilBack = keep;
    ds.stencilWriteMask = 0;
    if (mode == MODE_STENCIL_WRITE)
    {
        ds.stencilWriteMask = 0xFF;
        ds.stencilFront.passOp = WGPUStencilOperation_IncrementWrap;
        ds.stencilBack.passOp = WGPUStencilOperation_DecrementWrap;
    }
    else if (mode == MODE_EQ0)
    {
        ds.stencilFront.compare = ds.stencilBack.compare = WGPUCompareFunction_Equal;
    }
    else if (mode == MODE_NEQ0_CLEAR)
    {
        ds.stencilWriteMask = 0xFF;
        ds.stencilFront.compare = ds.stencilBack.compare = WGPUCompareFunction_NotEqual;
        ds.stencilFront.passOp = ds.stencilBack.passOp = WGPUStencilOperation_Zero;
    }

    WGPUFragmentState fs = WGPU_FRAGMENT_STATE_INIT;
    fs.module = g->shader;
    fs.entryPoint = SV("fs");
    fs.targetCount = 1;
    fs.targets = &ct;

    WGPURenderPipelineDescriptor pd = WGPU_RENDER_PIPELINE_DESCRIPTOR_INIT;
    pd.layout = g->layout;
    pd.vertex.module = g->shader;
    pd.vertex.entryPoint = SV("vs");
    pd.vertex.bufferCount = 1;
    pd.vertex.buffers = &vl;
    pd.primitive.topology = strip ? WGPUPrimitiveTopology_TriangleStrip : WGPUPrimitiveTopology_TriangleList;
    pd.primitive.cullMode = WGPUCullMode_None;
    pd.primitive.frontFace = WGPUFrontFace_CCW;
    pd.depthStencil = &ds;
    pd.multisample.count = 1;
    pd.multisample.mask = 0xFFFFFFFF;
    pd.fragment = &fs;
    return wgpuDeviceCreateRenderPipeline(g->device, &pd);
}

static WGPUBuffer make_buffer(gpu_t *g, size_t size, WGPUBufferUsage usage)
{
    WGPUBufferDescriptor d = WGPU_BUFFER_DESCRIPTOR_INIT;
    d.usage = usage | WGPUBufferUsage_CopyDst;
    d.size = size;
    return wgpuDeviceCreateBuffer(g->device, &d);
}

static void ensure_stencil(gpu_t *g)
{
    if (g->stencil_tex && g->stencil_w == g->target_w && g->stencil_h == g->target_h)
    {
        return;
    }
    if (g->stencil_view) { wgpuTextureViewRelease(g->stencil_view); }
    if (g->stencil_tex) { wgpuTextureDestroy(g->stencil_tex); wgpuTextureRelease(g->stencil_tex); }
    WGPUTextureDescriptor d = WGPU_TEXTURE_DESCRIPTOR_INIT;
    d.usage = WGPUTextureUsage_RenderAttachment;
    d.dimension = WGPUTextureDimension_2D;
    d.size.width = (uint32_t)g->target_w; d.size.height = (uint32_t)g->target_h; d.size.depthOrArrayLayers = 1;
    d.format = WGPUTextureFormat_Stencil8;
    d.mipLevelCount = 1;
    d.sampleCount = 1;
    g->stencil_tex = wgpuDeviceCreateTexture(g->device, &d);
    g->stencil_view = wgpuTextureCreateView(g->stencil_tex, NULL);
    g->stencil_w = g->target_w;
    g->stencil_h = g->target_h;
}

static void rebuild_ubind(gpu_t *g)
{
    if (g->ubind) { wgpuBindGroupRelease(g->ubind); }
    WGPUBindGroupEntry e = WGPU_BIND_GROUP_ENTRY_INIT;
    e.binding = 0;
    e.buffer = g->ubuf;
    e.size = sizeof(frag_t);
    WGPUBindGroupDescriptor d = WGPU_BIND_GROUP_DESCRIPTOR_INIT;
    d.layout = g->bgl[1];
    d.entryCount = 1;
    d.entries = &e;
    g->ubind = wgpuDeviceCreateBindGroup(g->device, &d);
}

/* ---- NVGparams callbacks ---- */

static int cb_create(void *uptr)
{
    gpu_t *g = uptr;

    nk_trace("nvg: create begin");
    WGPUShaderSourceWGSL src = WGPU_SHADER_SOURCE_WGSL_INIT;
    src.code = SV(k_wgsl);
    WGPUShaderModuleDescriptor sd = WGPU_SHADER_MODULE_DESCRIPTOR_INIT;
    sd.nextInChain = &src.chain;
    g->shader = wgpuDeviceCreateShaderModule(g->device, &sd);

    WGPUBindGroupLayoutEntry e0[2] = { bgl_buffer(0, WGPUShaderStage_Vertex, false), WGPU_BIND_GROUP_LAYOUT_ENTRY_INIT };
    e0[1].binding = 1;
    e0[1].visibility = WGPUShaderStage_Fragment;
    e0[1].sampler.type = WGPUSamplerBindingType_Filtering;
    WGPUBindGroupLayoutEntry e1 = bgl_buffer(0, WGPUShaderStage_Fragment, true);
    WGPUBindGroupLayoutEntry e2 = WGPU_BIND_GROUP_LAYOUT_ENTRY_INIT;
    e2.binding = 0;
    e2.visibility = WGPUShaderStage_Fragment;
    e2.texture.sampleType = WGPUTextureSampleType_Float;
    e2.texture.viewDimension = WGPUTextureViewDimension_2D;
    WGPUBindGroupLayoutDescriptor bd = WGPU_BIND_GROUP_LAYOUT_DESCRIPTOR_INIT;
    bd.entryCount = 2; bd.entries = e0;
    g->bgl[0] = wgpuDeviceCreateBindGroupLayout(g->device, &bd);
    bd.entryCount = 1; bd.entries = &e1;
    g->bgl[1] = wgpuDeviceCreateBindGroupLayout(g->device, &bd);
    bd.entryCount = 1; bd.entries = &e2;
    g->bgl[2] = wgpuDeviceCreateBindGroupLayout(g->device, &bd);

    WGPUPipelineLayoutDescriptor pl = WGPU_PIPELINE_LAYOUT_DESCRIPTOR_INIT;
    pl.bindGroupLayoutCount = 3;
    pl.bindGroupLayouts = g->bgl;
    g->layout = wgpuDeviceCreatePipelineLayout(g->device, &pl);

    /* pipelines are compiled on first use (each costs ~2-5 ms of shader compile) */

    nk_trace("nvg: pipelines created");
    WGPUSamplerDescriptor sm = WGPU_SAMPLER_DESCRIPTOR_INIT;
    sm.addressModeU = sm.addressModeV = sm.addressModeW = WGPUAddressMode_ClampToEdge;
    sm.magFilter = sm.minFilter = WGPUFilterMode_Linear;
    sm.mipmapFilter = WGPUMipmapFilterMode_Nearest;
    sm.maxAnisotropy = 1;
    g->sampler = wgpuDeviceCreateSampler(g->device, &sm);

    g->view_buf = make_buffer(g, 16, WGPUBufferUsage_Uniform);
    WGPUBindGroupEntry be[2] = { WGPU_BIND_GROUP_ENTRY_INIT, WGPU_BIND_GROUP_ENTRY_INIT };
    be[0].binding = 0; be[0].buffer = g->view_buf; be[0].size = 16;
    be[1].binding = 1; be[1].sampler = g->sampler;
    WGPUBindGroupDescriptor bgd = WGPU_BIND_GROUP_DESCRIPTOR_INIT;
    bgd.layout = g->bgl[0]; bgd.entryCount = 2; bgd.entries = be;
    g->view_bind = wgpuDeviceCreateBindGroup(g->device, &bgd);

    WGPULimits lim = WGPU_LIMITS_INIT;
    wgpuDeviceGetLimits(g->device, &lim);
    uint32_t a = lim.minUniformBufferOffsetAlignment ? lim.minUniformBufferOffsetAlignment : 256;
    g->ustride = (uint32_t)((sizeof(frag_t) + a - 1) / a * a);

    unsigned char white[4] = { 255, 255, 255, 255 };
    make_texture(g, &g->dummy, 1, 1, NVG_TEXTURE_RGBA, 0, white);
    return 1;
}

static int cb_create_texture(void *uptr, int type, int w, int h, int flags, const unsigned char *data)
{
    gpu_t *g = uptr;
    for (int i = 0; i < MAX_TEXTURES; i++)
    {
        if (!g->textures[i].used)
        {
            make_texture(g, &g->textures[i], w, h, type, flags, data);
            return i + 1;
        }
    }
    return 0;
}

static int cb_delete_texture(void *uptr, int image)
{
    texture_t *t = find_texture(uptr, image);
    if (!t)
    {
        return 0;
    }
    free_texture(t);
    return 1;
}

static int cb_update_texture(void *uptr, int image, int x, int y, int w, int h, const unsigned char *data)
{
    gpu_t *g = uptr;
    texture_t *t = find_texture(g, image);
    (void)x; (void)w;
    if (!t)
    {
        return 0;
    }
    int bpp = (t->type == NVG_TEXTURE_RGBA) ? 4 : 1;
    WGPUTexelCopyTextureInfo dst = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT;
    dst.texture = t->tex;
    dst.origin.y = (uint32_t)y;
    WGPUTexelCopyBufferLayout lay = WGPU_TEXEL_COPY_BUFFER_LAYOUT_INIT;
    lay.bytesPerRow = (uint32_t)(t->w * bpp);
    lay.rowsPerImage = (uint32_t)h;
    WGPUExtent3D ext = { (uint32_t)t->w, (uint32_t)h, 1 };
    /* NanoVG hands us the full atlas; update whole rows like the GL backend. */
    wgpuQueueWriteTexture(g->queue, &dst, data + (size_t)y * (size_t)t->w * (size_t)bpp,
                          (size_t)t->w * (size_t)h * (size_t)bpp, &lay, &ext);
    return 1;
}

static int cb_texture_size(void *uptr, int image, int *w, int *h)
{
    texture_t *t = find_texture(uptr, image);
    if (!t)
    {
        return 0;
    }
    *w = t->w;
    *h = t->h;
    return 1;
}

static void cb_viewport(void *uptr, float width, float height, float dpr)
{
    gpu_t *g = uptr;
    (void)dpr;
    g->view_w = width;
    g->view_h = height;
}

static void cb_cancel(void *uptr)
{
    gpu_t *g = uptr;
    g->nverts = g->ncalls = g->npaths = g->nfrags = 0;
}

static void draw_range(WGPURenderPassEncoder rp, int off, int count)
{
    if (count > 0)
    {
        wgpuRenderPassEncoderDraw(rp, (uint32_t)count, 1, (uint32_t)off, 0);
    }
}

static void set_pipe(gpu_t *g, WGPURenderPassEncoder rp, int strip, int mode)
{
    if (!g->pipe[strip][mode])
    {
        nk_trace("nvg: pipeline compile begin");
        g->pipe[strip][mode] = make_pipeline(g, strip, mode);
        nk_trace("nvg: pipeline compiled");
    }
    wgpuRenderPassEncoderSetPipeline(rp, g->pipe[strip][mode]);
    wgpuRenderPassEncoderSetStencilReference(rp, 0);
}

static void set_frag(gpu_t *g, WGPURenderPassEncoder rp, int index)
{
    uint32_t off = (uint32_t)index * g->ustride;
    wgpuRenderPassEncoderSetBindGroup(rp, 1, g->ubind, 1, &off);
}

static void cb_flush(void *uptr)
{
    gpu_t *g = uptr;

    if (g->ncalls > 0 && g->target && g->target_w > 0 && g->target_h > 0)
    {
        /* upload geometry + uniforms */
        size_t vbytes = (size_t)g->nverts * sizeof(NVGvertex);
        if (vbytes > g->vbuf_cap)
        {
            if (g->vbuf) { wgpuBufferDestroy(g->vbuf); wgpuBufferRelease(g->vbuf); }
            g->vbuf_cap = vbytes * 2;
            g->vbuf = make_buffer(g, g->vbuf_cap, WGPUBufferUsage_Vertex);
        }
        wgpuQueueWriteBuffer(g->queue, g->vbuf, 0, g->verts, (vbytes + 3) & ~(size_t)3);

        size_t ubytes = (size_t)g->nfrags * g->ustride;
        if (ubytes > g->ubuf_cap)
        {
            if (g->ubuf) { wgpuBufferDestroy(g->ubuf); wgpuBufferRelease(g->ubuf); }
            g->ubuf_cap = ubytes * 2;
            g->ubuf = make_buffer(g, g->ubuf_cap, WGPUBufferUsage_Uniform);
            rebuild_ubind(g);
        }
        unsigned char *stage = calloc(1, ubytes);
        if (stage)
        {
            for (int i = 0; i < g->nfrags; i++)
            {
                memcpy(stage + (size_t)i * g->ustride, &g->frags[i], sizeof(frag_t));
            }
            wgpuQueueWriteBuffer(g->queue, g->ubuf, 0, stage, ubytes);
            free(stage);
        }
        float vw[4] = { g->view_w, g->view_h, 0, 0 };
        wgpuQueueWriteBuffer(g->queue, g->view_buf, 0, vw, sizeof(vw));

        ensure_stencil(g);

        WGPUCommandEncoder enc = wgpuDeviceCreateCommandEncoder(g->device, NULL);
        WGPURenderPassColorAttachment ca = WGPU_RENDER_PASS_COLOR_ATTACHMENT_INIT;
        ca.view = g->target;
        ca.loadOp = g->keep ? WGPULoadOp_Load : WGPULoadOp_Clear;
        ca.storeOp = WGPUStoreOp_Store;
        ca.clearValue.r = g->clear[0]; ca.clearValue.g = g->clear[1];
        ca.clearValue.b = g->clear[2]; ca.clearValue.a = g->clear[3];
        WGPURenderPassDepthStencilAttachment da = WGPU_RENDER_PASS_DEPTH_STENCIL_ATTACHMENT_INIT;
        da.view = g->stencil_view;
        da.stencilLoadOp = WGPULoadOp_Clear;
        da.stencilStoreOp = WGPUStoreOp_Discard;
        da.stencilClearValue = 0;
        da.depthReadOnly = WGPU_FALSE;
        WGPURenderPassDescriptor rpd = WGPU_RENDER_PASS_DESCRIPTOR_INIT;
        rpd.colorAttachmentCount = 1;
        rpd.colorAttachments = &ca;
        rpd.depthStencilAttachment = &da;
        WGPURenderPassEncoder rp = wgpuCommandEncoderBeginRenderPass(enc, &rpd);

        wgpuRenderPassEncoderSetVertexBuffer(rp, 0, g->vbuf, 0, vbytes);
        wgpuRenderPassEncoderSetBindGroup(rp, 0, g->view_bind, 0, NULL);

        for (int i = 0; i < g->ncalls; i++)
        {
            call_t *c = &g->calls[i];
            texture_t *t = find_texture(g, c->image);
            wgpuRenderPassEncoderSetBindGroup(rp, 2, t ? t->bind : g->dummy.bind, 0, NULL);

            if (c->type == CALL_FILL)
            {
                set_pipe(g, rp, 0, MODE_STENCIL_WRITE);
                set_frag(g, rp, c->uniform);
                for (int p = 0; p < c->path_count; p++)
                {
                    path_t *pa = &g->paths[c->path_off + p];
                    draw_range(rp, pa->fill_off, pa->fill_count);
                }
                set_pipe(g, rp, 1, MODE_EQ0);
                set_frag(g, rp, c->uniform + 1);
                for (int p = 0; p < c->path_count; p++)
                {
                    path_t *pa = &g->paths[c->path_off + p];
                    draw_range(rp, pa->stroke_off, pa->stroke_count);
                }
                set_pipe(g, rp, 1, MODE_NEQ0_CLEAR);
                draw_range(rp, c->tri_off, c->tri_count);
            }
            else if (c->type == CALL_CONVEXFILL)
            {
                set_frag(g, rp, c->uniform);
                set_pipe(g, rp, 0, MODE_NONE);
                for (int p = 0; p < c->path_count; p++)
                {
                    path_t *pa = &g->paths[c->path_off + p];
                    draw_range(rp, pa->fill_off, pa->fill_count);
                }
                set_pipe(g, rp, 1, MODE_NONE);
                for (int p = 0; p < c->path_count; p++)
                {
                    path_t *pa = &g->paths[c->path_off + p];
                    draw_range(rp, pa->stroke_off, pa->stroke_count);
                }
            }
            else if (c->type == CALL_STROKE)
            {
                set_frag(g, rp, c->uniform);
                set_pipe(g, rp, 1, MODE_NONE);
                for (int p = 0; p < c->path_count; p++)
                {
                    path_t *pa = &g->paths[c->path_off + p];
                    draw_range(rp, pa->stroke_off, pa->stroke_count);
                }
            }
            else
            {
                set_frag(g, rp, c->uniform);
                set_pipe(g, rp, 0, MODE_NONE);
                draw_range(rp, c->tri_off, c->tri_count);
            }
        }

        wgpuRenderPassEncoderEnd(rp);
        wgpuRenderPassEncoderRelease(rp);
        WGPUCommandBuffer cb = wgpuCommandEncoderFinish(enc, NULL);
        wgpuQueueSubmit(g->queue, 1, &cb);
        wgpuCommandBufferRelease(cb);
        wgpuCommandEncoderRelease(enc);
    }

    g->nverts = g->ncalls = g->npaths = g->nfrags = 0;
}

static call_t *alloc_call(gpu_t *g)
{
    g->calls = grow(g->calls, &g->ccalls, g->ncalls + 1, sizeof(call_t));
    call_t *c = &g->calls[g->ncalls++];
    memset(c, 0, sizeof(*c));
    return c;
}

/* Emit fan as triangle list; returns vertex count. */
static int emit_fan(gpu_t *g, const NVGvertex *fan, int n)
{
    if (n < 3)
    {
        return 0;
    }
    int count = (n - 2) * 3;
    NVGvertex *v = alloc_verts(g, count);
    for (int i = 2; i < n; i++)
    {
        *v++ = fan[0];
        *v++ = fan[i - 1];
        *v++ = fan[i];
    }
    return count;
}

static void record_paths(gpu_t *g, call_t *c, const NVGpath *paths, int npaths, bool fills)
{
    g->paths = grow(g->paths, &g->cpaths, g->npaths + npaths, sizeof(path_t));
    c->path_off = g->npaths;
    c->path_count = npaths;
    g->npaths += npaths;
    for (int i = 0; i < npaths; i++)
    {
        path_t *p = &g->paths[c->path_off + i];
        memset(p, 0, sizeof(*p));
        if (fills && paths[i].nfill > 0)
        {
            p->fill_off = g->nverts;
            p->fill_count = emit_fan(g, paths[i].fill, paths[i].nfill);
        }
        if (paths[i].nstroke > 0)
        {
            p->stroke_off = g->nverts;
            p->stroke_count = paths[i].nstroke;
            NVGvertex *v = alloc_verts(g, paths[i].nstroke);
            memcpy(v, paths[i].stroke, sizeof(NVGvertex) * (size_t)paths[i].nstroke);
        }
    }
}

static void cb_fill(void *uptr, NVGpaint *paint, NVGcompositeOperationState op, NVGscissor *scissor,
                    float fringe, const float *bounds, const NVGpath *paths, int npaths)
{
    gpu_t *g = uptr;
    (void)op;
    call_t *c = alloc_call(g);
    c->image = paint->image;
    c->type = (npaths == 1 && paths[0].convex) ? CALL_CONVEXFILL : CALL_FILL;
    record_paths(g, c, paths, npaths, true);

    if (c->type == CALL_FILL)
    {
        c->tri_off = g->nverts;
        c->tri_count = 4;
        NVGvertex *q = alloc_verts(g, 4);
        q[0] = (NVGvertex){ bounds[2], bounds[3], 0.5f, 1.0f };
        q[1] = (NVGvertex){ bounds[2], bounds[1], 0.5f, 1.0f };
        q[2] = (NVGvertex){ bounds[0], bounds[3], 0.5f, 1.0f };
        q[3] = (NVGvertex){ bounds[0], bounds[1], 0.5f, 1.0f };
        c->uniform = g->nfrags;
        frag_t *f0 = alloc_frag(g);
        f0->stroke_thr = -1.0f;
        f0->shader_type = SHADER_SIMPLE;
        f0->stroke_mult = 1.0f;
        frag_t *f1 = alloc_frag(g);
        convert_paint(g, f1, paint, scissor, fringe, fringe, -1.0f);
    }
    else
    {
        c->uniform = g->nfrags;
        convert_paint(g, alloc_frag(g), paint, scissor, fringe, fringe, -1.0f);
    }
}

static void cb_stroke(void *uptr, NVGpaint *paint, NVGcompositeOperationState op, NVGscissor *scissor,
                      float fringe, float stroke_width, const NVGpath *paths, int npaths)
{
    gpu_t *g = uptr;
    (void)op;
    call_t *c = alloc_call(g);
    c->image = paint->image;
    c->type = CALL_STROKE;
    record_paths(g, c, paths, npaths, false);
    c->uniform = g->nfrags;
    convert_paint(g, alloc_frag(g), paint, scissor, stroke_width, fringe, -1.0f);
}

static void cb_triangles(void *uptr, NVGpaint *paint, NVGcompositeOperationState op, NVGscissor *scissor,
                         const NVGvertex *verts, int nverts, float fringe)
{
    gpu_t *g = uptr;
    (void)op; (void)fringe;
    call_t *c = alloc_call(g);
    c->image = paint->image;
    c->type = CALL_TRIANGLES;
    c->tri_off = g->nverts;
    c->tri_count = nverts;
    NVGvertex *v = alloc_verts(g, nverts);
    memcpy(v, verts, sizeof(NVGvertex) * (size_t)nverts);
    c->uniform = g->nfrags;
    frag_t *f = alloc_frag(g);
    convert_paint(g, f, paint, scissor, 1.0f, 1.0f, -1.0f);
    f->shader_type = SHADER_TRIS;
}

static void cb_delete(void *uptr)
{
    gpu_t *g = uptr;
    for (int i = 0; i < MAX_TEXTURES; i++)
    {
        if (g->textures[i].used) { free_texture(&g->textures[i]); }
    }
    free_texture(&g->dummy);
    for (int s = 0; s < 2; s++)
    {
        for (int m = 0; m < MODE_COUNT; m++)
        {
            if (g->pipe[s][m]) { wgpuRenderPipelineRelease(g->pipe[s][m]); }
        }
    }
    if (g->stencil_view) { wgpuTextureViewRelease(g->stencil_view); }
    if (g->stencil_tex) { wgpuTextureDestroy(g->stencil_tex); wgpuTextureRelease(g->stencil_tex); }
    if (g->vbuf) { wgpuBufferDestroy(g->vbuf); wgpuBufferRelease(g->vbuf); }
    if (g->ubuf) { wgpuBufferDestroy(g->ubuf); wgpuBufferRelease(g->ubuf); }
    if (g->ubind) { wgpuBindGroupRelease(g->ubind); }
    if (g->view_bind) { wgpuBindGroupRelease(g->view_bind); }
    if (g->view_buf) { wgpuBufferDestroy(g->view_buf); wgpuBufferRelease(g->view_buf); }
    if (g->sampler) { wgpuSamplerRelease(g->sampler); }
    if (g->layout) { wgpuPipelineLayoutRelease(g->layout); }
    for (int i = 0; i < 3; i++)
    {
        if (g->bgl[i]) { wgpuBindGroupLayoutRelease(g->bgl[i]); }
    }
    if (g->shader) { wgpuShaderModuleRelease(g->shader); }
    free(g->verts); free(g->calls); free(g->paths); free(g->frags);
    free(g);
}

/***************************************************************
** MARK: PUBLIC FUNCTIONS
***************************************************************/

NVGcontext *nvg_wgpu_create(WGPUDevice device, WGPUQueue queue, WGPUTextureFormat color_format)
{
    gpu_t *g = calloc(1, sizeof(*g));
    if (!g)
    {
        return NULL;
    }
    g->device = device;
    g->queue = queue;
    g->format = color_format;

    NVGparams p;
    memset(&p, 0, sizeof(p));
    p.userPtr = g;
    p.edgeAntiAlias = 1;
    p.renderCreate = cb_create;
    p.renderCreateTexture = cb_create_texture;
    p.renderDeleteTexture = cb_delete_texture;
    p.renderUpdateTexture = cb_update_texture;
    p.renderGetTextureSize = cb_texture_size;
    p.renderViewport = cb_viewport;
    p.renderCancel = cb_cancel;
    p.renderFlush = cb_flush;
    p.renderFill = cb_fill;
    p.renderStroke = cb_stroke;
    p.renderTriangles = cb_triangles;
    p.renderDelete = cb_delete;

    NVGcontext *ctx = nvgCreateInternal(&p);
    if (!ctx)
    {
        free(g);
    }
    return ctx;
}

void nvg_wgpu_delete(NVGcontext *ctx)
{
    nvgDeleteInternal(ctx);
}

void nvg_wgpu_set_target(NVGcontext *ctx, WGPUTextureView view, int width, int height, const float clear_rgba[4])
{
    gpu_t *g = nvgInternalParams(ctx)->userPtr;
    g->target = view;
    g->target_w = width;
    g->target_h = height;
    g->keep = !clear_rgba;
    for (int i = 0; i < 4; i++)
    {
        g->clear[i] = clear_rgba ? clear_rgba[i] : 0.0f;
    }
}

int nvg_wgpu_wrap_view(NVGcontext *ctx, WGPUTextureView view, int w, int h)
{
    gpu_t *g = nvgInternalParams(ctx)->userPtr;
    for (int i = 0; i < MAX_TEXTURES; i++)
    {
        texture_t *t = &g->textures[i];
        if (!t->used)
        {
            memset(t, 0, sizeof(*t));
            t->view = view;
            t->bind = make_tex_bind(g, view);
            t->w = w; t->h = h; t->type = NVG_TEXTURE_RGBA; t->flags = NVG_IMAGE_PREMULTIPLIED;
            t->used = true;
            t->external = true;
            return i + 1;
        }
    }
    return 0;
}
