/***************************************************************
**
** Nanokit Header File
**
** File         :  edit.h
** Module       :  edit
** Author       :  SH
** Created      :  2026-12-09 (YYYY-MM-DD)
** License      :  MIT
** Description  :  Editable text fields (<input>, <textarea>): value buffer, caret and
**                 selection, line wrapping, painting. Used by layout.c.
**
***************************************************************/

#ifndef EDIT_H
#define EDIT_H

#ifdef __cplusplus
extern "C" {
#endif

/***************************************************************
** MARK: INCLUDES
***************************************************************/

#include <dom/dom.h>
#include <nanovg.h>
#include <stdbool.h>
#include <stdint.h>

/***************************************************************
** MARK: CONSTANTS & MACROS
***************************************************************/

/***************************************************************
** MARK: TYPEDEFS
***************************************************************/

/* How a field is laid out right now: the content box size and the font. Filled by layout.c. */
typedef struct
{
    NVGcontext *vg;
    float w, h;         /* content box (inside border and padding) */
    int font;           /* NanoVG font id */
    float size, lh;     /* font size and line height, px */
    float spacing;      /* letter-spacing, px */
    float pl, pt, pr, pb; /* padding: text scrolls under it, clipped at the padding box as in browsers */
} edit_view_t;

typedef struct
{
    nk_node_t node;             /* NK_NODE_NONE: free slot */
    char *buf;                  /* value, UTF-8, NUL-terminated */
    uint32_t len, cap;
    uint32_t caret, anchor;     /* byte offsets; the selection is [min, max) */
    uint32_t start_ver;         /* version when focused, for the change event */
    uint32_t ver;               /* bumped on every value change */
    float sx, sy;               /* scroll of the text inside the content box */
    float want_x;               /* remembered x for up/down, < 0 = none */
    bool multiline, password;
    bool reveal;                /* scroll the caret into view at the next paint */
    /* wrap cache: line start offsets for the current value and width */
    uint32_t *lines;
    uint32_t nlines, lines_cap;
    uint32_t wrap_ver;
    float wrap_w, wrap_size;
    int wrap_font;
} edit_field_t;

typedef enum
{
    EDIT_KEY_NONE, EDIT_KEY_ENTER, EDIT_KEY_BACKSPACE, EDIT_KEY_DELETE,
    EDIT_KEY_LEFT, EDIT_KEY_RIGHT, EDIT_KEY_UP, EDIT_KEY_DOWN, EDIT_KEY_HOME, EDIT_KEY_END,
    EDIT_KEY_PAGE_UP, EDIT_KEY_PAGE_DOWN, EDIT_KEY_SELECT_ALL
} edit_key_t;

/***************************************************************
** MARK: FUNCTION DEFS
***************************************************************/

void edit_reset_all(void);
void edit_forget(nk_node_t n);

/* The field of an <input>/<textarea>, created from its initial value on first use (create). */
edit_field_t *edit_field(nk_node_t n, bool create);

void edit_set_value(edit_field_t *f, const char *s, size_t len);   /* caret to the end */
/* Replace the selection by s (newlines dropped in single-line fields). True if the value changed. */
bool edit_insert(edit_field_t *f, const char *s, size_t len);
/* Caret movement / deletion. shift extends the selection, word moves by words.
   Returns 1 if only the caret/selection moved, 2 if the value changed, 0 if nothing happened. */
int edit_key(edit_field_t *f, const edit_view_t *v, edit_key_t k, bool shift, bool word);
/* Selected text (pointer into the buffer, not terminated) */
const char *edit_selection(const edit_field_t *f, uint32_t *len);

/* Pointer at (x,y) relative to the content box: place the caret (extend: keep the anchor). */
void edit_click(edit_field_t *f, const edit_view_t *v, float x, float y, bool extend);
/* Mouse wheel over a textarea: scroll its text. True if it moved. */
bool edit_scroll(edit_field_t *f, const edit_view_t *v, float dy);

/* Paint text (or placeholder), selection and caret inside the content box at (x,y).
   caret: draw the caret this frame; text: false when a native editor is showing the text. */
void edit_paint(edit_field_t *f, const edit_view_t *v, float x, float y, NVGcolor color,
                const char *placeholder, bool focused, bool caret, bool text);

#ifdef __cplusplus
}
#endif

#endif /* EDIT_H */
