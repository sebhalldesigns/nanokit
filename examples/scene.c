/***************************************************************
**
** Nanokit Example File
**
** File         :  scene.c
** Module       :  examples
** Author       :  SH
** Created      :  2026-12-29 (YYYY-MM-DD)
** License      :  MIT
** Description  :  A lit 3D scene drawn straight into the window (nk_app_def_t.draw)
**                 with an HTML panel over it (scene/): touch, mouse, keyboard,
**                 controller and, when built with NANOKIT_AUDIO, a click sound.
**                 Drag orbits, two fingers pan, zoom and turn; WASD or the left
**                 stick moves; M captures the mouse, Escape lets it go; F11 is full screen; Space
**                 pauses, and a paused scene is only drawn when something changes.
**                 Env SCENE_TRACE=1 logs the input.
**
***************************************************************/

/***************************************************************
** MARK: INCLUDES
***************************************************************/

#include <nanokit.h>

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef SCENE_AUDIO
#include <SDL3/SDL_audio.h>
#include <SDL3/SDL_init.h>
#endif

/***************************************************************
** MARK: CONSTANTS & MACROS
***************************************************************/

#define SV(s) ((WGPUStringView){ (s), WGPU_STRLEN })
#define GRID 21                 /* boxes per side */
#define BOXES (GRID * GRID + 1) /* and the ground */
#define PI 3.14159265f

/* A box per instance, its corners made from the vertex index. The window isn't sRGB: the shader encodes. */
static const char k_wgsl[] =
    "struct U { vp : mat4x4<f32>, eye : vec4<f32>, lamp : vec4<f32> };\n"
    "struct Box { pos : vec4<f32>, size : vec4<f32>, color : vec4<f32> };\n"
    "@group(0) @binding(0) var<uniform> u : U;\n"
    "@group(0) @binding(1) var<storage, read> boxes : array<Box>;\n"
    "struct VO { @builtin(position) p : vec4<f32>, @location(0) w : vec3<f32>, @location(1) n : vec3<f32>, @location(2) c : vec3<f32> };\n"
    "@vertex fn vs(@builtin(vertex_index) v : u32, @builtin(instance_index) i : u32) -> VO {\n"
    "  var quad = array<vec2<f32>, 6>(vec2(-1.0, -1.0), vec2(1.0, -1.0), vec2(1.0, 1.0), vec2(-1.0, -1.0), vec2(1.0, 1.0), vec2(-1.0, 1.0));\n"
    "  let face = v / 6u;\n"
    "  let axis = face / 2u;\n"
    "  let side = 1.0 - 2.0 * f32(face % 2u);\n"
    "  let q = quad[v % 6u];\n"
    "  var c = vec3<f32>(side, q.x * side, q.y);\n"
    "  var n = vec3<f32>(side, 0.0, 0.0);\n"
    "  if (axis == 1u) { c = c.zxy; n = n.zxy; }\n"
    "  if (axis == 2u) { c = c.yzx; n = n.yzx; }\n"
    "  let b = boxes[i];\n"
    "  var o : VO;\n"
    "  o.w = b.pos.xyz + c * b.size.xyz;\n"
    "  o.p = u.vp * vec4<f32>(o.w, 1.0);\n"
    "  o.n = n;\n"
    "  o.c = b.color.rgb;\n"
    "  return o;\n"
    "}\n"
    "@fragment fn fs(i : VO) -> @location(0) vec4<f32> {\n"
    "  let n = normalize(i.n);\n"
    "  let v = normalize(u.eye.xyz - i.w);\n"
    "  let sun = normalize(vec3<f32>(0.5, 0.8, 0.3));\n"
    "  var c = i.c * (mix(vec3<f32>(0.05, 0.05, 0.06), vec3<f32>(0.13, 0.17, 0.24), n.y * 0.5 + 0.5) + vec3<f32>(0.55, 0.50, 0.42) * max(dot(n, sun), 0.0));\n"
    "  let d = u.lamp.xyz - i.w;\n"
    "  let l = normalize(d);\n"
    "  let a = 14.0 * u.lamp.w / (1.0 + dot(d, d));\n"
    "  c += vec3<f32>(1.0, 0.55, 0.2) * a * (i.c * max(dot(n, l), 0.0) + 0.3 * pow(max(dot(n, normalize(l + v)), 0.0), 40.0));\n"
    "  c = mix(vec3<f32>(0.020, 0.028, 0.045), c, exp(-0.0009 * dot(u.eye.xyz - i.w, u.eye.xyz - i.w)));\n"
    "  return vec4<f32>(pow(c / (1.0 + c), vec3<f32>(1.0 / 2.2)) * 1.15, 1.0);\n"
    "}\n";

static const WGPUFeatureName k_features[] =
{
    WGPUFeatureName_TextureCompressionASTC, WGPUFeatureName_TextureCompressionBC, WGPUFeatureName_TimestampQuery,
};

/***************************************************************
** MARK: TYPEDEFS
***************************************************************/

typedef float m4[16];           /* column-major, WGSL layout */
typedef struct { float pos[4], size[4], color[4]; } box_t;
typedef struct { m4 vp; float eye[4], lamp[4]; } uniforms_t;

/***************************************************************
** MARK: STATIC VARIABLES
***************************************************************/

static WGPURenderPipeline g_pipe;
static WGPUBuffer g_ubuf, g_boxes;
static WGPUBindGroup g_bind;

static float g_yaw = 0.7f, g_pitch = 0.6f, g_dist = 22.0f, g_x, g_z;    /* the camera orbits (g_x, 0, g_z) */
static bool g_playing = true;
static double g_time, g_last;   /* the scene's clock; the last frame's t */
static float g_lamp = 1.0f;

static struct { bool down; float x, y; } g_touch[NK_TOUCH_MAX];
static bool g_keys[256];
static float g_pad[6];
static bool g_captured;

static int g_frames;
static double g_stats_t;
static char g_gpu_text[128];
static bool g_trace;

/***************************************************************
** MARK: STATIC FUNCTION DEFS
***************************************************************/

/* ---- Sound ---- */

#ifdef SCENE_AUDIO
static SDL_AudioStream *g_audio;

static void play_click(void)
{
    static float wave[4800];
    if (!g_audio)
    {
        const SDL_AudioSpec spec = { SDL_AUDIO_F32, 1, 48000 };
        if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) { return; }
        g_audio = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, NULL, NULL);
        if (!g_audio) { fprintf(stderr, "scene: no sound: %s\n", SDL_GetError()); return; }
        for (int i = 0; i < 4800; i++) { wave[i] = 0.2f * sinf((float)i * 2.0f * PI * 660.0f / 48000.0f) * expf(-(float)i / 700.0f); }
        SDL_ResumeAudioStreamDevice(g_audio);
    }
    SDL_ClearAudioStream(g_audio);
    SDL_PutAudioStreamData(g_audio, wave, sizeof wave);
}
#else
static void play_click(void) { }
#endif

/* ---- Camera ---- */

static void orbit(float dx, float dy)
{
    g_yaw -= dx * 0.008f;
    g_pitch = fminf(fmaxf(g_pitch + dy * 0.008f, 0.08f), 1.5f);
}

/* Move the ground under the pointer by dx, dy page units. */
static void pan(float dx, float dy)
{
    float s = g_dist * 0.0016f;
    g_x -= (dx * cosf(g_yaw) + dy * sinf(g_yaw)) * s;
    g_z -= (dy * cosf(g_yaw) - dx * sinf(g_yaw)) * s;
}

static void zoom(float by)
{
    g_dist = fminf(fmaxf(g_dist / by, 5.0f), 60.0f);
}

static void look_at(m4 m, const float e[3], const float t[3])
{
    float f[3] = { t[0] - e[0], t[1] - e[1], t[2] - e[2] };
    float l = 1.0f / sqrtf(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]);
    for (int i = 0; i < 3; i++) { f[i] *= l; }
    float h = 1.0f / sqrtf(f[0] * f[0] + f[2] * f[2]);
    float s[3] = { -f[2] * h, 0.0f, f[0] * h };
    float u[3] = { s[1] * f[2] - s[2] * f[1], s[2] * f[0] - s[0] * f[2], s[0] * f[1] - s[1] * f[0] };
    for (int i = 0; i < 3; i++)
    {
        m[i * 4] = s[i]; m[i * 4 + 1] = u[i]; m[i * 4 + 2] = -f[i]; m[i * 4 + 3] = 0.0f;
    }
    m[12] = -(s[0] * e[0] + s[1] * e[1] + s[2] * e[2]);
    m[13] = -(u[0] * e[0] + u[1] * e[1] + u[2] * e[2]);
    m[14] = f[0] * e[0] + f[1] * e[1] + f[2] * e[2];
    m[15] = 1.0f;
}

/* Right-handed, depth 0..1, times view. */
static void project(m4 out, const m4 view, float fovy, float aspect, float n, float f)
{
    float t = 1.0f / tanf(fovy * 0.5f), a = f / (n - f), b = n * f / (n - f);
    for (int c = 0; c < 4; c++)
    {
        out[c * 4] = view[c * 4] * t / aspect;
        out[c * 4 + 1] = view[c * 4 + 1] * t;
        out[c * 4 + 2] = view[c * 4 + 2] * a + view[c * 4 + 3] * b;
        out[c * 4 + 3] = -view[c * 4 + 2];
    }
}

/* ---- Input ---- */

static bool on_touch(const nk_touch_t *t, void *user)
{
    (void)user;
    if (g_trace && t->phase != NK_TOUCH_MOVED)
    {
        fprintf(stderr, "scene: touch %d %s %.0f,%.0f t %.3f\n", t->id, (const char *[]){ "began", "", "ended", "cancelled" }[t->phase], t->x, t->y, t->t);
    }
    /* The finger's partner: any other one that is down */
    int o = 0;
    while (o < NK_TOUCH_MAX && (o == t->id || !g_touch[o].down)) { o++; }
    if (t->phase == NK_TOUCH_MOVED && o == NK_TOUCH_MAX) { orbit(t->dx, t->dy); }
    else if (t->phase == NK_TOUCH_MOVED)
    {
        /* Both fingers' share of the gesture comes from each one's own movement around the other. */
        float ax = g_touch[t->id].x - g_touch[o].x, ay = g_touch[t->id].y - g_touch[o].y;
        float bx = t->x - g_touch[o].x, by = t->y - g_touch[o].y;
        pan(t->dx * 0.5f, t->dy * 0.5f);
        zoom(fmaxf(hypotf(bx, by), 20.0f) / fmaxf(hypotf(ax, ay), 20.0f));
        g_yaw += atan2f(ax * by - ay * bx, ax * bx + ay * by);
    }
    g_touch[t->id].x = t->x;
    g_touch[t->id].y = t->y;
    g_touch[t->id].down = t->phase == NK_TOUCH_BEGAN || t->phase == NK_TOUCH_MOVED;
    return true;
}

static bool on_mouse(const nk_mouse_t *m, void *user)
{
    (void)user;
    if (g_trace && m->kind != NK_MOUSE_MOVED) { fprintf(stderr, "scene: mouse %d button %d wheel %.0f\n", m->kind, m->button, m->dy); }
    switch (m->kind)
    {
    case NK_MOUSE_MOVED:
        if (m->captured) { orbit(m->dx * 0.5f, m->dy * 0.5f); }
        else if (m->buttons & (1u << NK_BUTTON_LEFT)) { orbit(m->dx, m->dy); }
        else if (m->buttons & (1u << NK_BUTTON_RIGHT)) { pan(m->dx, m->dy); }
        else { return false; }
        return true;
    case NK_MOUSE_WHEEL: zoom(expf(-m->dy * 0.002f)); return true;
    case NK_MOUSE_PINCH: zoom(m->scale); return true;
    default: return false;
    }
}

static void set_playing(bool on)
{
    g_playing = on;
    nk_js_emit("playing", on ? "true" : "false");
}

static bool on_key(const nk_key_event_t *k, void *user)
{
    (void)user;
    if (g_trace) { fprintf(stderr, "scene: key %d %s\n", k->code, k->down ? "down" : "up"); }
    if (k->code < 256) { g_keys[k->code] = k->down; }
    if (!k->down || k->repeat) { return true; }
    if (k->code == NK_CODE_SPACE) { set_playing(!g_playing); }
    if (k->code == NK_CODE_M) { g_captured = nk_app_capture_mouse(!g_captured); }
    if (k->code == NK_CODE_F1 + 10 || (k->code == NK_CODE_ENTER && (k->mods & NK_MOD_ALT))) { nk_app_set_fullscreen(!nk_app_is_fullscreen()); }
    if (k->code == NK_CODE_ESCAPE) { nk_app_capture_mouse(false); g_captured = false; }
    return true;
}

static bool on_pad(const nk_pad_event_t *p, void *user)
{
    (void)user;
    if (g_trace) { fprintf(stderr, "scene: pad %d kind %d button %d axis %d value %.2f %s\n", p->id, p->kind, p->button, p->axis, p->value, p->name ? p->name : ""); }
    if (p->kind == NK_PAD_AXIS) { g_pad[p->axis] = fabsf(p->value) < 0.15f ? 0.0f : p->value; }
    if (p->kind == NK_PAD_BUTTON && p->button == NK_PAD_SOUTH && p->value > 0.0f)
    {
        set_playing(!g_playing);
        nk_app_pad_rumble(p->id, 0.3f, 0.6f, 80);
    }
    return true;
}

/* Keys and sticks that are held. True while any is. */
static bool steer(float dt)
{
    float x = (float)(g_keys[NK_CODE_D] - g_keys[NK_CODE_A]) + g_pad[NK_PAD_LEFT_X];
    float y = (float)(g_keys[NK_CODE_S] - g_keys[NK_CODE_W]) + g_pad[NK_PAD_LEFT_Y];
    float z = g_pad[NK_PAD_RIGHT_TRIGGER] - g_pad[NK_PAD_LEFT_TRIGGER];
    float rx = g_pad[NK_PAD_RIGHT_X], ry = g_pad[NK_PAD_RIGHT_Y];
    pan(-x * dt * 600.0f, -y * dt * 600.0f);
    orbit(rx * dt * 300.0f, ry * dt * 300.0f);
    zoom(expf(z * dt * 1.5f));
    return x != 0.0f || y != 0.0f || z != 0.0f || rx != 0.0f || ry != 0.0f;
}

/* ---- Page commands ---- */

static const char *cmd_play(const char *args, void *user)
{
    (void)args; (void)user;
    play_click();
    g_playing = !g_playing;
    if (g_trace) { fprintf(stderr, "scene: playing %d\n", g_playing); }
    return g_playing ? "true" : "false";
}

static const char *cmd_lamp(const char *args, void *user)
{
    (void)user;
    play_click();
    g_lamp = fminf(fmaxf(g_lamp + (float)atof(args), 0.0f), 3.0f);
    return NULL;
}

/* The next way to show frames that this display can do: vsync, newest frame, at once (a little under the refresh rate,
   for variable refresh). */
static const char *cmd_present(const char *args, void *user)
{
    static const char *const names[] = { "\"Vsync\"", "\"Latest\"", "\"Now\"" };
    static int mode = NK_PRESENT_VSYNC;
    (void)user;
    if (atoi(args))
    {
        do { mode = (mode + 1) % 3; } while (!nk_app_can_present((nk_present_mode_t)mode) && mode != NK_PRESENT_VSYNC);
        float hz = nk_app_refresh_rate();
        nk_app_set_present(&(nk_present_t){ .mode = (nk_present_mode_t)mode, .max_fps = mode == NK_PRESENT_NOW && hz > 0.0f ? hz * 0.97f : 0.0f });
    }
    return names[mode];
}

static const char *cmd_gpu(const char *args, void *user)
{
    (void)args; (void)user;
    return g_gpu_text;
}

/* ---- Hooks ---- */

static void app_init(void *user)
{
    (void)user;
    g_trace = getenv("SCENE_TRACE") != NULL;
    nk_js_register("scene.play", cmd_play, NULL);
    nk_js_register("scene.lamp", cmd_lamp, NULL);
    nk_js_register("scene.present", cmd_present, NULL);
    nk_js_register("scene.gpu", cmd_gpu, NULL);
}

static void app_gpu_init(const nk_app_gpu_t *gpu, void *user)
{
    (void)user;
    WGPULimits limits = WGPU_LIMITS_INIT;
    wgpuDeviceGetLimits(gpu->device, &limits);
    snprintf(g_gpu_text, sizeof g_gpu_text, "{\"astc\":%d,\"bc\":%d,\"timestamps\":%d,\"textures\":%u}",
             (int)wgpuDeviceHasFeature(gpu->device, k_features[0]), (int)wgpuDeviceHasFeature(gpu->device, k_features[1]),
             (int)wgpuDeviceHasFeature(gpu->device, k_features[2]), limits.maxSampledTexturesPerShaderStage);

    WGPUAdapterInfo info = WGPU_ADAPTER_INFO_INIT;
    if (g_trace && wgpuAdapterGetInfo(gpu->adapter, &info) == WGPUStatus_Success)
    {
        fprintf(stderr, "scene: %.*s, backend %d, %.0f Hz, modes%s%s%s, %s\n", (int)info.device.length, info.device.data, (int)info.backendType, (double)nk_app_refresh_rate(),
                nk_app_can_present(NK_PRESENT_VSYNC) ? " vsync" : "", nk_app_can_present(NK_PRESENT_LATEST) ? " latest" : "",
                nk_app_can_present(NK_PRESENT_NOW) ? " now" : "", g_gpu_text);
        wgpuAdapterInfoFreeMembers(info);
    }

    WGPUShaderSourceWGSL src = WGPU_SHADER_SOURCE_WGSL_INIT;
    src.code = SV(k_wgsl);
    WGPUShaderModuleDescriptor sd = WGPU_SHADER_MODULE_DESCRIPTOR_INIT;
    sd.nextInChain = &src.chain;
    WGPUShaderModule sm = wgpuDeviceCreateShaderModule(gpu->device, &sd);

    WGPUColorTargetState ct = WGPU_COLOR_TARGET_STATE_INIT;
    ct.format = gpu->format;
    WGPUFragmentState fs = WGPU_FRAGMENT_STATE_INIT;
    fs.module = sm; fs.entryPoint = SV("fs"); fs.targetCount = 1; fs.targets = &ct;
    WGPUDepthStencilState ds = WGPU_DEPTH_STENCIL_STATE_INIT;
    ds.format = WGPUTextureFormat_Depth32Float;
    ds.depthWriteEnabled = WGPUOptionalBool_True;
    ds.depthCompare = WGPUCompareFunction_Less;
    WGPURenderPipelineDescriptor pd = WGPU_RENDER_PIPELINE_DESCRIPTOR_INIT;
    pd.vertex.module = sm; pd.vertex.entryPoint = SV("vs");
    pd.primitive.topology = WGPUPrimitiveTopology_TriangleList;
    pd.primitive.cullMode = WGPUCullMode_Back;
    pd.primitive.frontFace = WGPUFrontFace_CCW;
    pd.depthStencil = &ds;
    pd.multisample.count = 4;
    pd.multisample.mask = 0xFFFFFFFF;
    pd.fragment = &fs;
    g_pipe = wgpuDeviceCreateRenderPipeline(gpu->device, &pd);
    wgpuShaderModuleRelease(sm);

    WGPUBufferDescriptor bd = WGPU_BUFFER_DESCRIPTOR_INIT;
    bd.usage = WGPUBufferUsage_Uniform | WGPUBufferUsage_CopyDst; bd.size = sizeof(uniforms_t);
    g_ubuf = wgpuDeviceCreateBuffer(gpu->device, &bd);
    bd.usage = WGPUBufferUsage_Storage | WGPUBufferUsage_CopyDst; bd.size = sizeof(box_t) * BOXES;
    g_boxes = wgpuDeviceCreateBuffer(gpu->device, &bd);
    WGPUBindGroupEntry e[2] = { WGPU_BIND_GROUP_ENTRY_INIT, WGPU_BIND_GROUP_ENTRY_INIT };
    e[0].binding = 0; e[0].buffer = g_ubuf; e[0].size = sizeof(uniforms_t);
    e[1].binding = 1; e[1].buffer = g_boxes; e[1].size = sizeof(box_t) * BOXES;
    WGPUBindGroupLayout bgl = wgpuRenderPipelineGetBindGroupLayout(g_pipe, 0);
    WGPUBindGroupDescriptor bgd = WGPU_BIND_GROUP_DESCRIPTOR_INIT;
    bgd.layout = bgl; bgd.entryCount = 2; bgd.entries = e;
    g_bind = wgpuDeviceCreateBindGroup(gpu->device, &bgd);
    wgpuBindGroupLayoutRelease(bgl);
}

static void fill_boxes(WGPUQueue queue)
{
    static box_t b[BOXES];
    for (int i = 0; i < GRID * GRID; i++)
    {
        float x = (float)(i % GRID - GRID / 2) * 1.3f, z = (float)(i / GRID - GRID / 2) * 1.3f;
        float h = 0.35f + 0.9f * (0.5f + 0.5f * sinf(x * 0.7f + (float)g_time) * cosf(z * 0.6f - (float)g_time * 0.8f));
        b[i] = (box_t){ { x, h, z, 0 }, { 0.5f, h, 0.5f, 0 }, { 0.20f + 0.35f * h, 0.42f, 0.75f - 0.35f * h, 1 } };
    }
    b[BOXES - 1] = (box_t){ { 0, -0.5f, 0, 0 }, { 80, 0.5f, 80, 0 }, { 0.35f, 0.36f, 0.38f, 1 } };
    wgpuQueueWriteBuffer(queue, g_boxes, 0, b, sizeof b);
}

static bool app_draw(const nk_app_gpu_t *gpu, const nk_app_target_t *target, void *user)
{
    (void)user;
    /* A frame after a pause in drawing is no long step */
    float dt = (float)fmin(fmax(target->t - g_last, 0.0), 0.05);
    g_last = target->t;
    bool steering = steer(dt);
    if (g_playing) { g_time += dt; }
    fill_boxes(gpu->queue);

    uniforms_t u = { .lamp = { 7.0f * sinf((float)g_time * 0.7f), 3.2f, 7.0f * cosf((float)g_time * 0.7f), g_lamp } };
    u.eye[0] = g_x + g_dist * cosf(g_pitch) * sinf(g_yaw);
    u.eye[1] = g_dist * sinf(g_pitch);
    u.eye[2] = g_z + g_dist * cosf(g_pitch) * cosf(g_yaw);
    m4 view;
    look_at(view, u.eye, (const float[3]){ g_x, 0.0f, g_z });
    project(u.vp, view, 0.8f, (float)target->width / (float)target->height, 0.1f, 200.0f);
    wgpuQueueWriteBuffer(gpu->queue, g_ubuf, 0, &u, sizeof u);

    WGPUCommandEncoder enc = wgpuDeviceCreateCommandEncoder(gpu->device, NULL);
    WGPURenderPassColorAttachment ca = WGPU_RENDER_PASS_COLOR_ATTACHMENT_INIT;
    ca.view = target->color;
    ca.resolveTarget = target->resolve;
    ca.loadOp = WGPULoadOp_Clear;
    ca.storeOp = target->resolve ? WGPUStoreOp_Discard : WGPUStoreOp_Store;
    ca.clearValue = (WGPUColor){ 0.19, 0.22, 0.27, 1.0 };
    WGPURenderPassDepthStencilAttachment da = WGPU_RENDER_PASS_DEPTH_STENCIL_ATTACHMENT_INIT;
    da.view = target->depth;
    da.depthLoadOp = WGPULoadOp_Clear;
    da.depthStoreOp = WGPUStoreOp_Discard;
    da.depthClearValue = 1.0f;
    WGPURenderPassDescriptor rpd = WGPU_RENDER_PASS_DESCRIPTOR_INIT;
    rpd.colorAttachmentCount = 1; rpd.colorAttachments = &ca; rpd.depthStencilAttachment = &da;
    WGPURenderPassEncoder rp = wgpuCommandEncoderBeginRenderPass(enc, &rpd);
    wgpuRenderPassEncoderSetPipeline(rp, g_pipe);
    wgpuRenderPassEncoderSetBindGroup(rp, 0, g_bind, 0, NULL);
    wgpuRenderPassEncoderDraw(rp, 36, BOXES, 0, 0);
    wgpuRenderPassEncoderEnd(rp);
    wgpuRenderPassEncoderRelease(rp);
    WGPUCommandBuffer cb = wgpuCommandEncoderFinish(enc, NULL);
    wgpuQueueSubmit(gpu->queue, 1, &cb);
    wgpuCommandBufferRelease(cb);
    wgpuCommandEncoderRelease(enc);
    return g_playing || steering;
}

/* Twice a second: what the panel shows. */
static bool app_frame(const nk_app_gpu_t *gpu, float dpr, double t, void *user)
{
    (void)gpu; (void)user;
    g_frames++;
    if (t - g_stats_t >= 0.5)
    {
        char json[64];
        snprintf(json, sizeof json, "{\"fps\":%.0f,\"dpr\":%.2f}", (double)g_frames / (t - g_stats_t), (double)dpr);
        if (g_trace) { fprintf(stderr, "scene: %s\n", json); }
        g_frames = 0;
        g_stats_t = t;
        nk_js_emit("stats", json);
    }
    return false;
}

/***************************************************************
** MARK: PUBLIC FUNCTIONS
***************************************************************/

const nk_app_def_t *nk_app_def(void)
{
    static const nk_gpu_want_t want =
    {
        .features = k_features,
        .feature_count = 3,
        .limits = { .maxSampledTexturesPerShaderStage = 48 },
        .depth_format = WGPUTextureFormat_Depth32Float,
        .samples = 4,
        .window_swapchain = true,
    };
    static const nk_app_def_t def =
    {
        .title = "nanokit scene",
        .width = 1100,
        .height = 700,
        .scale_page = true,
        .init = app_init,
        .gpu_want = &want,
        .gpu_init = app_gpu_init,
        .frame = app_frame,
        .draw = app_draw,
        .canvas_touch = on_touch,
        .canvas_mouse = on_mouse,
        .key = on_key,
        .gamepad = on_pad,
    };
    return &def;
}
