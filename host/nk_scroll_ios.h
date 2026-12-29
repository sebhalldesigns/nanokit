/***************************************************************
**
** Nanokit Header File
**
** File         :  nk_scroll_ios.h
** Module       :  host
** Author       :  SH
** Created      :  2026-12-09 (YYYY-MM-DD)
** License      :  MIT
** Description  :  iOS: drive nanokit scroll containers with a hidden UIScrollView
**                 (real UIKit deceleration and rubber-banding)
**
***************************************************************/

#ifndef NK_SCROLL_IOS_H
#define NK_SCROLL_IOS_H

#ifdef __cplusplus
extern "C" {
#endif

/***************************************************************
** MARK: INCLUDES
***************************************************************/

/***************************************************************
** MARK: CONSTANTS & MACROS
***************************************************************/

/***************************************************************
** MARK: TYPEDEFS
***************************************************************/

typedef void (*nk_scroll_ios_redraw_fn)(void *user);

/***************************************************************
** MARK: FUNCTION DEFS
***************************************************************/

/* uiview: the SDL window's UIView (a UIView *, passed as void *). request_redraw is called (on the
   main thread) whenever a scroll offset changed and the page must be repainted. Call once, after
   the page is loaded; pans that start over a scrollable element are then handled by UIKit. */
void nk_scroll_ios_init(void *uiview, nk_scroll_ios_redraw_fn request_redraw, void *user);

/* Page (0,0) in view points, e.g. the safe-area inset the page is laid out below. */
void nk_scroll_ios_set_page_origin(float x, float y);

/* Fingers for which takes_touch(x, y) (page points) is true at touch-down are not the page's: they never scroll it, and
   a scroll by another finger leaves them alone. */
void nk_scroll_ios_set_filter(bool (*takes_touch)(float x, float y));

/* The native scroll view's offset (frame traces). */
float nk_scroll_ios_offset(void);

/* A finger landing at (x, y) (page points) stops a list that is still moving: it is no press of what is under it. */
bool nk_scroll_ios_catches(float x, float y);

#ifdef __cplusplus
}
#endif

#endif /* NK_SCROLL_IOS_H */
