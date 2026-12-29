/***************************************************************
**
** Nanokit Source File
**
** File         :  nk_input.c
** Module       :  host
** Author       :  SH
** Created      :  2026-12-29 (YYYY-MM-DD)
** License      :  MIT
** Description  :  Shared by the SDL hosts: sorts input between the page and the
**                 app's own content. A finger or a mouse press belongs to what it
**                 started on until it is up; the page keeps everything the app
**                 has no hook for.
**
***************************************************************/

/***************************************************************
** MARK: INCLUDES
***************************************************************/

#include <SDL3/SDL.h>
#include <nanokit.h>
#include "nk_input.h"

/***************************************************************
** MARK: CONSTANTS & MACROS
***************************************************************/

#define MAX_ID 64               /* of a canvas id */
#define WHEEL_STEP 48.0f        /* page units per notch: ~3 lines of 16 px, as browsers */

/* The numbers in nk_app.h are SDL's. */
SDL_COMPILE_TIME_ASSERT(nk_codes, NK_CODE_Z == SDL_SCANCODE_Z && NK_CODE_0 == SDL_SCANCODE_0 && NK_CODE_SPACE == SDL_SCANCODE_SPACE &&
                        NK_CODE_F1 == SDL_SCANCODE_F1 && NK_CODE_UP == SDL_SCANCODE_UP && NK_CODE_RIGHT_GUI == SDL_SCANCODE_RGUI);
SDL_COMPILE_TIME_ASSERT(nk_buttons, NK_BUTTON_LEFT == SDL_BUTTON_LEFT && NK_BUTTON_RIGHT == SDL_BUTTON_RIGHT && NK_BUTTON_X2 == SDL_BUTTON_X2);
SDL_COMPILE_TIME_ASSERT(nk_pads, (int)NK_PAD_SOUTH == (int)SDL_GAMEPAD_BUTTON_SOUTH && (int)NK_PAD_START == (int)SDL_GAMEPAD_BUTTON_START &&
                        (int)NK_PAD_RIGHT == (int)SDL_GAMEPAD_BUTTON_DPAD_RIGHT && (int)NK_PAD_RIGHT_TRIGGER == (int)SDL_GAMEPAD_AXIS_RIGHT_TRIGGER);

/***************************************************************
** MARK: TYPEDEFS
***************************************************************/

typedef struct
{
    bool used;
    Uint64 device, finger;
    float x, y;
    char canvas[MAX_ID];
} finger_t;

/***************************************************************
** MARK: STATIC VARIABLES
***************************************************************/

static const nk_app_def_t *g_app;
static SDL_Window *g_win;
static double g_clock;

static finger_t g_finger[NK_TOUCH_MAX];

static unsigned g_buttons;              /* mouse buttons the canvas has: bit SDL_BUTTON_* */
static bool g_page_press;               /* the left button went down on the page */
static char g_mouse_canvas[MAX_ID];     /* canvas of the press, or under the pointer; "" = none */
static bool g_touch_mouse;              /* made_up: that finger or pen is on a canvas */
static float g_unit = 1.0f;             /* page units per unit of the window */
static char g_drag_canvas[MAX_ID];      /* canvas_drag: where the left button went down */

static bool g_key_down[SDL_SCANCODE_COUNT];     /* the app was told */

static SDL_Gamepad *g_pad[NK_PAD_MAX];

/***************************************************************
** MARK: STATIC FUNCTION DEFS
***************************************************************/

static double event_time(Uint64 ns)
{
    return (double)(ns ? ns : SDL_GetTicksNS()) / 1e9 + g_clock;
}

static unsigned mods_now(void)
{
    SDL_Keymod m = SDL_GetModState();
    return ((m & SDL_KMOD_SHIFT) ? NK_MOD_SHIFT : 0u) | ((m & SDL_KMOD_CTRL) ? NK_MOD_CTRL : 0u) |
           ((m & SDL_KMOD_ALT) ? NK_MOD_ALT : 0u) | ((m & SDL_KMOD_GUI) ? NK_MOD_GUI : 0u);
}

static bool captured(void)
{
    return g_win && SDL_GetWindowRelativeMouseMode(g_win);
}

/* The mouse SDL makes up from a finger or a pen, for programs that know no touch. */
static bool made_up(SDL_MouseID which)
{
    return which == SDL_TOUCH_MOUSEID || which == SDL_PEN_MOUSEID;
}

/* Sends m to the app with what all mouse events have in common. */
static bool send_mouse(nk_mouse_t m, const char *canvas, Uint64 ns)
{
    m.captured = captured();
    m.canvas_id = m.captured ? "" : canvas;
    m.buttons = g_buttons;
    m.mods = mods_now();
    m.t = event_time(ns);
    if (m.scale == 0.0f) { m.scale = 1.0f; }
    return g_app->canvas_mouse(&m, g_app->user_data);
}

/* The pointer is over `canvas` (NULL: none) now: tell the canvas it was over that it left. */
static bool hover(const char *canvas, float x, float y, Uint64 ns)
{
    bool redraw = false;
    if (g_mouse_canvas[0] && (!canvas || SDL_strcmp(canvas, g_mouse_canvas)))
    {
        char old[MAX_ID];
        SDL_strlcpy(old, g_mouse_canvas, sizeof old);
        redraw = send_mouse((nk_mouse_t){ .kind = NK_MOUSE_LEFT, .x = x, .y = y }, old, ns);
    }
    SDL_strlcpy(g_mouse_canvas, canvas ? canvas : "", sizeof g_mouse_canvas);
    return redraw;
}

static bool mouse_button(const SDL_MouseButtonEvent *e, bool *redraw)
{
    unsigned bit = 1u << e->button;
    const char *c = e->down ? nk_canvas_at(e->x, e->y) : NULL;
    if (e->button == SDL_BUTTON_LEFT)
    {
        SDL_strlcpy(g_drag_canvas, c ? c : "", sizeof g_drag_canvas);
    }
    if (made_up(e->which) && g_app->canvas_touch && (c || g_touch_mouse))
    {
        g_touch_mouse = e->down;
        return true;
    }
    if (!g_app->canvas_mouse) { return false; }
    nk_mouse_t m = { .kind = e->down ? NK_MOUSE_DOWN : NK_MOUSE_UP, .button = e->button, .clicks = e->clicks, .x = e->x, .y = e->y };
    if (e->down)
    {
        if (!captured() && !g_buttons)
        {
            if (!c || g_page_press)
            {
                g_page_press |= e->button == SDL_BUTTON_LEFT;
                return false;
            }
            *redraw |= hover(c, e->x, e->y, e->timestamp);
            *redraw |= nk_blur();
        }
        g_buttons |= bit;
        *redraw |= send_mouse(m, g_mouse_canvas, e->timestamp);
        return true;
    }
    if (!(g_buttons & bit))
    {
        if (e->button == SDL_BUTTON_LEFT) { g_page_press = false; }
        return false;
    }
    g_buttons &= ~bit;
    *redraw |= send_mouse(m, g_mouse_canvas, e->timestamp);
    if (!g_buttons && !captured()) { *redraw |= hover(nk_canvas_at(e->x, e->y), e->x, e->y, e->timestamp); }
    return true;
}

static bool mouse_motion(const SDL_MouseMotionEvent *e, bool *redraw)
{
    if (made_up(e->which) && g_touch_mouse) { return true; }
    if (g_drag_canvas[0] && g_app->canvas_drag)
    {
        g_app->canvas_drag(g_drag_canvas, e->xrel, e->yrel, g_app->user_data);
    }
    if (!g_app->canvas_mouse) { return false; }
    bool own = captured() || g_buttons;
    if (!own)
    {
        const char *c = g_page_press ? NULL : nk_canvas_at(e->x, e->y);
        *redraw |= hover(c, e->x, e->y, e->timestamp);
        if (!c) { return false; }
    }
    *redraw |= send_mouse((nk_mouse_t){ .kind = NK_MOUSE_MOVED, .x = e->x, .y = e->y, .dx = e->xrel, .dy = e->yrel }, g_mouse_canvas, e->timestamp);
    return own;     /* only passing over: the page follows the pointer too (its hover styles) */
}

static bool mouse_wheel(const SDL_MouseWheelEvent *e, bool *redraw)
{
    const char *c = captured() || g_buttons ? g_mouse_canvas : nk_canvas_at(e->mouse_x, e->mouse_y);
    if (!g_app->canvas_mouse || !c) { return false; }
    float sgn = e->direction == SDL_MOUSEWHEEL_FLIPPED ? -1.0f : 1.0f;     /* as nk_wheel's caller */
    *redraw |= send_mouse((nk_mouse_t){ .kind = NK_MOUSE_WHEEL, .x = e->mouse_x, .y = e->mouse_y, .dx = sgn * e->x * WHEEL_STEP, .dy = -sgn * e->y * WHEEL_STEP }, c, e->timestamp);
    return true;
}

static bool mouse_pinch(const SDL_PinchFingerEvent *e, bool *redraw)
{
    /* On iOS the same gesture on the screen: those fingers were sent as touches. */
    for (int i = 0; i < NK_TOUCH_MAX; i++)
    {
        if (g_finger[i].used) { return true; }
    }
    float x, y;
    SDL_GetMouseState(&x, &y);
    x *= g_unit;
    y *= g_unit;
    const char *c = captured() ? "" : nk_canvas_at(x, y);
    if (!g_app->canvas_mouse || !c) { return false; }
    *redraw |= send_mouse((nk_mouse_t){ .kind = NK_MOUSE_PINCH, .x = x, .y = y, .scale = e->scale }, c, e->timestamp);
    return true;
}

static void key(const SDL_KeyboardEvent *e, bool *redraw)
{
    if (!g_app->key || e->scancode <= SDL_SCANCODE_UNKNOWN || e->scancode >= SDL_SCANCODE_COUNT) { return; }
    nk_focus_info_t fi;
    /* Typing is the page's; but a key the app saw go down also comes up there. */
    if (e->down ? nk_focus_info(&fi) : !g_key_down[e->scancode]) { return; }
    g_key_down[e->scancode] = e->down;
    nk_key_event_t k = { .code = (int)e->scancode, .down = e->down, .repeat = e->repeat, .mods = mods_now(), .t = event_time(e->timestamp) };
    *redraw |= g_app->key(&k, g_app->user_data);
}

static int pad_slot(SDL_JoystickID which)
{
    for (int i = 0; i < NK_PAD_MAX; i++)
    {
        if (g_pad[i] && SDL_GetGamepadID(g_pad[i]) == which) { return i; }
    }
    return -1;
}

static bool pad_event(const SDL_Event *e, bool *redraw)
{
    nk_pad_event_t p = { .t = event_time(e->common.timestamp) };
    if (e->type == SDL_EVENT_GAMEPAD_ADDED)
    {
        if (pad_slot(e->gdevice.which) >= 0) { return true; }
        while (p.id < NK_PAD_MAX && g_pad[p.id]) { p.id++; }
        SDL_Gamepad *pad = p.id < NK_PAD_MAX ? SDL_OpenGamepad(e->gdevice.which) : NULL;
        if (!pad) { return true; }
        g_pad[p.id] = pad;
        p.kind = NK_PAD_CONNECTED;
        p.name = SDL_GetGamepadName(pad);
        if (!p.name) { p.name = ""; }
        *redraw |= g_app->gamepad(&p, g_app->user_data);
        return true;
    }
    SDL_JoystickID which = e->type == SDL_EVENT_GAMEPAD_REMOVED ? e->gdevice.which :
                           (e->type == SDL_EVENT_GAMEPAD_AXIS_MOTION ? e->gaxis.which : e->gbutton.which);
    p.id = pad_slot(which);
    if (p.id < 0) { return true; }
    if (e->type == SDL_EVENT_GAMEPAD_REMOVED)
    {
        SDL_CloseGamepad(g_pad[p.id]);
        g_pad[p.id] = NULL;
        p.kind = NK_PAD_DISCONNECTED;
    }
    else if (e->type == SDL_EVENT_GAMEPAD_AXIS_MOTION)
    {
        p.kind = NK_PAD_AXIS;
        p.axis = e->gaxis.axis;
        p.value = SDL_max((float)e->gaxis.value / 32767.0f, -1.0f);
    }
    else
    {
        p.kind = NK_PAD_BUTTON;
        p.button = e->gbutton.button;
        p.value = e->gbutton.down ? 1.0f : 0.0f;
    }
    *redraw |= g_app->gamepad(&p, g_app->user_data);
    return true;
}

/***************************************************************
** MARK: PUBLIC FUNCTIONS
***************************************************************/

void nk_input_init(const nk_app_def_t *app, SDL_Window *win, double clock)
{
    g_app = app;
    g_win = win;
    g_clock = clock;
}

void nk_input_set_clock(double clock)
{
    g_clock = clock;
}

void nk_input_to_page(SDL_Event *e, float unit)
{
    g_unit = unit;
    if (unit == 1.0f) { return; }
    if (e->type == SDL_EVENT_MOUSE_MOTION)
    {
        e->motion.x *= unit;
        e->motion.y *= unit;
        if (captured()) { return; }     /* what the mouse counted, no distance on the screen */
        e->motion.xrel *= unit;
        e->motion.yrel *= unit;
    }
    else if (e->type == SDL_EVENT_MOUSE_BUTTON_DOWN || e->type == SDL_EVENT_MOUSE_BUTTON_UP)
    {
        e->button.x *= unit;
        e->button.y *= unit;
    }
    else if (e->type == SDL_EVENT_MOUSE_WHEEL)
    {
        e->wheel.mouse_x *= unit;
        e->wheel.mouse_y *= unit;
    }
}

void nk_input_start_gamepads(void)
{
    if (g_app->gamepad && !SDL_InitSubSystem(SDL_INIT_GAMEPAD))
    {
        SDL_Log("nanokit: no game controllers (%s); needs -DNANOKIT_GAMEPAD=ON", SDL_GetError());
    }
}

bool nk_input_takes_touch(float x, float y)
{
    return g_app && g_app->canvas_touch && nk_canvas_at(x, y);
}

bool nk_input_finger(Uint32 type, Uint64 device, Uint64 finger, float x, float y, float pressure, double t, bool *redraw)
{
    int i = 0;
    if (type == SDL_EVENT_FINGER_DOWN)
    {
        const char *c = g_app->canvas_touch ? nk_canvas_at(x, y) : NULL;
        if (!c) { return false; }
        while (i < NK_TOUCH_MAX && g_finger[i].used) { i++; }
        if (i == NK_TOUCH_MAX) { return true; }
        g_finger[i] = (finger_t){ .used = true, .device = device, .finger = finger, .x = x, .y = y };
        SDL_strlcpy(g_finger[i].canvas, c, MAX_ID);
        *redraw |= nk_blur();
    }
    else
    {
        while (i < NK_TOUCH_MAX && !(g_finger[i].used && g_finger[i].device == device && g_finger[i].finger == finger)) { i++; }
        if (i == NK_TOUCH_MAX) { return false; }
    }
    finger_t *f = &g_finger[i];
    nk_touch_t touch =
    {
        .canvas_id = f->canvas,
        .id = i,
        .phase = type == SDL_EVENT_FINGER_DOWN ? NK_TOUCH_BEGAN : (type == SDL_EVENT_FINGER_MOTION ? NK_TOUCH_MOVED :
                 (type == SDL_EVENT_FINGER_UP ? NK_TOUCH_ENDED : NK_TOUCH_CANCELLED)),
        .x = x, .y = y, .dx = x - f->x, .dy = y - f->y,
        .pressure = pressure,
        .t = t,
    };
    f->x = x;
    f->y = y;
    f->used = touch.phase == NK_TOUCH_BEGAN || touch.phase == NK_TOUCH_MOVED;
    *redraw |= g_app->canvas_touch(&touch, g_app->user_data);
    return true;
}

bool nk_input_event(const SDL_Event *e, bool *redraw)
{
    switch (e->type)
    {
    case SDL_EVENT_FINGER_DOWN:
    case SDL_EVENT_FINGER_MOTION:
    case SDL_EVENT_FINGER_UP:
    case SDL_EVENT_FINGER_CANCELED:
    {
        /* Fingers on a trackpad are no positions in the window (and have none) */
        int w, h;
        if (!e->tfinger.windowID || !g_win || !SDL_GetWindowSize(g_win, &w, &h)) { return false; }
        return nk_input_finger(e->type, e->tfinger.touchID, e->tfinger.fingerID, e->tfinger.x * (float)w * g_unit, e->tfinger.y * (float)h * g_unit,
                               e->tfinger.pressure, event_time(e->tfinger.timestamp), redraw);
    }
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP:
        return mouse_button(&e->button, redraw);
    case SDL_EVENT_MOUSE_MOTION:
        return mouse_motion(&e->motion, redraw);
    case SDL_EVENT_MOUSE_WHEEL:
        return mouse_wheel(&e->wheel, redraw);
    case SDL_EVENT_PINCH_UPDATE:
        return mouse_pinch(&e->pinch, redraw);
    case SDL_EVENT_WINDOW_MOUSE_LEAVE:
        if (g_app->canvas_mouse && !g_buttons && !captured()) { *redraw |= hover(NULL, 0.0f, 0.0f, e->window.timestamp); }
        return false;
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP:
        key(&e->key, redraw);
        return false;
    case SDL_EVENT_GAMEPAD_ADDED:
    case SDL_EVENT_GAMEPAD_REMOVED:
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
    case SDL_EVENT_GAMEPAD_BUTTON_UP:
    case SDL_EVENT_GAMEPAD_AXIS_MOTION:
        return pad_event(e, redraw);
    default:
        return false;
    }
}

bool nk_app_capture_mouse(bool on)
{
    return g_win && SDL_SetWindowRelativeMouseMode(g_win, on);
}

bool nk_app_pad_rumble(int id, float low, float high, int ms)
{
    if (id < 0 || id >= NK_PAD_MAX || !g_pad[id]) { return false; }
    return SDL_RumbleGamepad(g_pad[id], (Uint16)(SDL_clamp(low, 0.0f, 1.0f) * 65535.0f), (Uint16)(SDL_clamp(high, 0.0f, 1.0f) * 65535.0f), (Uint32)SDL_max(ms, 0));
}
