/***************************************************************
**
** Nanokit Header File
**
** File         :  nk_orient_ios.h
** Module       :  host
** Author       :  SH
** Created      :  2026-12-14 (YYYY-MM-DD)
** License      :  MIT
** Description  :  iOS: debug-only orientation request for headless rotation tests
***************************************************************/

#ifndef NK_ORIENT_IOS_H
#define NK_ORIENT_IOS_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/***************************************************************
** MARK: FUNCTION DEFS
***************************************************************/

/* Ask UIKit to rotate the window's scene to "portrait", "upside-down", "landscape-left" or
   "landscape-right" (uiwindow: the SDL UIKit window pointer). Returns false if it can't be asked. */
bool nk_orient_ios_request(void *uiwindow, const char *name);

/* How far a bar along the window's top must keep from its left and right edge, points: the safe area, and on iPad the
   window's own buttons in the corner (iOS 26 on; false before that). */
bool nk_orient_ios_corners(void *uiwindow, float *left, float *right);

#ifdef __cplusplus
}
#endif

#endif /* NK_ORIENT_IOS_H */
