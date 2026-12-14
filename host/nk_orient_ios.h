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

#ifdef __cplusplus
}
#endif

#endif /* NK_ORIENT_IOS_H */
