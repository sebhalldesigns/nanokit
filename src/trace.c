/***************************************************************
**
** Nanokit Source File
**
** File         :  trace.c
** Module       :  trace
** Author       :  SH
** Created      :  2026-12-06 (YYYY-MM-DD)
** License      :  MIT
** Description  :  Startup/perf trace (Windows: time since process creation)
**
***************************************************************/

/***************************************************************
** MARK: INCLUDES
***************************************************************/

#include <trace.h>

#include <stdio.h>
#include <stdlib.h>
#include <windows.h>

/***************************************************************
** MARK: STATIC VARIABLES
***************************************************************/

static int g_on = -1;
static double g_last;

/***************************************************************
** MARK: STATIC FUNCTION DEFS
***************************************************************/

static double since_process_start_ms(void)
{
    FILETIME created, exited, kernel, user, now;
    GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user);
    GetSystemTimePreciseAsFileTime(&now);
    ULARGE_INTEGER c = { { created.dwLowDateTime, created.dwHighDateTime } };
    ULARGE_INTEGER n = { { now.dwLowDateTime, now.dwHighDateTime } };
    return (double)(n.QuadPart - c.QuadPart) / 10000.0;
}

/***************************************************************
** MARK: PUBLIC FUNCTIONS
***************************************************************/

void nk_trace(const char *label)
{
    if (g_on < 0)
    {
        g_on = getenv("NK_TRACE") != NULL;
    }
    if (!g_on)
    {
        return;
    }
    double t = since_process_start_ms();
    fprintf(stderr, "[trace] %7.1f ms  (+%5.1f)  %s\n", t, t - g_last, label);
    g_last = t;
}
