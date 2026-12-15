/* nutex-biber, a C port of Biber 2.21 for NuTeX: Artistic License 2.0 (LICENSE), with the notices in NOTICE.
 * Ported from Biber 2.21's logging (lib/Biber.pm, bin/biber). */
/* The log of one run of NuTeX's Biber (the .blg and the terminal) and the way out of a run that stops (biber_log.c).
 *
 * Biber's log4perl writes `[ms] File.pm:LINE> LEVEL - message` to the .blg and `LEVEL - message` to the terminal. The .blg
 * of NuTeX's Biber writes [0] for every time so that a warm build's .blg equals a cold one's (deviation: Biber writes the
 * milliseconds since it started, and a line with the date). */
#ifndef NUTEX_TEX_BIBER_LOG_H
#define NUTEX_TEX_BIBER_LOG_H

#include "biber_str.h"

#include <setjmp.h>
#include <stdbool.h>
#include <stddef.h>

typedef enum {
    BLOG_OK,                 /* the run finished */
    BLOG_ERROR,              /* biber_error ended it */
    BLOG_NOT_IMPLEMENTED     /* pl_not_implemented ended it */
} BlogEnd;

/* Starts a run's log; the jmp_buf is where an ending error returns (setjmp by the caller). */
void blog_begin(jmp_buf *exit_point);
/* The log text: the .blg and the terminal's. */
const BStr *blog_blg(void);
const BStr *blog_screen(void);
/* The feature named by pl_not_implemented, when the run ended that way. */
const char *blog_feature(void);
void blog_end(void);

void blog_write(const char *where, const char *level, const char *text, size_t length);
/* Ends the run (longjmp to the exit point with BLOG_ERROR or BLOG_NOT_IMPLEMENTED). */
void blog_abort(void) __attribute__((noreturn));
void blog_not_implemented(const char *feature) __attribute__((noreturn));

/* NUTEX_DEBUG_BIBER: the time of a run's phases on stderr, for profiling. blog_phase ends the phase going on and names the next
 * (NULL: none); blog_begin starts the first, blog_end prints them all on one line. */
void blog_phase(const char *name);

#endif
