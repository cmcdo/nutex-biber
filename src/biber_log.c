/* nutex-biber, a C port of Biber 2.21 for NuTeX: Artistic License 2.0 (LICENSE), with the notices in NOTICE.
 * Ported from Biber 2.21's logging (lib/Biber.pm, bin/biber). */
/* The log of one run of NuTeX's Biber (biber_log.h). */
#define _POSIX_C_SOURCE 200809L
#include "biber_log.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static jmp_buf *exit_to = NULL;
static BStr blg = {0};
static BStr screen = {0};
static char feature[512];

enum { PHASES_MAX = 32 };
static bool phases_on = false;
static const char *phase_name = NULL;
static double phase_start_ms = 0;
static double run_start_ms = 0;
static const char *phase_names[PHASES_MAX];
static double phase_ms[PHASES_MAX];
static int phase_count = 0;

static double now_ms(void) {
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC, &t) != 0) {
        return 0;
    }
    return (double)t.tv_sec * 1000.0 + (double)t.tv_nsec / 1e6;
}

void blog_phase(const char *name) {
    if (!phases_on) {
        return;
    }
    double now = now_ms();
    if (phase_name != NULL) {
        int i = 0;
        while (i < phase_count && strcmp(phase_names[i], phase_name) != 0) {
            i += 1;
        }
        if (i == phase_count && phase_count < PHASES_MAX) {
            phase_names[i] = phase_name;
            phase_ms[i] = 0;
            phase_count += 1;
        }
        if (i < phase_count) {
            phase_ms[i] += now - phase_start_ms;
        }
    }
    phase_name = name;
    phase_start_ms = now;
}

void blog_begin(jmp_buf *exit_point) {
    exit_to = exit_point;
    bstr_free(&blg);
    bstr_free(&screen);
    feature[0] = 0;
    phases_on = getenv("NUTEX_DEBUG_BIBER") != NULL;
    phase_count = 0;
    phase_name = NULL;
    if (phases_on) {
        run_start_ms = now_ms();
        blog_phase("start");
    }
}

const BStr *blog_blg(void) {
    return &blg;
}

const BStr *blog_screen(void) {
    return &screen;
}

const char *blog_feature(void) {
    return feature;
}

void blog_end(void) {
    if (phases_on) {
        blog_phase(NULL);
        fprintf(stderr, "biber total=%.2f", now_ms() - run_start_ms);
        for (int i = 0; i < phase_count; ++i) {
            fprintf(stderr, " %s=%.2f", phase_names[i], phase_ms[i]);
        }
        fprintf(stderr, "\n");
        phases_on = false;
    }
    exit_to = NULL;
    bstr_free(&blg);
    bstr_free(&screen);
}

void blog_write(const char *where, const char *level, const char *text, size_t length) {
    bstr_printf(&blg, "[0] %s> %s - ", where, level);
    bstr_add(&blg, text, length);
    bstr_addc(&blg, '\n');
    bstr_printf(&screen, "%s - ", level);
    bstr_add(&screen, text, length);
    bstr_addc(&screen, '\n');
}

void blog_abort(void) {
    if (exit_to == NULL) {
        fputs("NuTeX: Biber stopped outside a run\n", stderr);
        exit(2);
    }
    longjmp(*exit_to, BLOG_ERROR);
}

void blog_not_implemented(const char *what) {
    snprintf(feature, sizeof feature, "%s", what);
    if (exit_to == NULL) {
        fprintf(stderr, "NuTeX: Not implemented: %s\n", what);
        exit(2);
    }
    longjmp(*exit_to, BLOG_NOT_IMPLEMENTED);
}
