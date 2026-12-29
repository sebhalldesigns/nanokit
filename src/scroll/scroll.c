/***************************************************************
**
** Nanokit Source File
**
** File         :  scroll.c
** Module       :  scroll
** Author       :  SH
** Created      :  2026-12-09 (YYYY-MM-DD)
** License      :  MIT
** Description  :  Per-element scroll state, 1:1 drag and momentum
**
** Momentum follows the usual scroll-view model: the release velocity is
** estimated over the last ~80 ms of pointer samples, then decays as
** v0 * 0.998^ms from the absolute time given to scroll_tick, so it is
** frame-rate independent. No rubber banding: offsets clamp at the edges.
***************************************************************/

/***************************************************************
** MARK: INCLUDES
***************************************************************/

#include <scroll/scroll.h>

#include <math.h>
#include <string.h>
#include <time.h>

/***************************************************************
** MARK: CONSTANTS & MACROS
***************************************************************/

#define SCROLL_SAMPLES      8
#define SCROLL_VEL_WINDOW   80.0     /* ms of samples used for the release velocity */
#define SCROLL_DECAY        0.998    /* per ms */
#define SCROLL_MIN_VEL      0.02     /* px/ms: momentum stops below this */
#define SCROLL_SHOW_MS      700.0    /* indicator fully visible after the last move */
#define SCROLL_FADE_MS      300.0

/***************************************************************
** MARK: TYPEDEFS
***************************************************************/

typedef struct
{
    float x, y;
    double t;
} sample_t;

/***************************************************************
** MARK: STATIC VARIABLES
***************************************************************/

static scroll_t g_s[NK_DOM_MAX_NODES];

static nk_node_t g_drag = NK_NODE_NONE;     /* container being dragged */
static float g_drag_px, g_drag_py, g_drag_ox, g_drag_oy;
static sample_t g_samp[SCROLL_SAMPLES];
static int g_nsamp;

static nk_node_t g_mom = NK_NODE_NONE;      /* container in momentum */
static double g_mom_vx, g_mom_vy;           /* px/ms, in content offset direction */
static double g_mom_t0 = -1.0, g_mom_last;  /* ms (nk_tick clock) */
static float g_mom_x0, g_mom_y0;

static nk_node_t g_held = NK_NODE_NONE;     /* driven by a native scroll view, which may be past the edges */

static nk_node_t g_ind = NK_NODE_NONE;      /* container whose indicator shows */
static double g_ind_ms;

/***************************************************************
** MARK: STATIC FUNCTION DEFS
***************************************************************/

static float clampf(float v, float lo, float hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

static void touch_indicator(nk_node_t n)
{
    g_ind = n;
    g_ind_ms = scroll_now_ms();
}

/* Distance covered by momentum after `ms`: integral of v0 * d^t = v0 * (d^t - 1) / ln d. */
static double travel(double v0, double ms)
{
    return v0 * (pow(SCROLL_DECAY, ms) - 1.0) / log(SCROLL_DECAY);
}

/***************************************************************
** MARK: PUBLIC FUNCTIONS
***************************************************************/

void scroll_reset_all(void)
{
    memset(g_s, 0, sizeof g_s);
    g_drag = g_mom = g_ind = g_held = NK_NODE_NONE;
}

void scroll_reset(nk_node_t n)
{
    if (n < NK_DOM_MAX_NODES)
    {
        memset(&g_s[n], 0, sizeof g_s[n]);
    }
}

scroll_t *scroll_of(nk_node_t n)
{
    return n < NK_DOM_MAX_NODES ? &g_s[n] : NULL;
}

void scroll_begin_pass(void)
{
    for (uint32_t i = 0; i < NK_DOM_MAX_NODES; i++)
    {
        g_s[i].on = false;
    }
}

void scroll_set_extent(nk_node_t n, bool ax, bool ay, float vw, float vh, float cw, float ch)
{
    scroll_t *s = scroll_of(n);
    if (!s)
    {
        return;
    }
    s->on = true;
    s->ax = ax;
    s->ay = ay;
    s->vw = vw;
    s->vh = vh;
    s->cw = cw;
    s->ch = ch;
    if (n == g_held)
    {
        return;     /* a relayout in mid-bounce must not snap the content back */
    }
    s->x = clampf(s->x, 0.0f, scroll_max_x(s));
    s->y = clampf(s->y, 0.0f, scroll_max_y(s));
}

void scroll_end_pass(void)
{
    for (uint32_t i = 0; i < NK_DOM_MAX_NODES; i++)
    {
        if (!g_s[i].on)
        {
            g_s[i].x = g_s[i].y = 0.0f;
            g_s[i].vw = g_s[i].vh = g_s[i].cw = g_s[i].ch = 0.0f;
        }
    }
    if (g_drag != NK_NODE_NONE && !g_s[g_drag].on) { g_drag = NK_NODE_NONE; }
    if (g_mom != NK_NODE_NONE && !g_s[g_mom].on) { g_mom = NK_NODE_NONE; }
}

void scroll_hold(nk_node_t n)
{
    nk_node_t was = g_held;
    g_held = n;
    scroll_t *s = was != n ? scroll_of(was) : NULL;
    if (s && s->on)
    {
        s->x = clampf(s->x, 0.0f, scroll_max_x(s));
        s->y = clampf(s->y, 0.0f, scroll_max_y(s));
    }
}

float scroll_max_x(const scroll_t *s)
{
    return s->on ? fmaxf(0.0f, s->cw - s->vw) : 0.0f;
}

float scroll_max_y(const scroll_t *s)
{
    return s->on ? fmaxf(0.0f, s->ch - s->vh) : 0.0f;
}

bool scroll_set(nk_node_t n, float x, float y)
{
    scroll_t *s = scroll_of(n);
    if (!s || !s->on)
    {
        return false;
    }
    x = clampf(x, 0.0f, scroll_max_x(s));
    y = clampf(y, 0.0f, scroll_max_y(s));
    if (x == s->x && y == s->y)
    {
        return false;
    }
    s->x = x;
    s->y = y;
    touch_indicator(n);
    return true;
}

bool scroll_set_raw(nk_node_t n, float x, float y)
{
    scroll_t *s = scroll_of(n);
    if (!s || !s->on || (x == s->x && y == s->y))
    {
        return false;
    }
    s->x = x;
    s->y = y;
    touch_indicator(n);
    return true;
}

double scroll_now_ms(void)
{
    struct timespec ts;
    timespec_get(&ts, TIME_UTC);
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1e6;
}

void scroll_drag_begin(nk_node_t n, float px, float py)
{
    scroll_t *s = scroll_of(n);
    if (!s || !s->on)
    {
        return;
    }
    g_mom = NK_NODE_NONE;
    g_drag = n;
    g_drag_px = px;
    g_drag_py = py;
    g_drag_ox = s->x;
    g_drag_oy = s->y;
    g_nsamp = 0;
    scroll_drag_move(px, py);
}

bool scroll_drag_move(float px, float py)
{
    if (g_drag == NK_NODE_NONE)
    {
        return false;
    }
    if (g_nsamp == SCROLL_SAMPLES)
    {
        memmove(g_samp, g_samp + 1, sizeof(sample_t) * (SCROLL_SAMPLES - 1));
        g_nsamp--;
    }
    g_samp[g_nsamp++] = (sample_t){ px, py, scroll_now_ms() };
    const scroll_t *s = &g_s[g_drag];
    float x = s->ax ? g_drag_ox - (px - g_drag_px) : s->x;
    float y = s->ay ? g_drag_oy - (py - g_drag_py) : s->y;
    return scroll_set(g_drag, x, y);
}

void scroll_drag_end(void)
{
    if (g_drag == NK_NODE_NONE)
    {
        return;
    }
    nk_node_t n = g_drag;
    g_drag = NK_NODE_NONE;
    if (g_nsamp < 2)
    {
        return;
    }
    /* Oldest sample still inside the window vs the newest. A pause before release
       leaves only the last sample in the window: no fling. */
    const sample_t *last = &g_samp[g_nsamp - 1];
    double now = scroll_now_ms();
    const sample_t *first = last;
    for (int i = g_nsamp - 1; i >= 0 && now - g_samp[i].t <= SCROLL_VEL_WINDOW; i--)
    {
        first = &g_samp[i];
    }
    double dt = last->t - first->t;
    if (dt < 1.0 || now - last->t > SCROLL_VEL_WINDOW)
    {
        return;
    }
    g_mom_vx = g_s[n].ax ? -(last->x - first->x) / dt : 0.0;
    g_mom_vy = g_s[n].ay ? -(last->y - first->y) / dt : 0.0;
    if (hypot(g_mom_vx, g_mom_vy) < SCROLL_MIN_VEL)
    {
        return;
    }
    g_mom = n;
    g_mom_t0 = -1.0;    /* starts at the next tick */
    g_mom_x0 = g_s[n].x;
    g_mom_y0 = g_s[n].y;
}

bool scroll_dragging(void)
{
    return g_drag != NK_NODE_NONE;
}

void scroll_stop(void)
{
    g_drag = g_mom = NK_NODE_NONE;
}

bool scroll_tick(double t)
{
    double ms = t * 1000.0;
    bool anim = false;
    if (g_mom != NK_NODE_NONE)
    {
        if (g_mom_t0 < 0.0)
        {
            g_mom_t0 = ms;
        }
        g_mom_last = ms - g_mom_t0;
        double v = hypot(g_mom_vx, g_mom_vy) * pow(SCROLL_DECAY, g_mom_last);
        float x = g_mom_x0 + (float)travel(g_mom_vx, g_mom_last);
        float y = g_mom_y0 + (float)travel(g_mom_vy, g_mom_last);
        scroll_set(g_mom, x, y);
        const scroll_t *s = &g_s[g_mom];
        bool stuck = (s->x != x || g_mom_vx == 0.0) && (s->y != y || g_mom_vy == 0.0);   /* hit the edges */
        if (v < SCROLL_MIN_VEL || stuck)
        {
            g_mom = NK_NODE_NONE;
        }
        else
        {
            anim = true;
        }
    }
    if (g_ind != NK_NODE_NONE)
    {
        if (scroll_indicator_alpha(g_ind) > 0.0f)
        {
            anim = true;
        }
        else
        {
            g_ind = NK_NODE_NONE;
        }
    }
    return anim;
}

float scroll_indicator_alpha(nk_node_t n)
{
    if (n != g_ind || n == NK_NODE_NONE)
    {
        return 0.0f;
    }
    if (g_drag == n || g_mom == n)
    {
        return 1.0f;
    }
    double age = scroll_now_ms() - g_ind_ms;
    if (age < SCROLL_SHOW_MS)
    {
        return 1.0f;
    }
    return (float)fmax(0.0, 1.0 - (age - SCROLL_SHOW_MS) / SCROLL_FADE_MS);
}
