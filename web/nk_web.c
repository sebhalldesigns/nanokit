/***************************************************************
**
** Nanokit Source File
**
** File         :  nk_web.c
** Module       :  web
** Author       :  SH
** Created      :  2026-12-06 (YYYY-MM-DD)
** License      :  MIT
** Description  :  Web (Emscripten) side of the JS bridge: nk_js_register/nk_js_emit
**                 with the same C API as the desktop build, backed by the browser's JS
**
***************************************************************/

/***************************************************************
** MARK: INCLUDES
***************************************************************/

#include <nanokit.h>

#include <emscripten.h>
#include <string.h>

/***************************************************************
** MARK: CONSTANTS & MACROS
***************************************************************/

#define WEB_MAX_COMMANDS 32
#define WEB_NAME_MAX     48

/***************************************************************
** MARK: TYPEDEFS
***************************************************************/

typedef struct
{
    char name[WEB_NAME_MAX];
    nk_js_command_fn fn;
    void *user;
} web_command_t;

/***************************************************************
** MARK: STATIC VARIABLES
***************************************************************/

static web_command_t g_cmd[WEB_MAX_COMMANDS];
static int g_cmd_count;
static const char *g_result;

/***************************************************************
** MARK: STATIC FUNCTION DEFS
***************************************************************/

/* nanokit._emit is defined by nanokit-web.js. */
EM_JS(void, web_emit_js, (const char *event, const char *json),
{
    nanokit._emit(UTF8ToString(event), json ? UTF8ToString(json) : null);
});

/***************************************************************
** MARK: PUBLIC FUNCTIONS
***************************************************************/

bool nk_js_register(const char *name, nk_js_command_fn fn, void *user)
{
    if (!name || !fn || strlen(name) >= WEB_NAME_MAX)
    {
        return false;
    }
    for (int i = 0; i < g_cmd_count; i++)
    {
        if (!strcmp(g_cmd[i].name, name))
        {
            g_cmd[i].fn = fn;
            g_cmd[i].user = user;
            return true;
        }
    }
    if (g_cmd_count >= WEB_MAX_COMMANDS)
    {
        return false;
    }
    strcpy(g_cmd[g_cmd_count].name, name);
    g_cmd[g_cmd_count].fn = fn;
    g_cmd[g_cmd_count].user = user;
    g_cmd_count++;
    return true;
}

bool nk_js_emit(const char *event, const char *json)
{
    web_emit_js(event, json);
    return false;   /* the browser re-renders by itself */
}

/* Called by nanokit-web.js. Returns 0: ok, result undefined; 1: ok, see nk_web_result(); 2: unknown command. */
EMSCRIPTEN_KEEPALIVE int nk_web_call(const char *name, const char *args_json)
{
    for (int i = 0; i < g_cmd_count; i++)
    {
        if (!strcmp(g_cmd[i].name, name))
        {
            g_result = g_cmd[i].fn(args_json, g_cmd[i].user);
            return g_result ? 1 : 0;
        }
    }
    return 2;
}

EMSCRIPTEN_KEEPALIVE const char *nk_web_result(void)
{
    return g_result;
}
