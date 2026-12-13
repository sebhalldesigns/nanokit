/***************************************************************
**
** Nanokit Source File
**
** File         :  nk_host_win.c
** Module       :  host
** Author       :  SH
** Created      :  2026-12-09 (YYYY-MM-DD)
** License      :  MIT
** Description  :  Generic Windows desktop host (provides main) for apps built with
**                 nanokit_add_app: SDL3 window with page-drawn titlebar, WebGPU, live
**                 resize, plus headless rendering.
**                 nanokit_host [--page name.html] [--selftest out.bmp]
**                 nanokit_host --shot out.bmp [--size WxH] [--page name.html] [--click X,Y] [--drag X0,Y0,X1,Y1]...
**
***************************************************************/

/***************************************************************
** MARK: INCLUDES
***************************************************************/

#include <SDL3/SDL.h>
#include <nanokit.h>
#include <trace.h>
#include <render/gpu.h>
#include <render/nvg_wgpu.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>
#include <psapi.h>
#include <dwmapi.h>
#pragma comment(lib, "dwmapi.lib")

/***************************************************************
** MARK: CONSTANTS & MACROS
***************************************************************/

#define HOST_DEFAULT_W 900
#define HOST_DEFAULT_H 600
#define HOST_MAX_CLICKS 16

/* Generated per app by nanokit_add_app (nk_embed_resources + an entry-page stub). */
extern const nk_resource_t app_res[];
extern const size_t app_res_count;
extern const char *const nk_app_entry;

/***************************************************************
** MARK: TYPEDEFS
***************************************************************/

typedef struct host_s
{
    SDL_Window *win;
    nk_gpu_t *gpu;
    NVGcontext *vg;
    int frames;
    int mismatches; /* frames whose texture size != window pixel size */
    const nk_app_def_t *app;
    nk_app_gpu_t ag;
    bool animating; /* the app's frame hook asked for continuous rendering */
} host_t;

/***************************************************************
** MARK: STATIC VARIABLES
***************************************************************/


/***************************************************************
** MARK: STATIC FUNCTION DEFS
***************************************************************/

/* Per-stage frame timing (ms accumulated), printed by --selftest. */
static double g_t[5];
static double now_ms(void) { LARGE_INTEGER f, c; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&c); return c.QuadPart * 1000.0 / f.QuadPart; }

static int frame(host_t *h, const char *shot)
{
    double t0 = now_ms(), t1, t2, t3, t4;
    static const float clear[4] = { 0.1f, 0.11f, 0.13f, 1 };
    WGPUTextureView v = nk_gpu_begin_frame(h->gpu);
    if (!v) { return 0; }
    t1 = now_ms();
    int pw, ph;
    SDL_GetWindowSizeInPixels(h->win, &pw, &ph);
    if ((int)wgpuTextureGetWidth(h->gpu->frame_tex) != pw || (int)wgpuTextureGetHeight(h->gpu->frame_tex) != ph) { h->mismatches++; }
    float dpr = SDL_GetWindowPixelDensity(h->win);
    nvg_wgpu_set_target(h->vg, v, h->gpu->width, h->gpu->height, clear);
    nvgBeginFrame(h->vg, h->gpu->width / dpr, h->gpu->height / dpr, dpr);
    nk_layout(h->gpu->width / dpr, h->gpu->height / dpr);
    h->animating = h->app->frame && h->app->frame(&h->ag, dpr, (double)SDL_GetTicks() / 1000.0, h->app->user_data);
    t2 = now_ms();
    nk_paint();
    t3 = now_ms();
    nvgEndFrame(h->vg);
    t4 = now_ms();
    if (shot) { nk_gpu_save_frame_bmp(h->gpu, shot); }
    nk_gpu_end_frame(h->gpu);
    g_t[0] += t1 - t0; g_t[1] += t2 - t1; g_t[2] += t3 - t2; g_t[3] += t4 - t3; g_t[4] += now_ms() - t4;
    h->frames++;
    return 1;
}

/* Called synchronously whenever SDL generates an event, including from inside the
   OS modal size/move loop where the normal event loop is blocked. */
static bool on_event(void *user, SDL_Event *e)
{
    host_t *h = user;
    /* One render per real size change; nk_gpu_begin_frame re-syncs the surface to the window. */
    if (e->type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED)
    {
        if (e->window.data1 != h->gpu->width || e->window.data2 != h->gpu->height)
        {
            frame(h, NULL);
        }
    }
    else if (e->type == SDL_EVENT_WINDOW_EXPOSED && (e->window.data1 != 1 || h->animating))
    {
        /* data1 == 1 is SDL's live-resize/move timer tick (~64/s). Nothing changed, so skip it,
           unless the page animates: the main loop is blocked inside the modal loop, so the tick
           is the only thing keeping a canvas moving while the window is dragged or resized. */
        frame(h, NULL);
    }
    return true;
}

/* Custom window chrome: the page draws the titlebar. SDL asks us what each point is. */
static SDL_HitTestResult hit_test(SDL_Window *win, const SDL_Point *p, void *user)
{
    (void)user;
    int w, h;
    SDL_GetWindowSize(win, &w, &h);
    if (!(SDL_GetWindowFlags(win) & SDL_WINDOW_MAXIMIZED))
    {
        const int b = 6;
        bool l = p->x < b, r = p->x >= w - b, t = p->y < b, bt = p->y >= h - b;
        if (t && l) { return SDL_HITTEST_RESIZE_TOPLEFT; }
        if (t && r) { return SDL_HITTEST_RESIZE_TOPRIGHT; }
        if (bt && l) { return SDL_HITTEST_RESIZE_BOTTOMLEFT; }
        if (bt && r) { return SDL_HITTEST_RESIZE_BOTTOMRIGHT; }
        if (t) { return SDL_HITTEST_RESIZE_TOP; }
        if (bt) { return SDL_HITTEST_RESIZE_BOTTOM; }
        if (l) { return SDL_HITTEST_RESIZE_LEFT; }
        if (r) { return SDL_HITTEST_RESIZE_RIGHT; }
    }
    return nk_region_at((float)p->x, (float)p->y) == NK_REGION_DRAG ? SDL_HITTEST_DRAGGABLE : SDL_HITTEST_NORMAL;
}

/* Keep the normal window style (so DWM still draws the shadow, 1px border and rounded
   corners) but make the client area cover the whole window: no system titlebar. */
static WNDPROC g_orig_proc;
static nk_gpu_t *g_gpu_for_proc;
static struct host_s *g_host_for_proc;
static bool g_no_maxbtn, g_no_mailbox; /* debug switches: NK_NO_MAXBTN=1, NK_NO_MAILBOX=1 */
/* Client-area position in the page's units (points) for a screen-space lParam. */
static void nc_point(HWND hw, LPARAM lp, float *x, float *y)
{
    POINT p = { (short)LOWORD(lp), (short)HIWORD(lp) };
    ScreenToClient(hw, &p);
    float d = g_host_for_proc ? SDL_GetWindowPixelDensity(g_host_for_proc->win) : 1.0f;
    *x = p.x / d; *y = p.y / d;
}

static LRESULT CALLBACK chrome_proc(HWND hw, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == WM_ERASEBKGND) { return 1; }
    /* Fifo makes each size step wait for vblank inside the modal loop (judder); don't block while dragging. */
    if (msg == WM_ENTERSIZEMOVE && g_gpu_for_proc && !g_no_mailbox) { nk_gpu_set_low_latency(g_gpu_for_proc, true); }
    if (msg == WM_EXITSIZEMOVE && g_gpu_for_proc) { nk_gpu_set_low_latency(g_gpu_for_proc, false); }
    /* The maximise button is reported to Windows as HTMAXBUTTON so Windows 11 shows the snap-layouts
       flyout on hover. The system then owns the mouse there, so we feed hover/click to the page. */
    if (g_host_for_proc && !g_no_maxbtn)
    {
        float x, y;
        if (msg == WM_NCHITTEST)
        {
            nc_point(hw, lp, &x, &y);
            if ((IsZoomed(hw) || y >= 6) && nk_region_at(x, y) == NK_REGION_MAXIMIZE) { return HTMAXBUTTON; }
        }
    }
    if (g_host_for_proc && wp == HTMAXBUTTON && !g_no_maxbtn && (msg == WM_NCMOUSEMOVE || msg == WM_NCLBUTTONDOWN || msg == WM_NCLBUTTONUP))
    {
        float x, y;
        nc_point(hw, lp, &x, &y);
        bool dirty = false;
        if (msg == WM_NCMOUSEMOVE)
        {
            TRACKMOUSEEVENT te = { sizeof(te), TME_LEAVE | TME_NONCLIENT, hw, 0 };
            TrackMouseEvent(&te);
            dirty = nk_pointer_move(x, y);
        }
        else if (msg == WM_NCLBUTTONDOWN) { dirty = nk_pointer_down(x, y); }
        else { dirty = nk_pointer_up(x, y); }
        if (dirty) { frame(g_host_for_proc, NULL); }
        return 0; /* swallow: we do the maximise ourselves through the action handler */
    }
    if (msg == WM_NCMOUSELEAVE && g_host_for_proc)
    {
        if (nk_pointer_leave()) { frame(g_host_for_proc, NULL); }
    }
    if (msg == WM_NCCALCSIZE && wp)
    {
        NCCALCSIZE_PARAMS *p = (NCCALCSIZE_PARAMS *)lp;
        if (IsZoomed(hw))
        {
            /* A maximised window overhangs the monitor by the sizing frame; trim it. */
            UINT dpi = GetDpiForWindow(hw);
            int f = GetSystemMetricsForDpi(SM_CXSIZEFRAME, dpi) + GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
            p->rgrc[0].left += f; p->rgrc[0].right -= f; p->rgrc[0].top += f; p->rgrc[0].bottom -= f;
        }
        return 0;
    }
    return CallWindowProcW(g_orig_proc, hw, msg, wp, lp);
}

/* SDL sizes the client area assuming a system frame; ours has none, so size the HWND directly. */
static void set_size(SDL_Window *win, int w, int h)
{
    HWND hw = (HWND)SDL_GetPointerProperty(SDL_GetWindowProperties(win), SDL_PROP_WINDOW_WIN32_HWND_POINTER, NULL);
    SetWindowPos(hw, NULL, 0, 0, w, h, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
}

static void on_action(const char *action, void *user)
{
    SDL_Window *win = user;
    if (!strcmp(action, "window-minimize")) { SDL_MinimizeWindow(win); }
    else if (!strcmp(action, "window-maximize"))
    {
        if (SDL_GetWindowFlags(win) & SDL_WINDOW_MAXIMIZED) { SDL_RestoreWindow(win); } else { SDL_MaximizeWindow(win); }
    }
    else if (!strcmp(action, "window-close")) { SDL_Event q = { .type = SDL_EVENT_QUIT }; SDL_PushEvent(&q); }
}

/* Headless: lay out and render the page offscreen (no window), save a BMP. --click simulates a
   left click at X,Y (page units) before the shot, to check JS/hover states. */
/* End points for --drag entries (negative x = a plain click). */
static float g_drag_x[HOST_MAX_CLICKS], g_drag_y[HOST_MAX_CLICKS];

static int run_headless(const nk_app_def_t *app, const char *out, int w, int h, const char *page, const float *cx, const float *cy, int nclick)
{
    ULONGLONG t_start = GetTickCount64();
    static nk_gpu_t gpu;
    if (!nk_gpu_init(&gpu, NULL, w, h)) { fprintf(stderr, "gpu init failed\n"); return 1; }
    NVGcontext *vg = nvg_wgpu_create(gpu.device, gpu.queue, gpu.format);
    nk_app_gpu_t ag = { gpu.device, gpu.queue, vg };
    if (!nk_init(vg, NULL, NULL)) { fprintf(stderr, "font load failed\n"); return 1; }
    if (app->init) { app->init(app->user_data); }
    if (app->gpu_init) { app->gpu_init(&ag, app->user_data); }
    nk_set_resources(app_res, app_res_count);
    if (!nk_load_resource(page)) { fprintf(stderr, "load failed\n"); return 1; }
    nk_layout((float)w, (float)h);
    for (int i = 0; i < nclick; i++)
    {
        nk_pointer_move(cx[i], cy[i]); nk_pointer_down(cx[i], cy[i]);
        if (g_drag_x[i] >= 0)
        {
            for (int k = 1; k <= 8; k++)
            {
                nk_pointer_move(cx[i] + (g_drag_x[i] - cx[i]) * k / 8, cy[i] + (g_drag_y[i] - cy[i]) * k / 8);
            }
            nk_pointer_move(g_drag_x[i], g_drag_y[i]);
        }
        nk_pointer_up(g_drag_x[i] >= 0 ? g_drag_x[i] : cx[i], g_drag_x[i] >= 0 ? g_drag_y[i] : cy[i]);
        nk_layout((float)w, (float)h);
    }
    const float clear[4] = { 1, 1, 1, 1 };
    WGPUTextureView v = nk_gpu_begin_frame(&gpu);
    nvg_wgpu_set_target(vg, v, w, h, clear);
    nvgBeginFrame(vg, (float)w, (float)h, 1.0f);
    nk_layout((float)w, (float)h);
    if (app->frame) { app->frame(&ag, 1.0f, 0.7, app->user_data); }
    nk_paint();
    nvgEndFrame(vg);
    nk_gpu_save_frame_bmp(&gpu, out);
    nk_gpu_end_frame(&gpu);
    PROCESS_MEMORY_COUNTERS m; GetProcessMemoryInfo(GetCurrentProcess(), &m, sizeof(m));
    printf("peak working set: %.1f MB, process time to frame: %llu ms\n", m.PeakWorkingSetSize / 1048576.0, (unsigned long long)(GetTickCount64() - t_start));
    return 0;
}

/***************************************************************
** MARK: PUBLIC FUNCTIONS
***************************************************************/

int main(int argc, char **argv)
{
    /* GUI subsystem: reattach to the parent terminal's console for printf when not redirected. */
    if (!GetStdHandle(STD_OUTPUT_HANDLE) && AttachConsole(ATTACH_PARENT_PROCESS)) { freopen("CONOUT$", "w", stdout); freopen("CONOUT$", "w", stderr); }
    ULONGLONG t0 = GetTickCount64();
    const nk_app_def_t *app = nk_app_def();
    const int win_w = app->width > 0 ? app->width : HOST_DEFAULT_W, win_h = app->height > 0 ? app->height : HOST_DEFAULT_H;
    const char *shot = NULL, *page = nk_app_entry, *headless = NULL; /* --selftest out.bmp, --shot out.bmp, --page name.html */
    int sw = win_w, sh = win_h, nclick = 0;
    float cx[HOST_MAX_CLICKS], cy[HOST_MAX_CLICKS];
    for (int i = 1; i + 1 < argc; i++)
    {
        if (!strcmp(argv[i], "--selftest")) { shot = argv[++i]; }
        else if (!strcmp(argv[i], "--shot")) { headless = argv[++i]; }
        else if (!strcmp(argv[i], "--size")) { sscanf(argv[++i], "%dx%d", &sw, &sh); }
        else if (!strcmp(argv[i], "--page")) { page = argv[++i]; }
        else if (!strcmp(argv[i], "--click") && nclick < HOST_MAX_CLICKS) { sscanf(argv[++i], "%f,%f", &cx[nclick], &cy[nclick]); g_drag_x[nclick] = -1; nclick++; }
        else if (!strcmp(argv[i], "--drag") && nclick < HOST_MAX_CLICKS) { sscanf(argv[++i], "%f,%f,%f,%f", &cx[nclick], &cy[nclick], &g_drag_x[nclick], &g_drag_y[nclick]); nclick++; }
    }
    if (headless) { return run_headless(app, headless, sw, sh, page, cx, cy, nclick); }
    nk_trace("main entered");
    static nk_gpu_t gpu;
    nk_gpu_start(&gpu); /* adapter + device (~200 ms) init on a worker thread while we set up the window */
    SDL_SetHint(SDL_HINT_WINDOWS_ERASE_BACKGROUND_MODE, "2"); /* strip revealed while growing is black, not white */
    if (!SDL_Init(SDL_INIT_VIDEO)) { return 1; }
    nk_trace("sdl init");
    /* We create the HWND ourselves: WS_EX_NOREDIRECTIONBITMAP removes DWM's GDI redirection surface,
       which DWM otherwise stretches (stale content) during live resize when it draws the frame. */
    wchar_t title_w[128];
    MultiByteToWideChar(CP_UTF8, 0, app->title ? app->title : "nanokit", -1, title_w, 128);
    WNDCLASSW wc = { .lpfnWndProc = DefWindowProcW, .hInstance = GetModuleHandleW(NULL), .lpszClassName = L"nanokit_window", .hCursor = LoadCursorW(NULL, MAKEINTRESOURCEW(32512)) };
    RegisterClassW(&wc);
    HWND hwnd = CreateWindowExW(WS_EX_NOREDIRECTIONBITMAP, wc.lpszClassName, title_w, WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, win_w, win_h, NULL, NULL, wc.hInstance, NULL);
    SDL_PropertiesID wp = SDL_CreateProperties();
    SDL_SetPointerProperty(wp, SDL_PROP_WINDOW_CREATE_WIN32_HWND_POINTER, hwnd);
    SDL_SetBooleanProperty(wp, SDL_PROP_WINDOW_CREATE_HIGH_PIXEL_DENSITY_BOOLEAN, true);
    SDL_Window *win = SDL_CreateWindowWithProperties(wp);
    SDL_DestroyProperties(wp);
    nk_trace("window created");
    if (win)
    {
        HWND hw = (HWND)SDL_GetPointerProperty(SDL_GetWindowProperties(win), SDL_PROP_WINDOW_WIN32_HWND_POINTER, NULL);
        g_orig_proc = (WNDPROC)SetWindowLongPtrW(hw, GWLP_WNDPROC, (LONG_PTR)chrome_proc);
        SetWindowPos(hw, NULL, 0, 0, 0, 0, SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        /* Ask DWM for the system border and rounded corners directly. Extending the frame into
           the client area made DWM show a stale stretched redirection surface while resizing. */
        int corner = 2; /* DWMWCP_ROUND */
        DwmSetWindowAttribute(hw, 33 /* DWMWA_WINDOW_CORNER_PREFERENCE */, &corner, sizeof(corner));
        COLORREF bc = 0xFFFFFFFF; /* DWMWA_COLOR_DEFAULT */
        DwmSetWindowAttribute(hw, 34 /* DWMWA_BORDER_COLOR */, &bc, sizeof(bc));
        set_size(win, win_w, win_h);
    }
    if (!win || !nk_gpu_attach(&gpu, win, 0, 0)) { fprintf(stderr, "gpu init failed\n"); return 1; }
    nk_trace("gpu ready");
    g_gpu_for_proc = &gpu;
    static host_t host;
    host = (host_t){ .win = win, .gpu = &gpu, .vg = nvg_wgpu_create(gpu.device, gpu.queue, gpu.format), .app = app };
    host.ag = (nk_app_gpu_t){ gpu.device, gpu.queue, host.vg };
    if (!nk_init(host.vg, NULL, NULL)) { return 1; }
    nk_trace("nvg created");
    if (app->init) { app->init(app->user_data); }
    if (app->gpu_init) { app->gpu_init(&host.ag, app->user_data); }
    nk_set_resources(app_res, app_res_count);
    if (!nk_load_resource(page)) { fprintf(stderr, "load failed\n"); return 1; }

    nk_trace("page loaded");
    frame(&host, NULL);
    nk_trace("first frame presented");
    SDL_ShowWindow(win); /* shown only once there is something to see: no black-window phase */
    nk_trace("window shown");
    PROCESS_MEMORY_COUNTERS m; GetProcessMemoryInfo(GetCurrentProcess(), &m, sizeof(m));
    printf("process start -> first frame: %llu ms, working set: %.1f MB\n", (unsigned long long)(GetTickCount64() - t0), m.WorkingSetSize / 1048576.0);
    g_no_maxbtn = getenv("NK_NO_MAXBTN") != NULL; g_no_mailbox = getenv("NK_NO_MAILBOX") != NULL;
    g_host_for_proc = &host;
    SDL_AddEventWatch(on_event, &host);
    SDL_SetWindowHitTest(win, hit_test, NULL);
    nk_set_action_handler(on_action, win);

    if (shot)
    {
        int before = host.frames;
        for (int i = 0; i < 60; i++)
        {
            set_size(win, win_w - i * 5, win_h - i * 3);
            for (int k = 0; k < 10; k++) { SDL_PumpEvents(); SDL_Delay(10); }
        }
        int nf = host.frames - before;
        printf("per frame ms: begin %.2f layout %.2f paint %.2f nvg-flush %.2f present %.2f\n", g_t[0] / nf, g_t[1] / nf, g_t[2] / nf, g_t[3] / nf, g_t[4] / nf);
        printf("frames rendered by the live-resize watch during 4 resizes: %d, final size %dx%d, size mismatches: %d\n", host.frames - before, gpu.width, gpu.height, host.mismatches);
        frame(&host, shot);
        return 0;
    }
    bool run = true;
    const char *drag_canvas = NULL; /* id of the <canvas> a left-drag started on */
    while (run)
    {
        SDL_Event e;
        bool dirty = false;
        /* An app whose frame hook returns true animates: wake every ms and let vsync (Fifo) pace the frames. */
        if (!(host.animating ? SDL_WaitEventTimeout(&e, 1) : SDL_WaitEvent(&e))) { if (host.animating) { frame(&host, NULL); continue; } break; }
        do
        {
            switch (e.type)
            {
            case SDL_EVENT_QUIT: run = false; break;
            case SDL_EVENT_MOUSE_MOTION:
                if (drag_canvas && app->canvas_drag) { app->canvas_drag(drag_canvas, e.motion.xrel, e.motion.yrel, app->user_data); }
                dirty |= nk_pointer_move(e.motion.x, e.motion.y);
                break;
            case SDL_EVENT_MOUSE_BUTTON_DOWN:
                if (e.button.button == SDL_BUTTON_LEFT)
                {
                    drag_canvas = nk_canvas_at(e.button.x, e.button.y);
                    dirty |= nk_pointer_down(e.button.x, e.button.y);
                }
                else if (e.button.button == SDL_BUTTON_MIDDLE || e.button.button == SDL_BUTTON_RIGHT)
                {
                    dirty |= nk_pointer_down_button(e.button.x, e.button.y, e.button.button == SDL_BUTTON_MIDDLE ? 1 : 2);
                }
                break;
            case SDL_EVENT_MOUSE_BUTTON_UP:
                if (e.button.button == SDL_BUTTON_LEFT) { drag_canvas = NULL; dirty |= nk_pointer_up(e.button.x, e.button.y); }
                else if (e.button.button == SDL_BUTTON_MIDDLE || e.button.button == SDL_BUTTON_RIGHT)
                {
                    dirty |= nk_pointer_up_button(e.button.x, e.button.y, e.button.button == SDL_BUTTON_MIDDLE ? 1 : 2);
                }
                break;
            case SDL_EVENT_MOUSE_WHEEL:
                /* SDL: positive y = away from the user; the DOM's deltaY is the opposite. */
                dirty |= nk_wheel(e.wheel.mouse_x, e.wheel.mouse_y, -e.wheel.y * 100.0f);
                break;
            case SDL_EVENT_KEY_DOWN:
            case SDL_EVENT_KEY_UP:
            {
                /* Printable ASCII goes as the character itself, everything else by SDL's name
                   ("Escape", "Backspace", "Delete", "Enter" match the DOM). */
                char one[2] = { 0, 0 };
                const char *name;
                if (e.key.key >= 0x20 && e.key.key < 0x7f) { one[0] = (char)e.key.key; name = one; }
                else { name = e.key.key == SDLK_RETURN ? "Enter" : SDL_GetKeyName(e.key.key); }
                dirty |= nk_key(name, e.type == SDL_EVENT_KEY_DOWN);
                break;
            }
            case SDL_EVENT_WINDOW_MOUSE_LEAVE: dirty |= nk_pointer_leave(); break;
            default: break;
            }
        } while (SDL_PollEvent(&e));
        if (dirty || host.animating) { frame(&host, NULL); }
    }
    SDL_RemoveEventWatch(on_event, &host);
    nvg_wgpu_delete(host.vg);
    nk_gpu_shutdown(&gpu);
    SDL_Quit();
    return 0;
}
