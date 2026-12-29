/***************************************************************
**
** Nanokit Header File
**
** File         :  nk_window.h
** Module       :  host
** Author       :  SH
** Created      :  2026-12-29 (YYYY-MM-DD)
** License      :  MIT
** Description  :  What the desktop host needs from the system it runs on beyond
**                 SDL: the window itself, its chrome and live resizing
**
***************************************************************/

#ifndef NK_WINDOW_H
#define NK_WINDOW_H

#ifdef __cplusplus
extern "C" {
#endif

/***************************************************************
** MARK: INCLUDES
***************************************************************/

#include <stdbool.h>
#include <SDL3/SDL_video.h>
#include <render/gpu.h>

/***************************************************************
** MARK: CONSTANTS & MACROS
***************************************************************/

/***************************************************************
** MARK: TYPEDEFS
***************************************************************/

/* Draw one frame now (from inside a system callback). */
typedef void (*nk_window_draw_fn)(void *user);

/***************************************************************
** MARK: FUNCTION DEFS
***************************************************************/

/* First thing in main: make printf reach the terminal the app was started from, if any. */
void nk_window_console(void);

/* Memory of this process in MB: in use now, and the most it has used. */
void nk_window_memory(double *now_mb, double *peak_mb);

/* A hidden, resizable window of w x h page units (NULL on failure, SDL_GetError). scale_page: nk_app_def_t's. */
SDL_Window *nk_window_create(const char *title, int w, int h, bool scale_page);
void nk_window_set_size(SDL_Window *win, int w, int h);

/* Device pixels per page unit, on the display the window is on now. */
float nk_window_scale(SDL_Window *win);

/* Borderless full screen, or back to the window as it was. */
bool nk_window_set_fullscreen(SDL_Window *win, bool on);

/* Before the window is shown. page_chrome: the page has its own window buttons (data-action="window-close"),
   so it draws the titlebar. macOS shows the system titlebar otherwise; on Windows the page always draws it. */
void nk_window_set_page_chrome(SDL_Window *win, bool page_chrome);

/* The window is on screen and draws: from here on the system's own window handling (live resize, the
   maximise button) may call draw. */
void nk_window_ready(SDL_Window *win, nk_gpu_t *gpu, nk_window_draw_fn draw, void *user);

#ifdef __cplusplus
}
#endif

#endif /* NK_WINDOW_H */
