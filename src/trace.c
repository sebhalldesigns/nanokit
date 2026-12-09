/***************************************************************
**
** Nanokit Source File
**
** File         :  trace.c
** Module       :  trace
** Author       :  SH
** Created      :  2026-12-06 (YYYY-MM-DD)
** License      :  MIT
** Description  :  Startup/perf trace (Windows: time since process creation;
**                 elsewhere: time since the first trace call)
**
***************************************************************/

/***************************************************************
** MARK: INCLUDES
***************************************************************/

#include <trace.h>

#include <stdio.h>
#include <stdlib.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <time.h>
#endif

/***************************************************************
** MARK: STATIC VARIABLES
***************************************************************/

static int g_on = -1;
static double g_last;

/***************************************************************
** MARK: STATIC FUNCTION DEFS
***************************************************************/

#ifdef _WIN32
static double since_process_start_ms(void)
{
    FILETIME created, exited, kernel, user, now;
    GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user);
    GetSystemTimePreciseAsFileTime(&now);
    ULARGE_INTEGER c = { { created.dwLowDateTime, created.dwHighDateTime } };
    ULARGE_INTEGER n = { { now.dwLowDateTime, now.dwHighDateTime } };
    return (double)(n.QuadPart - c.QuadPart) / 10000.0;
}
#else
static double since_process_start_ms(void)
{
    static double t0 = -1;
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    double t = ts.tv_sec * 1000.0 + ts.tv_nsec / 1e6;
    if (t0 < 0) { t0 = t; }
    return t - t0;
}
#endif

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
