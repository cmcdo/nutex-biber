/* nutex-biber, a C port of Biber 2.21 for NuTeX: Artistic License 2.0 (LICENSE), with the notices in NOTICE.
 * This file: written for nutex-biber (Perl's built-ins as Biber 2.21 uses them). */
/* Perl's built-ins for NuTeX's Biber: strings, Unicode, MD5 and the logger (biber_perl.h). The regular expressions are in
 * biber_perlre.c. */
#include "biber_perl.h"
#include "biber_log.h"
#include "biber_str.h"
#include "biber_uni.h"
#include "biber_md5.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- strings ---- */

typedef char *(*Mapper)(const char *s, size_t n, size_t *out_n);

static PV *mapped(PV *s, Mapper f) {
    size_t n = 0;
    char *out = f(pv_s(s), pv_len(s), &n);
    PV *v = pv_strn(out, n);
    free(out);
    return v;
}

PV *pl_lc(PV *s) {
    return mapped(s, bu_lc);
}

PV *pl_uc(PV *s) {
    return mapped(s, bu_uc);
}

PV *pl_fc(PV *s) {
    return mapped(s, bu_fc);
}

PV *pl_ucfirst(PV *s) {
    return mapped(s, bu_ucfirst);
}

PV *pl_lcfirst(PV *s) {
    return mapped(s, bu_lcfirst);
}

PV *pl_nfd(PV *s) {
    return mapped(s, bu_nfd);
}

PV *pl_nfc(PV *s) {
    return mapped(s, bu_nfc);
}

PV *pl_nfkd(PV *s) {
    return mapped(s, bu_nfkd);
}

size_t pl_length(PV *s) {
    const char *p = pv_s(s);
    size_t n = pv_len(s);
    size_t count = 0;
    size_t i = 0;
    while (i < n) {
        bu_decode(p, n, &i);
        count += 1;
    }
    return count;
}

/* The byte offset of character `index` (n when past the end). */
static size_t char_offset(const char *p, size_t n, size_t index) {
    size_t i = 0;
    size_t k = 0;
    while (i < n && k < index) {
        bu_decode(p, n, &i);
        k += 1;
    }
    return i;
}

PV *pl_substr(PV *s, long offset, long length) {
    long total = (long)pl_length(s);
    long start = offset;
    if (start < 0) {
        start += total;
        if (start < 0) {
            start = 0;
        }
    }
    if (start > total) {
        return pv_str("");
    }
    long end = 0;
    if (length < 0) {
        end = total + length;
    } else {
        end = start + length;
    }
    if (end > total) {
        end = total;
    }
    if (end <= start) {
        return pv_str("");
    }
    const char *p = pv_s(s);
    size_t n = pv_len(s);
    size_t a = char_offset(p, n, (size_t)start);
    size_t b = char_offset(p, n, (size_t)end);
    return pv_strn(p + a, b - a);
}

PV *pl_substr_from(PV *s, long offset) {
    long total = (long)pl_length(s);
    return pl_substr(s, offset, total + 1);
}

long pl_index(PV *s, PV *needle, long position) {
    const char *p = pv_s(s);
    size_t n = pv_len(s);
    const char *q = pv_s(needle);
    size_t m = pv_len(needle);
    if (position < 0) {
        position = 0;
    }
    size_t start = char_offset(p, n, (size_t)position);
    for (size_t i = start; i + m <= n; ++i) {
        if (m == 0 || memcmp(p + i, q, m) == 0) {
            /* characters before i */
            size_t chars = 0;
            size_t k = 0;
            while (k < i) {
                bu_decode(p, n, &k);
                chars += 1;
            }
            return (long)chars;
        }
    }
    return -1;
}

PV *pl_concat(PV *a, PV *b) {
    size_t na = pv_len(a);
    size_t nb = pv_len(b);
    char *p = pv_alloc(na + nb + 1);
    memcpy(p, pv_s(a), na);
    memcpy(p + na, pv_s(b), nb);
    p[na + nb] = 0;
    PV *v = pv_strn("", 0);
    v->u.str.bytes = p;
    v->u.str.length = na + nb;
    return v;
}

PV *pl_concat3(PV *a, PV *b, PV *c) {
    return pl_concat(pl_concat(a, b), c);
}

PV *pl_join(const char *separator, PV *array) {
    return pv_str(pv_join(array, separator));
}

PV *pl_repeat(PV *s, size_t times) {
    BStr b = {0};
    for (size_t i = 0; i < times; ++i) {
        bstr_add(&b, pv_s(s), pv_len(s));
    }
    PV *v = pv_strn(bstr_cstr(&b), b.length);
    bstr_free(&b);
    return v;
}

PV *pl_sprintf(const char *format, ...) {
    va_list args;
    va_start(args, format);
    va_list again;
    va_copy(again, args);
    int n = vsnprintf(NULL, 0, format, args);
    va_end(args);
    if (n < 0) {
        va_end(again);
        pl_die("biber_perl.c", "a bad sprintf format");
    }
    char *p = pv_alloc((size_t)n + 1);
    vsnprintf(p, (size_t)n + 1, format, again);
    va_end(again);
    return pv_strn(p, (size_t)n);
}

bool pl_eq(PV *a, PV *b) {
    return pv_len(a) == pv_len(b) && memcmp(pv_s(a), pv_s(b), pv_len(a)) == 0;
}

int pl_cmp(PV *a, PV *b) {
    int c = pv_cmp_str(a, b, NULL);
    if (c < 0) {
        return -1;
    }
    if (c > 0) {
        return 1;
    }
    return 0;
}

PV *pl_num_str(double n) {
    char buffer[64];
    snprintf(buffer, sizeof buffer, "%.15g", n);
    if (strcmp(buffer, "-0") == 0) {
        return pv_str("0");
    }
    return pv_str(buffer);
}

bool pl_is_ascii_digit_string(PV *s) {
    size_t n = pv_len(s);
    if (n == 0) {
        return false;
    }
    const char *p = pv_s(s);
    for (size_t i = 0; i < n; ++i) {
        if (p[i] < '0' || p[i] > '9') {
            return false;
        }
    }
    return true;
}

PV *pl_md5_hex(PV *s) {
    uint8_t digest[16];
    bmd5((const uint8_t *)pv_s(s), pv_len(s), digest);
    char hex[33];
    for (int i = 0; i < 16; ++i) {
        snprintf(hex + 2 * i, 3, "%02x", digest[i]);
    }
    return pv_strn(hex, 32);
}

PV *pl_trim(PV *s) {
    const char *p = pv_s(s);
    size_t n = pv_len(s);
    size_t a = 0;
    while (a < n) {
        size_t k = a;
        uint32_t c = bu_decode(p, n, &k);
        if (!bu_is_space(c)) {
            break;
        }
        a = k;
    }
    size_t b = a;
    size_t i = a;
    while (i < n) {
        uint32_t c = bu_decode(p, n, &i);
        if (!bu_is_space(c)) {
            b = i;
        }
    }
    return pv_strn(p + a, b - a);
}

size_t pl_gc_length(PV *s) {
    return bu_gcs_length(pv_s(s), pv_len(s));
}

PV *pl_gc_substr(PV *s, long offset, long length) {
    size_t n = 0;
    char *out = bu_gcs_substr(pv_s(s), pv_len(s), offset, length, &n);
    PV *v = pv_strn(out, n);
    free(out);
    return v;
}

/* ---- the logger ---- */

static void log_line(const char *where, const char *level, const char *format, va_list args) {
    va_list again;
    va_copy(again, args);
    int n = vsnprintf(NULL, 0, format, args);
    if (n < 0) {
        va_end(again);
        return;
    }
    char *text = xmalloc((size_t)n + 1);
    vsnprintf(text, (size_t)n + 1, format, again);
    va_end(again);
    blog_write(where, level, text, (size_t)n);
    free(text);
}

void pl_info(const char *where, const char *format, ...) {
    va_list args;
    va_start(args, format);
    log_line(where, "INFO", format, args);
    va_end(args);
}

void pl_warn(const char *where, const char *format, ...) {
    va_list args;
    va_start(args, format);
    log_line(where, "WARN", format, args);
    va_end(args);
}

void pl_error_log(const char *where, const char *format, ...) {
    va_list args;
    va_start(args, format);
    log_line(where, "ERROR", format, args);
    va_end(args);
}

void pl_die(const char *where, const char *format, ...) {
    va_list args;
    va_start(args, format);
    log_line(where, "ERROR", format, args);
    va_end(args);
    blog_abort();
}

void pl_not_implemented(const char *feature) {
    blog_not_implemented(feature);
}
