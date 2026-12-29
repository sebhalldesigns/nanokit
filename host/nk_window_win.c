/***************************************************************
**
** Nanokit Source File
**
** File         :  nk_window_win.c
** Module       :  host
** Author       :  SH
** Created      :  2026-12-29 (YYYY-MM-DD)
** License      :  MIT
** Description  :  Windows side of the desktop host (nk_window.h): an HWND whose client
**                 area covers the whole window, snap layouts, live resize without judder
**
***************************************************************/

/***************************************************************
** MARK: INCLUDES
***************************************************************/

#include "nk_window.h"
#include <nanokit.h>
#include <trace.h>
#include <stdio.h>
#include <stdlib.h>
#include <windows.h>
#include <psapi.h>
#include <dwmapi.h>
#pragma comment(lib, "dwmapi.lib")

/***************************************************************
** MARK: CONSTANTS & MACROS
***************************************************************/

/***************************************************************
** MARK: TYPEDEFS
***************************************************************/

/***************************************************************
** MARK: STATIC VARIABLES
***************************************************************/

static WNDPROC g_orig_proc;
static nk_gpu_t *g_gpu;
static SDL_Window *g_win;
static nk_window_draw_fn g_draw;
static void *g_draw_user;
static bool g_scale_page;
static WINDOWPLACEMENT g_windowed = { .length = sizeof(WINDOWPLACEMENT) };  /* the window before full screen */
static bool g_no_maxbtn, g_no_mailbox; /* debug switches: NK_NO_MAXBTN=1, NK_NO_MAILBOX=1 */

/***************************************************************
** MARK: STATIC FUNCTION DEFS
***************************************************************/

/* DWM's rounded corners and border. SDL sets its own idea of them when leaving full screen. */
static void window_frame(HWND hw)
{
    int corner = 2; /* DWMWCP_ROUND */
    DwmSetWindowAttribute(hw, 33 /* DWMWA_WINDOW_CORNER_PREFERENCE */, &corner, sizeof(corner));
    COLORREF bc = 0xFFFFFFFF; /* DWMWA_COLOR_DEFAULT */
    DwmSetWindowAttribute(hw, 34 /* DWMWA_BORDER_COLOR */, &bc, sizeof(bc));
}

static HWND window_handle(SDL_Window *win)
{
    return (HWND)SDL_GetPointerProperty(SDL_GetWindowProperties(win), SDL_PROP_WINDOW_WIN32_HWND_POINTER, NULL);
}

/* Client-area position in the page's units for a screen-space lParam. */
static void nc_point(HWND hw, LPARAM lp, float *x, float *y)
{
    POINT p = { (short)LOWORD(lp), (short)HIWORD(lp) };
    ScreenToClient(hw, &p);
    float d = g_win ? nk_window_scale(g_win) : 1.0f;
    *x = p.x / d; *y = p.y / d;
}

/* Keep the normal window style (so DWM still draws the shadow, 1px border and rounded
   corners) but make the client area cover the whole window: no system titlebar. */
static LRESULT CALLBACK chrome_proc(HWND hw, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == WM_ERASEBKGND) { return 1; }
    /* Fifo makes each size step wait for vblank inside the modal loop (judder); don't block while dragging. */
    if (msg == WM_ENTERSIZEMOVE && g_gpu && !g_no_mailbox) { nk_gpu_set_low_latency(g_gpu, true); }
    if (msg == WM_EXITSIZEMOVE && g_gpu) { nk_gpu_set_low_latency(g_gpu, false); }
    /* The maximise button is reported to Windows as HTMAXBUTTON so Windows 11 shows the snap-layouts
       flyout on hover. The system then owns the mouse there, so we feed hover/click to the page. */
    /* The window goes to a monitor with another scaling: with the page scaled its size follows, as Windows suggests.
       SDL would keep the number of pixels, and add a frame this window doesn't have. */
    if (g_scale_page && msg == WM_GETDPISCALEDSIZE) { return FALSE; }
    if (g_scale_page && g_win && msg == WM_DPICHANGED && !(SDL_GetWindowFlags(g_win) & SDL_WINDOW_FULLSCREEN))
    {
        const RECT *r = (const RECT *)lp;
        SetWindowPos(hw, NULL, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
        return 0;
    }
    if (g_win && !g_no_maxbtn && !(SDL_GetWindowFlags(g_win) & SDL_WINDOW_FULLSCREEN))
    {
        float x, y;
        if (msg == WM_NCHITTEST)
        {
            nc_point(hw, lp, &x, &y);
            if ((IsZoomed(hw) || y >= 6) && nk_region_at(x, y) == NK_REGION_MAXIMIZE) { return HTMAXBUTTON; }
        }
    }
    if (g_win && wp == HTMAXBUTTON && !g_no_maxbtn && (msg == WM_NCMOUSEMOVE || msg == WM_NCLBUTTONDOWN || msg == WM_NCLBUTTONUP))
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
        if (dirty) { g_draw(g_draw_user); }
        return 0; /* swallow: we do the maximise ourselves through the action handler */
    }
    if (msg == WM_NCMOUSELEAVE && g_win)
    {
        if (nk_pointer_leave()) { g_draw(g_draw_user); }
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

/***************************************************************
** MARK: PUBLIC FUNCTIONS
***************************************************************/

void nk_window_console(void)
{
    /* GUI subsystem: reattach to the parent terminal's console for printf when not redirected. */
    if (!GetStdHandle(STD_OUTPUT_HANDLE) && AttachConsole(ATTACH_PARENT_PROCESS)) { freopen("CONOUT$", "w", stdout); freopen("CONOUT$", "w", stderr); }
}

void nk_window_memory(double *now_mb, double *peak_mb)
{
    PROCESS_MEMORY_COUNTERS m;
    GetProcessMemoryInfo(GetCurrentProcess(), &m, sizeof(m));
    *now_mb = m.WorkingSetSize / 1048576.0;
    *peak_mb = m.PeakWorkingSetSize / 1048576.0;
}

/* SDL sizes the client area assuming a system frame; ours has none, so size the HWND directly. */
void nk_window_set_size(SDL_Window *win, int w, int h)
{
    float s = nk_window_scale(win);
    w = (int)((float)w * s + 0.5f);
    h = (int)((float)h * s + 0.5f);
    SetWindowPos(window_handle(win), NULL, 0, 0, w, h, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
}

float nk_window_scale(SDL_Window *win)
{
    UINT dpi = g_scale_page ? GetDpiForWindow(window_handle(win)) : 0;
    return dpi ? (float)dpi / 96.0f : SDL_GetWindowPixelDensity(win);
}

bool nk_window_set_fullscreen(SDL_Window *win, bool on)
{
    HWND hw = window_handle(win);
    if (on == ((SDL_GetWindowFlags(win) & SDL_WINDOW_FULLSCREEN) != 0)) { return true; }
    if (on)
    {
        GetWindowPlacement(hw, &g_windowed);
        return SDL_SetWindowFullscreen(win, true);
    }
    if (!SDL_SetWindowFullscreen(win, false)) { return false; }
    /* SDL sizes the client area as if there were a system frame around it. */
    SetWindowPlacement(hw, &g_windowed);
    window_frame(hw);
    return true;
}

SDL_Window *nk_window_create(const char *title, int w, int h, bool scale_page)
{
    g_scale_page = scale_page;
    /* We create the HWND ourselves: WS_EX_NOREDIRECTIONBITMAP removes DWM's GDI redirection surface,
       which DWM otherwise stretches (stale content) during live resize when it draws the frame. */
    wchar_t title_w[128];
    MultiByteToWideChar(CP_UTF8, 0, title, -1, title_w, 128);
    WNDCLASSW wc = { .lpfnWndProc = DefWindowProcW, .hInstance = GetModuleHandleW(NULL), .lpszClassName = L"nanokit_window", .hCursor = LoadCursorW(NULL, MAKEINTRESOURCEW(32512)) };
    RegisterClassW(&wc);
    HWND hwnd = CreateWindowExW(WS_EX_NOREDIRECTIONBITMAP, wc.lpszClassName, title_w, WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, w, h, NULL, NULL, wc.hInstance, NULL);
    SDL_PropertiesID wp = SDL_CreateProperties();
    SDL_SetPointerProperty(wp, SDL_PROP_WINDOW_CREATE_WIN32_HWND_POINTER, hwnd);
    SDL_SetBooleanProperty(wp, SDL_PROP_WINDOW_CREATE_HIGH_PIXEL_DENSITY_BOOLEAN, true);
    SDL_Window *win = SDL_CreateWindowWithProperties(wp);
    SDL_DestroyProperties(wp);
    nk_trace("window created");
    if (win)
    {
        HWND hw = window_handle(win);
        g_orig_proc = (WNDPROC)SetWindowLongPtrW(hw, GWLP_WNDPROC, (LONG_PTR)chrome_proc);
        SetWindowPos(hw, NULL, 0, 0, 0, 0, SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        /* Ask DWM for the system border and rounded corners directly. Extending the frame into
           the client area made DWM show a stale stretched redirection surface while resizing. */
        window_frame(hw);
        nk_window_set_size(win, w, h);
    }
    return win;
}

void nk_window_set_page_chrome(SDL_Window *win, bool page_chrome)
{
    (void)win; (void)page_chrome;   /* the window never has a system titlebar */
}

void nk_window_ready(SDL_Window *win, nk_gpu_t *gpu, nk_window_draw_fn draw, void *user)
{
    g_no_maxbtn = getenv("NK_NO_MAXBTN") != NULL;
    g_no_mailbox = getenv("NK_NO_MAILBOX") != NULL;
    g_gpu = gpu;
    g_draw = draw;
    g_draw_user = user;
    g_win = win;
}
