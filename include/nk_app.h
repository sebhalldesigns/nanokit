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
typedef void *WGPUAdapter;
typedef void *WGPUDevice;
typedef void *WGPUQueue;
typedef int WGPUTextureFormat;
#endif

/* What the desktop host hands to the GPU hooks. */
typedef struct nk_app_gpu_t
{
    WGPUDevice device;
    WGPUQueue queue;
    NVGcontext *vg;
    WGPUAdapter adapter;
    WGPUTextureFormat format;   /* of the window (never sRGB: colours are written as CSS has them) */
} nk_app_gpu_t;

typedef struct nk_gpu_want_t nk_gpu_want_t;
typedef struct nk_app_target_t nk_app_target_t;
#ifndef __EMSCRIPTEN__
/* What an app wants of the GPU beyond the WebGPU defaults. Nothing here is a requirement: see what came of it in
   gpu_init, with wgpuDeviceHasFeature and wgpuDeviceGetLimits. */
struct nk_gpu_want_t
{
    const WGPUFeatureName *features;    /* those the GPU has are turned on (wgpu.h's native ones too) */
    int feature_count;
    /* 0 = leave at the default; otherwise raised to this, or as far as the GPU goes (min...Alignment: lowered).
       nextInChain may be a WGPUNativeLimits, treated the same. */
    WGPULimits limits;
    /* For the draw hook, kept at the window's size: */
    WGPUTextureFormat depth_format;     /* a depth buffer; 0 = none */
    int samples;                        /* 4 = multisampled; 0 or 1 = not */

    /* Windows: present through the window's own swapchain instead of a DirectComposition one. For games: full screen
       it can go to the display without the compositor (less delay, variable refresh rate). The price: while the window
       is being resized its contents stretch for a moment. */
    bool window_swapchain;
};

/* Where the draw hook draws: the window itself. */
struct nk_app_target_t
{
    WGPUTextureView color;      /* attach this: the window, or with samples > 1 the multisampled buffer */
    WGPUTextureView resolve;    /* samples > 1: the window (resolveTarget of the last pass on color); else NULL */
    WGPUTextureView depth;      /* depth_format's buffer, or NULL */
    int width, height;          /* device pixels */
    float dpr;                  /* device pixels per page unit */
    double t;                   /* seconds, as the frame hook's */
};
#endif

/* ---- Input for apps that draw their own content. Positions and distances are in page units, as nk_canvas_rect;
   t is in seconds on the clock of the frame hook. Pointers are valid during the call only. ---- */

/* One finger on a <canvas>. Fingers are independent: each touch belongs to what it started on (the canvas, or the
   HTML element over it) until it ends, so some can work the page while others work the canvas. */
#define NK_TOUCH_MAX 16
typedef enum { NK_TOUCH_BEGAN, NK_TOUCH_MOVED, NK_TOUCH_ENDED, NK_TOUCH_CANCELLED } nk_touch_phase_t;
typedef struct nk_touch_t
{
    const char *canvas_id;      /* the canvas the finger came down on */
    int id;                     /* 0..NK_TOUCH_MAX-1 until ENDED or CANCELLED; then free for another finger */
    nk_touch_phase_t phase;     /* CANCELLED: the system took the touch away (undo rather than act) */
    float x, y;                 /* may leave the canvas after BEGAN */
    float dx, dy;               /* since this finger's last event */
    float pressure;             /* 1 = an ordinary touch, where the device measures it */
    double t;
} nk_touch_t;

/* Mouse or trackpad over a <canvas>. A press belongs to the canvas until its last button is up, wherever the
   pointer goes. */
typedef enum
{
    NK_MOUSE_MOVED, NK_MOUSE_DOWN, NK_MOUSE_UP,
    NK_MOUSE_WHEEL,             /* dx, dy: scroll distance, positive = right / down, as nk_wheel */
    NK_MOUSE_PINCH,             /* trackpad pinch: scale since the last event, above 1 = fingers apart */
    NK_MOUSE_LEFT               /* the pointer is no longer over the canvas */
} nk_mouse_kind_t;
enum { NK_BUTTON_NONE, NK_BUTTON_LEFT, NK_BUTTON_MIDDLE, NK_BUTTON_RIGHT, NK_BUTTON_X1, NK_BUTTON_X2 };
typedef struct nk_mouse_t
{
    const char *canvas_id;      /* "" while captured */
    nk_mouse_kind_t kind;
    int button;                 /* DOWN, UP: NK_BUTTON_* */
    int clicks;                 /* DOWN: 1 = single, 2 = double click... */
    unsigned buttons;           /* held now: bit NK_BUTTON_* */
    float x, y;                 /* stands still while captured */
    float dx, dy;
    float scale;
    bool captured;              /* nk_app_capture_mouse: only dx, dy mean something */
    unsigned mods;              /* NK_MOD_* */
    double t;
} nk_mouse_t;

/* A physical key, whatever the keyboard layout prints on it: `code` is its USB HID usage (keyboard page), which is
   also SDL's SDL_Scancode. The common ones, named after a US keyboard: */
enum
{
    NK_CODE_A = 4, NK_CODE_B, NK_CODE_C, NK_CODE_D, NK_CODE_E, NK_CODE_F, NK_CODE_G, NK_CODE_H, NK_CODE_I,
    NK_CODE_J, NK_CODE_K, NK_CODE_L, NK_CODE_M, NK_CODE_N, NK_CODE_O, NK_CODE_P, NK_CODE_Q, NK_CODE_R,
    NK_CODE_S, NK_CODE_T, NK_CODE_U, NK_CODE_V, NK_CODE_W, NK_CODE_X, NK_CODE_Y, NK_CODE_Z,
    NK_CODE_1 = 30, NK_CODE_2, NK_CODE_3, NK_CODE_4, NK_CODE_5, NK_CODE_6, NK_CODE_7, NK_CODE_8, NK_CODE_9, NK_CODE_0,
    NK_CODE_ENTER = 40, NK_CODE_ESCAPE, NK_CODE_BACKSPACE, NK_CODE_TAB, NK_CODE_SPACE,
    NK_CODE_F1 = 58,            /* ... F12 = 69 */
    NK_CODE_RIGHT = 79, NK_CODE_LEFT, NK_CODE_DOWN, NK_CODE_UP,
    NK_CODE_LEFT_CTRL = 224, NK_CODE_LEFT_SHIFT, NK_CODE_LEFT_ALT, NK_CODE_LEFT_GUI,
    NK_CODE_RIGHT_CTRL, NK_CODE_RIGHT_SHIFT, NK_CODE_RIGHT_ALT, NK_CODE_RIGHT_GUI
};
typedef struct nk_key_event_t
{
    int code;
    bool down;
    bool repeat;                /* the key is being held (down only) */
    unsigned mods;              /* NK_MOD_* */
    double t;
} nk_key_event_t;

/* Game controllers. Buttons are named by position, not by what is printed on them. */
#define NK_PAD_MAX 8
typedef enum
{
    NK_PAD_SOUTH, NK_PAD_EAST, NK_PAD_WEST, NK_PAD_NORTH, NK_PAD_BACK, NK_PAD_GUIDE, NK_PAD_START,
    NK_PAD_LEFT_STICK, NK_PAD_RIGHT_STICK, NK_PAD_LEFT_SHOULDER, NK_PAD_RIGHT_SHOULDER,
    NK_PAD_UP, NK_PAD_DOWN, NK_PAD_LEFT, NK_PAD_RIGHT   /* higher numbers: extra buttons, as SDL_GamepadButton */
} nk_pad_button_t;
typedef enum
{
    NK_PAD_LEFT_X, NK_PAD_LEFT_Y, NK_PAD_RIGHT_X, NK_PAD_RIGHT_Y,   /* -1..1, positive = right / down; no dead zone applied */
    NK_PAD_LEFT_TRIGGER, NK_PAD_RIGHT_TRIGGER                       /* 0..1 */
} nk_pad_axis_t;
typedef enum { NK_PAD_CONNECTED, NK_PAD_DISCONNECTED, NK_PAD_BUTTON, NK_PAD_AXIS } nk_pad_kind_t;
typedef struct nk_pad_event_t
{
    int id;                     /* 0..NK_PAD_MAX-1 while connected */
    nk_pad_kind_t kind;
    int button;                 /* BUTTON: nk_pad_button_t */
    int axis;                   /* AXIS: nk_pad_axis_t */
    float value;                /* BUTTON: 1 down, 0 up */
    const char *name;           /* CONNECTED: the controller's name */
    double t;
} nk_pad_event_t;

/* How frames get to the screen (nk_app_set_present). */
typedef enum
{
    NK_PRESENT_VSYNC,           /* each frame waits for the display: no tearing, its refresh rate at most. The default */
    NK_PRESENT_LATEST,          /* never waits, and the display shows the newest frame: no tearing, less delay, frames
                                   nobody sees. Windows */
    NK_PRESENT_NOW              /* never waits, shown at once: tears, except on a variable refresh rate display (G-Sync,
                                   FreeSync) kept a little under its fastest rate with max_fps. Windows (where the
                                   system allows tearing) and macOS */
} nk_present_mode_t;
typedef struct nk_present_t
{
    nk_present_mode_t mode;
    int queue;                  /* frames that may wait to be shown, 1..3: 1 = least delay, 2 = CPU and GPU can work at
                                   the same time (a higher rate when both are busy); 0 = the platform's default */
    float max_fps;              /* a limit for an app that animates, in any mode; 0 = none */
} nk_present_t;

/* Every hook is optional (NULL = none). */
typedef struct nk_app_def_t
{
    const char *title;
    int width, height;                      /* initial window size (0 = 900x600) */
    /* Windows: a page unit is a pixel times the scaling of the monitor the window is on (150 %: 1.5 device pixels), as in
       browsers and always on macOS and iOS. Off, a page unit is a device pixel whatever the scaling. */
    bool scale_page;
    void *user_data;

    /* Register JS commands (nk_js_register) and start the app's core. Desktop and web. */
    void (*init)(void *user_data);

    /* Desktop and iOS: device features and limits, depth buffer and multisampling (NULL = the defaults). */
    const nk_gpu_want_t *gpu_want;

    /* Desktop: once the GPU is up, before the page loads. */
    void (*gpu_init)(const nk_app_gpu_t *gpu, void *user_data);

    /* Desktop: each frame after layout, before paint. Render <canvas> content here
       (nk_canvas_rect / nk_canvas_set_image). dpr = device pixels per page unit, t = seconds.
       Return true to keep animating (the host then renders continuously). */
    bool (*frame)(const nk_app_gpu_t *gpu, float dpr, double t, void *user_data);

    /* Desktop and iOS: each frame, draw straight into the window, under the page. Submit any passes of your own; the
       last ones must leave the whole window (target->resolve, else target->color) drawn, as nothing clears it. nanokit
       then draws the page over it, transparent wherever html, body and the elements have no background. No texture in
       between, no copy. Return true to keep animating: one frame per display refresh, whatever its rate, unless
       nk_app_set_present says otherwise; false draws the next one when something changes or on nk_app_redraw. Not
       called while the window is minimised or covered. */
    bool (*draw)(const nk_app_gpu_t *gpu, const nk_app_target_t *target, void *user_data);

    /* Desktop: a left-button drag that started inside a <canvas>; dx, dy in page units. */
    void (*canvas_drag)(const char *canvas_id, float dx, float dy, void *user_data);

    /* Desktop and iOS: input for the app's own content (types above). Return true to have a frame drawn; an app that
       animates can return false. What the page can use (an element over the canvas, a focused text field) never
       arrives here, and what these take never reaches the page: a press on the canvas only blurs a focused field.
       canvas_mouse on iOS needs UIApplicationSupportsIndirectInputEvents in the Info.plist (docs/app-guide.md).
       key: all keys, except while a text field has the focus; the page's keydown listeners still run.
       gamepad: needs the CMake option NANOKIT_GAMEPAD. */
    bool (*canvas_touch)(const nk_touch_t *touch, void *user_data);
    bool (*canvas_mouse)(const nk_mouse_t *mouse, void *user_data);
    bool (*key)(const nk_key_event_t *key, void *user_data);
    bool (*gamepad)(const nk_pad_event_t *pad, void *user_data);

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

/* UI thread: draw a frame soon, though nothing in the page changed (on-demand rendering). Desktop and iOS hosts. */
void nk_app_redraw(void);

/* Capture the mouse for the app's content (mouse look): the pointer is hidden and stands still, and every movement and
   button goes to canvas_mouse. Off again with false, e.g. on Escape; the system suspends it while the window isn't
   active. False if it could not be done. */
bool nk_app_capture_mouse(bool on);

/* UI thread, from gpu_init on, at any time (a vsync setting, a frame limit). False if the display can't do the mode: it
   is vsync then. iOS: always vsync; the mode and max_fps count. */
bool nk_app_set_present(const nk_present_t *present);
bool nk_app_can_present(nk_present_mode_t mode);

/* Refresh rate in Hz of the display the window is on; 0 if unknown. */
float nk_app_refresh_rate(void);

/* Borderless full screen on the window's display, and back to the window as it was, once the current event or frame is
   done with. The page can do the same with data-action="window-fullscreen", and gets the event "fullscreen" (true or
   false) after every change. iOS apps always fill the screen. */
void nk_app_set_fullscreen(bool on);
bool nk_app_is_fullscreen(void);

/* Rumble a controller for ms milliseconds, strengths 0..1. False if it can't. */
bool nk_app_pad_rumble(int id, float low, float high, int ms);

/* Defined by the app, exactly once. Must return the same pointer every time. */
const nk_app_def_t *nk_app_def(void);

#ifdef __cplusplus
}
#endif

#endif /* NK_APP_H */
