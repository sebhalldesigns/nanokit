/***************************************************************
**
** Nanokit Source File
**
** File         :  nk_window_mac.m
** Module       :  host
** Author       :  SH
** Created      :  2026-12-29 (YYYY-MM-DD)
** License      :  MIT
** Description  :  macOS side of the desktop host (nk_window.h): system titlebar unless
**                 the page draws its own, and live resizing that never shows a
**                 stretched frame. ARC.
**
***************************************************************/

/***************************************************************
** MARK: INCLUDES
***************************************************************/

#import <AppKit/AppKit.h>
#import <QuartzCore/CAMetalLayer.h>

#include "nk_window.h"
#include <SDL3/SDL.h>
#include <mach/mach.h>

/***************************************************************
** MARK: CONSTANTS & MACROS
***************************************************************/

/***************************************************************
** MARK: TYPEDEFS
***************************************************************/

/***************************************************************
** MARK: STATIC VARIABLES
***************************************************************/

/***************************************************************
** MARK: STATIC FUNCTION DEFS
***************************************************************/

/***************************************************************
** MARK: PUBLIC FUNCTIONS
***************************************************************/

void nk_window_console(void)
{
}

void nk_window_memory(double *now_mb, double *peak_mb)
{
    /* The footprint is what Activity Monitor shows. */
    task_vm_info_data_t info = { 0 };
    mach_msg_type_number_t n = TASK_VM_INFO_COUNT;
    task_info(mach_task_self(), TASK_VM_INFO, (task_info_t)&info, &n);
    *now_mb = (double)info.phys_footprint / 1048576.0;
    *peak_mb = (double)info.ledger_phys_footprint_peak / 1048576.0;
}

float nk_window_scale(SDL_Window *win)
{
    return SDL_GetWindowPixelDensity(win);
}

bool nk_window_set_fullscreen(SDL_Window *win, bool on)
{
    return SDL_SetWindowFullscreen(win, on);
}

SDL_Window *nk_window_create(const char *title, int w, int h, bool scale_page)
{
    (void)scale_page;   /* a point already is a page unit */
    return SDL_CreateWindow(title, w, h, SDL_WINDOW_METAL | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY | SDL_WINDOW_HIDDEN);
}

void nk_window_set_size(SDL_Window *win, int w, int h)
{
    SDL_SetWindowSize(win, w, h);
}

void nk_window_set_page_chrome(SDL_Window *win, bool page_chrome)
{
    /* Borderless and resizable: the page's titlebar gets every click (a transparent system titlebar would sit on
       top of it), SDL's hit test drags the window, and AppKit still resizes it at the edges. */
    SDL_SetWindowBordered(win, !page_chrome);
}

void nk_window_ready(SDL_Window *win, nk_gpu_t *gpu, nk_window_draw_fn draw, void *user)
{
    (void)draw; (void)user;     /* SDL's live-resize events reach the host's event watch: nothing more to draw */
    NSWindow *nswin = (__bridge NSWindow *)SDL_GetPointerProperty(SDL_GetWindowProperties(win), SDL_PROP_WINDOW_COCOA_WINDOW_POINTER, NULL);
    NSView *view = (__bridge NSView *)gpu->metal_view;
    CAMetalLayer *layer = (__bridge CAMetalLayer *)SDL_Metal_GetLayer(gpu->metal_view);
    if (!nswin || !layer) { return; }
    /* A frame of the previous size stays 1:1 in the corner instead of being stretched to the new one. */
    view.layerContentsPlacement = NSViewLayerContentsPlacementTopLeft;
    /* While the window is being resized, frames are shown in the same Core Animation transaction as the new window
       size. Outside of that it only costs latency, so it is off (wgpu reads the property for each frame). */
    NSNotificationCenter *nc = NSNotificationCenter.defaultCenter;
    [nc addObserverForName:NSWindowWillStartLiveResizeNotification object:nswin queue:nil usingBlock:^(NSNotification *n) {
        (void)n;
        layer.presentsWithTransaction = YES;
    }];
    [nc addObserverForName:NSWindowDidEndLiveResizeNotification object:nswin queue:nil usingBlock:^(NSNotification *n) {
        (void)n;
        layer.presentsWithTransaction = NO;
    }];
}
