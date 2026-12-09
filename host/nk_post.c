/***************************************************************
**
** Nanokit Source File
**
** File         :  nk_post.c
** Module       :  host
** Author       :  SH
** Created      :  2026-12-09 (YYYY-MM-DD)
** License      :  MIT
** Description  :  nk_app_post: run a callback on the UI thread from any thread, via an SDL user
**                 event (SDL_PushEvent is thread-safe). Shared by the SDL hosts.
**
***************************************************************/

/***************************************************************
** MARK: INCLUDES
***************************************************************/

#include <SDL3/SDL.h>
#include <nk_app.h>
#include "nk_post.h"

/***************************************************************
** MARK: CONSTANTS & MACROS
***************************************************************/

/***************************************************************
** MARK: TYPEDEFS
***************************************************************/

/***************************************************************
** MARK: STATIC VARIABLES
***************************************************************/

static SDL_AtomicU32 g_type;

/***************************************************************
** MARK: STATIC FUNCTION DEFS
***************************************************************/

/***************************************************************
** MARK: PUBLIC FUNCTIONS
***************************************************************/

void nk_post_init(void)
{
    if (SDL_GetAtomicU32(&g_type)) return;
    Uint32 t = SDL_RegisterEvents(1);
    if (t) { SDL_SetAtomicU32(&g_type, t); }
}

void nk_app_post(nk_app_post_fn fn, void *user)
{
    Uint32 t = SDL_GetAtomicU32(&g_type);
    if (!fn || !t) return;
    SDL_Event e;
    SDL_zero(e);
    e.type = t;
    e.user.data1 = (void *)fn;
    e.user.data2 = user;
    SDL_PushEvent(&e);
}

bool nk_post_dispatch(const SDL_Event *e)
{
    Uint32 t = SDL_GetAtomicU32(&g_type);
    if (!t || e->type != t) return false;
    nk_app_post_fn fn = (nk_app_post_fn)e->user.data1;
    fn(e->user.data2);
    return true;
}
