/***************************************************************
**
** Nanokit Header File
**
** File         :  trace.h
** Module       :  trace
** Author       :  SH
** Created      :  2026-12-06 (YYYY-MM-DD)
** License      :  MIT
** Description  :  Startup/perf trace: ms since process start, printed when NK_TRACE is set
**
***************************************************************/

#ifndef TRACE_H
#define TRACE_H

#ifdef __cplusplus
extern "C" {
#endif

/* No-op unless the NK_TRACE environment variable is set. */
void nk_trace(const char *label);

#ifdef __cplusplus
}
#endif

#endif /* TRACE_H */
