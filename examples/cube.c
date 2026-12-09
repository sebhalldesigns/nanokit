#include "cube.h"
#include <math.h>
#include <string.h>

#define SV(s) ((WGPUStringView){ (s), WGPU_STRLEN })
#define MSAA 4

static const char k_wgsl[] =
    "struct U { mvp : mat4x4<f32>, rot : mat4x4<f32> };\n"
    "@group(0) @binding(0) var<uniform> u : U;\n"
    "struct VO { @builtin(position) p : vec4<f32>, @location(0) n : vec3<f32>, @location(1) c : vec3<f32> };\n"
    "@vertex fn vs(@location(0) p : vec3<f32>, @location(1) n : vec3<f32>, @location(2) c : vec3<f32>) -> VO {\n"
    "  var o : VO;\n"
    "  o.p = u.mvp * vec4<f32>(p, 1.0);\n"
    "  o.n = (u.rot * vec4<f32>(n, 0.0)).xyz;\n"
    "  o.c = c;\n"
    "  return o;\n"
    "}\n"
    "@fragment fn fs(i : VO) -> @location(0) vec4<f32> {\n"
    "  let l = normalize(vec3<f32>(0.4, 0.7, 0.6));\n"
    "  let d = max(dot(normalize(i.n), l), 0.0);\n"
    "  return vec4<f32>(i.c * (0.30 + 0.80 * d), 1.0);\n"
    "}\n";

typedef float m4[16]; /* column-major, WGSL layout */

static void m4_mul(m4 out, const m4 a, const m4 b)
{
    m4 r;
    for (int c = 0; c < 4; c++)
    {
        for (int row = 0; row < 4; row++)
        {
            float s = 0;
            for (int k = 0; k < 4; k++) { s += a[k * 4 + row] * b[c * 4 + k]; }
            r[c * 4 + row] = s;
        }
    }
    memcpy(out, r, sizeof(r));
}

static void m4_rot_y(m4 m, float a)
{
    float c = cosf(a), s = sinf(a);
    memset(m, 0, sizeof(m4));
    m[0] = c; m[2] = -s; m[5] = 1; m[8] = s; m[10] = c; m[15] = 1;
}

static void m4_rot_x(m4 m, float a)
{
    float c = cosf(a), s = sinf(a);
    memset(m, 0, sizeof(m4));
    m[0] = 1; m[5] = c; m[6] = s; m[9] = -s; m[10] = c; m[15] = 1;
}

/* Right-handed, depth 0..1 (WebGPU clip space). */
static void m4_perspective(m4 m, float fovy, float aspect, float n, float f)
{
    float t = 1.0f / tanf(fovy * 0.5f);
    memset(m, 0, sizeof(m4));
    m[0] = t / aspect; m[5] = t; m[10] = f / (n - f); m[11] = -1.0f; m[14] = n * f / (n - f);
}

static void make_cube(float *v, uint16_t *idx)
{
    static const float nrm[6][3] = { {1,0,0}, {-1,0,0}, {0,1,0}, {0,-1,0}, {0,0,1}, {0,0,-1} };
    static const float col[6][3] = { {0.93f,0.36f,0.33f}, {0.95f,0.60f,0.25f}, {0.40f,0.80f,0.45f},
                                     {0.30f,0.72f,0.78f}, {0.38f,0.55f,0.95f}, {0.70f,0.48f,0.92f} };
    for (int f = 0; f < 6; f++)
    {
        const float *n = nrm[f];
        /* tangent axes u,v with u x v = n */
        float u[3], w[3];
        if (n[0] != 0) { u[0] = 0; u[1] = 1; u[2] = 0; }
        else if (n[1] != 0) { u[0] = 0; u[1] = 0; u[2] = 1; }
        else { u[0] = 1; u[1] = 0; u[2] = 0; }
        w[0] = n[1] * u[2] - n[2] * u[1]; w[1] = n[2] * u[0] - n[0] * u[2]; w[2] = n[0] * u[1] - n[1] * u[0];
        static const float sx[4] = { -1, 1, 1, -1 }, sy[4] = { -1, -1, 1, 1 };
        for (int k = 0; k < 4; k++)
        {
            float *o = v + (f * 4 + k) * 9;
            for (int a = 0; a < 3; a++)
            {
                o[a] = n[a] + u[a] * sx[k] + w[a] * sy[k];
                o[3 + a] = n[a];
                o[6 + a] = col[f][a];
            }
        }
        /* u x w = n? u x w = u x (n x u) = n(u.u) - u(u.n) = n, so (-1,-1),(1,-1),(1,1) is CCW from outside */
        uint16_t b = (uint16_t)(f * 4);
        uint16_t q[6] = { 0, 1, 2, 0, 2, 3 };
        for (int k = 0; k < 6; k++) { idx[f * 6 + k] = b + q[k]; }
    }
}

static WGPUTexture make_tex(cube_t *c, int w, int h, WGPUTextureFormat fmt, WGPUTextureUsage usage, int samples)
{
    WGPUTextureDescriptor d = WGPU_TEXTURE_DESCRIPTOR_INIT;
    d.usage = usage;
    d.dimension = WGPUTextureDimension_2D;
    d.size.width = (uint32_t)w; d.size.height = (uint32_t)h; d.size.depthOrArrayLayers = 1;
    d.format = fmt;
    d.mipLevelCount = 1;
    d.sampleCount = (uint32_t)samples;
    return wgpuDeviceCreateTexture(c->device, &d);
}

static void drop_targets(cube_t *c)
{
    WGPUTexture *t[3] = { &c->color, &c->msaa, &c->depth };
    WGPUTextureView *v[3] = { &c->color_view, &c->msaa_view, &c->depth_view };
    for (int i = 0; i < 3; i++)
    {
        if (*v[i]) { wgpuTextureViewRelease(*v[i]); *v[i] = NULL; }
        if (*t[i]) { wgpuTextureDestroy(*t[i]); wgpuTextureRelease(*t[i]); *t[i] = NULL; }
    }
}

bool cube_init(cube_t *c, WGPUDevice device, WGPUQueue queue)
{
    memset(c, 0, sizeof(*c));
    c->device = device;
    c->queue = queue;

    WGPUShaderSourceWGSL src = WGPU_SHADER_SOURCE_WGSL_INIT;
    src.code = SV(k_wgsl);
    WGPUShaderModuleDescriptor sd = WGPU_SHADER_MODULE_DESCRIPTOR_INIT;
    sd.nextInChain = &src.chain;
    WGPUShaderModule sm = wgpuDeviceCreateShaderModule(device, &sd);

    WGPUBindGroupLayoutEntry be = WGPU_BIND_GROUP_LAYOUT_ENTRY_INIT;
    be.binding = 0;
    be.visibility = WGPUShaderStage_Vertex | WGPUShaderStage_Fragment;
    be.buffer.type = WGPUBufferBindingType_Uniform;
    WGPUBindGroupLayoutDescriptor bld = WGPU_BIND_GROUP_LAYOUT_DESCRIPTOR_INIT;
    bld.entryCount = 1; bld.entries = &be;
    WGPUBindGroupLayout bgl = wgpuDeviceCreateBindGroupLayout(device, &bld);
    WGPUPipelineLayoutDescriptor pld = WGPU_PIPELINE_LAYOUT_DESCRIPTOR_INIT;
    pld.bindGroupLayoutCount = 1; pld.bindGroupLayouts = &bgl;
    WGPUPipelineLayout pl = wgpuDeviceCreatePipelineLayout(device, &pld);

    WGPUVertexAttribute at[3] = { WGPU_VERTEX_ATTRIBUTE_INIT, WGPU_VERTEX_ATTRIBUTE_INIT, WGPU_VERTEX_ATTRIBUTE_INIT };
    for (int i = 0; i < 3; i++)
    {
        at[i].format = WGPUVertexFormat_Float32x3;
        at[i].offset = (uint64_t)(i * 12);
        at[i].shaderLocation = (uint32_t)i;
    }
    WGPUVertexBufferLayout vl = WGPU_VERTEX_BUFFER_LAYOUT_INIT;
    vl.arrayStride = 36; vl.attributeCount = 3; vl.attributes = at;

    WGPUColorTargetState ct = WGPU_COLOR_TARGET_STATE_INIT;
    ct.format = WGPUTextureFormat_RGBA8Unorm;
    WGPUDepthStencilState ds = WGPU_DEPTH_STENCIL_STATE_INIT;
    ds.format = WGPUTextureFormat_Depth32Float;
    ds.depthWriteEnabled = WGPUOptionalBool_True;
    ds.depthCompare = WGPUCompareFunction_Less;
    WGPUFragmentState fs = WGPU_FRAGMENT_STATE_INIT;
    fs.module = sm; fs.entryPoint = SV("fs"); fs.targetCount = 1; fs.targets = &ct;

    WGPURenderPipelineDescriptor pd = WGPU_RENDER_PIPELINE_DESCRIPTOR_INIT;
    pd.layout = pl;
    pd.vertex.module = sm; pd.vertex.entryPoint = SV("vs"); pd.vertex.bufferCount = 1; pd.vertex.buffers = &vl;
    pd.primitive.topology = WGPUPrimitiveTopology_TriangleList;
    pd.primitive.cullMode = WGPUCullMode_Back;
    pd.primitive.frontFace = WGPUFrontFace_CCW;
    pd.depthStencil = &ds;
    pd.multisample.count = MSAA;
    pd.multisample.mask = 0xFFFFFFFF;
    pd.fragment = &fs;
    c->pipe = wgpuDeviceCreateRenderPipeline(device, &pd);

    float verts[24 * 9];
    uint16_t idx[36];
    make_cube(verts, idx);
    WGPUBufferDescriptor bd = WGPU_BUFFER_DESCRIPTOR_INIT;
    bd.usage = WGPUBufferUsage_Vertex | WGPUBufferUsage_CopyDst; bd.size = sizeof(verts);
    c->vbuf = wgpuDeviceCreateBuffer(device, &bd);
    wgpuQueueWriteBuffer(queue, c->vbuf, 0, verts, sizeof(verts));
    bd.usage = WGPUBufferUsage_Index | WGPUBufferUsage_CopyDst; bd.size = sizeof(idx);
    c->ibuf = wgpuDeviceCreateBuffer(device, &bd);
    wgpuQueueWriteBuffer(queue, c->ibuf, 0, idx, sizeof(idx));
    bd.usage = WGPUBufferUsage_Uniform | WGPUBufferUsage_CopyDst; bd.size = 128;
    c->ubuf = wgpuDeviceCreateBuffer(device, &bd);

    WGPUBindGroupEntry e = WGPU_BIND_GROUP_ENTRY_INIT;
    e.binding = 0; e.buffer = c->ubuf; e.size = 128;
    WGPUBindGroupDescriptor bgd = WGPU_BIND_GROUP_DESCRIPTOR_INIT;
    bgd.layout = bgl; bgd.entryCount = 1; bgd.entries = &e;
    c->bind = wgpuDeviceCreateBindGroup(device, &bgd);

    wgpuShaderModuleRelease(sm);
    wgpuPipelineLayoutRelease(pl);
    wgpuBindGroupLayoutRelease(bgl);
    return c->pipe && c->vbuf && c->bind;
}

bool cube_resize(cube_t *c, int w, int h)
{
    if (w < 1) { w = 1; }
    if (h < 1) { h = 1; }
    if (c->color && c->w == w && c->h == h)
    {
        return false;
    }
    drop_targets(c);
    c->w = w; c->h = h;
    c->color = make_tex(c, w, h, WGPUTextureFormat_RGBA8Unorm, WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_TextureBinding, 1);
    c->msaa = make_tex(c, w, h, WGPUTextureFormat_RGBA8Unorm, WGPUTextureUsage_RenderAttachment, MSAA);
    c->depth = make_tex(c, w, h, WGPUTextureFormat_Depth32Float, WGPUTextureUsage_RenderAttachment, MSAA);
    c->color_view = wgpuTextureCreateView(c->color, NULL);
    c->msaa_view = wgpuTextureCreateView(c->msaa, NULL);
    c->depth_view = wgpuTextureCreateView(c->depth, NULL);
    return true;
}

void cube_render(cube_t *c, float t)
{
    m4 proj, view = { 1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,-7.0f,1 }, ry, rx, rot, mv, u[2];
    m4_perspective(proj, 0.62f, (float)c->w / (float)c->h, 0.1f, 50.0f);
    if (!c->manual) { c->yaw = t * 0.9f; c->pitch = 0.5f + 0.25f * sinf(t * 0.5f); }
    m4_rot_y(ry, c->yaw);
    m4_rot_x(rx, c->pitch);
    m4_mul(rot, rx, ry);
    m4_mul(mv, view, rot);
    m4_mul(u[0], proj, mv);
    memcpy(u[1], rot, sizeof(m4));
    wgpuQueueWriteBuffer(c->queue, c->ubuf, 0, u, sizeof(u));

    WGPUCommandEncoder enc = wgpuDeviceCreateCommandEncoder(c->device, NULL);
    WGPURenderPassColorAttachment ca = WGPU_RENDER_PASS_COLOR_ATTACHMENT_INIT;
    ca.view = c->msaa_view;
    ca.resolveTarget = c->color_view;
    ca.loadOp = WGPULoadOp_Clear;
    ca.storeOp = WGPUStoreOp_Discard;
    ca.clearValue.r = 0.086; ca.clearValue.g = 0.098; ca.clearValue.b = 0.125; ca.clearValue.a = 1.0;
    WGPURenderPassDepthStencilAttachment da = WGPU_RENDER_PASS_DEPTH_STENCIL_ATTACHMENT_INIT;
    da.view = c->depth_view;
    da.depthLoadOp = WGPULoadOp_Clear;
    da.depthStoreOp = WGPUStoreOp_Discard;
    da.depthClearValue = 1.0f;
    WGPURenderPassDescriptor rpd = WGPU_RENDER_PASS_DESCRIPTOR_INIT;
    rpd.colorAttachmentCount = 1; rpd.colorAttachments = &ca; rpd.depthStencilAttachment = &da;
    WGPURenderPassEncoder rp = wgpuCommandEncoderBeginRenderPass(enc, &rpd);
    wgpuRenderPassEncoderSetPipeline(rp, c->pipe);
    wgpuRenderPassEncoderSetBindGroup(rp, 0, c->bind, 0, NULL);
    wgpuRenderPassEncoderSetVertexBuffer(rp, 0, c->vbuf, 0, 24 * 36);
    wgpuRenderPassEncoderSetIndexBuffer(rp, c->ibuf, WGPUIndexFormat_Uint16, 0, 72);
    wgpuRenderPassEncoderDrawIndexed(rp, 36, 1, 0, 0, 0);
    wgpuRenderPassEncoderEnd(rp);
    wgpuRenderPassEncoderRelease(rp);
    WGPUCommandBuffer cb = wgpuCommandEncoderFinish(enc, NULL);
    wgpuQueueSubmit(c->queue, 1, &cb);
    wgpuCommandBufferRelease(cb);
    wgpuCommandEncoderRelease(enc);
}

bool cube_sync(cube_t *c, NVGcontext *vg, const char *id, float dpr, float t)
{
    nk_rect_t r;
    if (!nk_canvas_rect(id, &r) || r.w < 1 || r.h < 1)
    {
        return false;
    }
    if (cube_resize(c, (int)(r.w * dpr + 0.5f), (int)(r.h * dpr + 0.5f)) || !c->image)
    {
        if (c->image) { nvgDeleteImage(vg, c->image); }
        c->image = nvg_wgpu_wrap_view(vg, c->color_view, c->w, c->h);
        nk_canvas_set_image(id, c->image);
    }
    cube_render(c, t);
    return true;
}

void cube_drag(cube_t *c, float dx, float dy)
{
    c->manual = true;
    c->yaw += dx * 0.01f;
    c->pitch += dy * 0.01f;
    if (c->pitch > 1.5f) { c->pitch = 1.5f; }
    if (c->pitch < -1.5f) { c->pitch = -1.5f; }
}
