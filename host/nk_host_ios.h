/***************************************************************
**
** Nanokit Header File
**
** File         :  nk_host_ios.h
** Module       :  host
** Author       :  SH
** Created      :  2026-12-09 (YYYY-MM-DD)
** License      :  MIT
** Description  :  Hooks the iOS host offers to native bridges (e.g. a UIScrollView
**                 scroll bridge) running in UIKit callbacks on the main thread
**
***************************************************************/

#ifndef NK_HOST_IOS_H
#define NK_HOST_IOS_H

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

/***************************************************************
** MARK: FUNCTION DEFS
***************************************************************/

/* Ask for a render on the next display tick (main thread; cheap, coalesces). */
void nk_host_request_redraw(void);

/* Page origin in window points (top-left of the safe area): page coords = window coords - origin. */
void nk_host_page_origin(float *x, float *y);

#ifdef __cplusplus
}
#endif

#endif /* NK_HOST_IOS_H */
