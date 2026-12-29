/***************************************************************
**
** Nanokit Header File
**
** File         :  nk_input.h
** Module       :  host
** Author       :  SH
** Created      :  2026-12-29 (YYYY-MM-DD)
** License      :  MIT
** Description  :  Shared by the SDL hosts: sorts input between the page and the
**                 app's own content (the canvas_touch, canvas_mouse, key, gamepad
**                 and canvas_drag hooks of nk_app_def_t)
**
***************************************************************/

#ifndef NK_INPUT_H
#define NK_INPUT_H

#ifdef __cplusplus
extern "C" {
#endif

/***************************************************************
** MARK: INCLUDES
***************************************************************/

#include <stdbool.h>
#include <SDL3/SDL_events.h>
#include <nk_app.h>

/***************************************************************
** MARK: CONSTANTS & MACROS
***************************************************************/

/***************************************************************
** MARK: TYPEDEFS
***************************************************************/

/***************************************************************
** MARK: FUNCTION DEFS
***************************************************************/

/* win: NULL when headless. clock: seconds to add to SDL's time to get the clock of the app's frame hook. */
void nk_input_init(const nk_app_def_t *app, SDL_Window *win, double clock);

/* The two clocks can drift apart while the device sleeps. */
void nk_input_set_clock(double clock);

/* Start looking for controllers if the app has a gamepad hook (slow, so after the first frame). */
void nk_input_start_gamepads(void);

/* Turn a mouse event's positions from the window's units into page units, `unit` page units each (1 except on Windows with
   a scaled page). Before anything else sees the event. */
void nk_input_to_page(SDL_Event *e, float unit);

/* Offer an event to the app. True: it was the app's, the page must not see it. *redraw is set when a frame is
   needed (never cleared). */
bool nk_input_event(const SDL_Event *e, bool *redraw);

/* The same for one finger at a page position (SDL_EVENT_FINGER_*; key identifies the finger). */
bool nk_input_finger(Uint32 type, Uint64 device, Uint64 finger, float x, float y, float pressure, double t, bool *redraw);

/* Whether a finger coming down here would be the app's. */
bool nk_input_takes_touch(float x, float y);

#ifdef __cplusplus
}
#endif

#endif /* NK_INPUT_H */
