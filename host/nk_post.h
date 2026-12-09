/***************************************************************
**
** Nanokit Header File
**
** File         :  nk_post.h
** Module       :  host
** Author       :  SH
** Created      :  2026-12-09 (YYYY-MM-DD)
** License      :  MIT
** Description  :  Host-internal side of nk_app_post (see nk_app.h)
**
***************************************************************/

#ifndef NK_POST_H
#define NK_POST_H

#ifdef __cplusplus
extern "C" {
#endif

/***************************************************************
** MARK: INCLUDES
***************************************************************/

#include <stdbool.h>
#include <SDL3/SDL_events.h>

/***************************************************************
** MARK: CONSTANTS & MACROS
***************************************************************/

/***************************************************************
** MARK: TYPEDEFS
***************************************************************/

/***************************************************************
** MARK: FUNCTION DEFS
***************************************************************/

/* Call once after SDL_Init(SDL_INIT_VIDEO), before the app's init hook. */
void nk_post_init(void);

/* If e is a posted callback, run it (UI thread) and return true: the host should then redraw. */
bool nk_post_dispatch(const SDL_Event *e);

#ifdef __cplusplus
}
#endif

#endif /* NK_POST_H */
