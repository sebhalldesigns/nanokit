/***************************************************************
**
** Nanokit Header File
**
** File         :  nk_text_ios.h
** Module       :  host
** Author       :  SH
** Created      :  2026-12-09 (YYYY-MM-DD)
** License      :  MIT
** Description  :  iOS: native text editing for <input>/<textarea> with a UITextField /
**                 UITextView placed over the focused field
**
***************************************************************/

#ifndef NK_TEXT_IOS_H
#define NK_TEXT_IOS_H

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

typedef void (*nk_text_ios_redraw_fn)(void *user);

/***************************************************************
** MARK: FUNCTION DEFS
***************************************************************/

/* uiwindow: the SDL window's UIWindow (passed as void *). Turns on nk_set_native_text_editing, registers
   the built-in Inter with CoreText and starts watching the keyboard (JS event "keyboard" {height}). */
void nk_text_ios_init(void *uiwindow, nk_text_ios_redraw_fn request_redraw, void *user);

/* Each frame after nk_layout: create, move or remove the native editor to match nk_focus_info(), and
   push value changes made by JS into it. */
void nk_text_ios_sync(void);

/* Testing (launch arg --type-native): once an editor is showing, set its text as if typed. */
void nk_text_ios_debug_type(const char *utf8);

/* Testing (launch arg --type-bench N): once an editor is showing, insert N characters through UIKit
   (one per 100 ms, the same path as the keyboard) and log how long each takes. */
void nk_text_ios_debug_bench(int n);

#ifdef __cplusplus
}
#endif

#endif /* NK_TEXT_IOS_H */
