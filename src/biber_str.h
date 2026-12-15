/* nutex-biber, a C port of Biber 2.21 for NuTeX: Artistic License 2.0 (LICENSE), with the notices in NOTICE.
 * This file: written for nutex-biber. */
/* Growing byte strings for NuTeX's Biber (biber*.c). Text is UTF-8 throughout, as Perl's character strings are in Biber; a
 * BStr always holds a NUL after its bytes, so `data` can be passed where a C string is wanted (when the text has no NUL). */
#ifndef NUTEX_TEX_BIBER_STR_H
#define NUTEX_TEX_BIBER_STR_H

#include "biber_xalloc.h"

#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef struct {
    char *data;       /* NULL until the first byte is added; bstr_cstr gives "" then */
    size_t length;    /* bytes, without the NUL */
    size_t capacity;  /* bytes allocated, the NUL included */
} BStr;

static inline void bstr_reserve(BStr *s, size_t more) {
    if (more > SIZE_MAX - s->length - 1) {
        xalloc_failed();
    }
    s->data = xgrow(s->data, &s->capacity, s->length + more + 1, 1, 32);
    /* the text stays NUL-terminated even when nothing is added after reserving */
    s->data[s->length] = 0;
}

static inline void bstr_add(BStr *s, const char *bytes, size_t n) {
    bstr_reserve(s, n);
    if (n > 0) {
        memcpy(s->data + s->length, bytes, n);
    }
    s->length += n;
    s->data[s->length] = 0;
}

static inline void bstr_adds(BStr *s, const char *text) {
    bstr_add(s, text, strlen(text));
}

static inline void bstr_addc(BStr *s, char c) {
    bstr_add(s, &c, 1);
}

/* Appends the UTF-8 form of `cp` (at most U+10FFFF; a surrogate is written as its three bytes, as Perl does). */
static inline void bstr_add_cp(BStr *s, uint32_t cp) {
    char b[4];
    size_t n = 0;
    if (cp < 0x80) {
        b[0] = (char)cp;
        n = 1;
    } else if (cp < 0x800) {
        b[0] = (char)(0xC0 | (cp >> 6));
        b[1] = (char)(0x80 | (cp & 0x3F));
        n = 2;
    } else if (cp < 0x10000) {
        b[0] = (char)(0xE0 | (cp >> 12));
        b[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
        b[2] = (char)(0x80 | (cp & 0x3F));
        n = 3;
    } else {
        b[0] = (char)(0xF0 | (cp >> 18));
        b[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
        b[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
        b[3] = (char)(0x80 | (cp & 0x3F));
        n = 4;
    }
    bstr_add(s, b, n);
}

static inline void bstr_printf(BStr *s, const char *format, ...) __attribute__((format(printf, 2, 3)));
static inline void bstr_printf(BStr *s, const char *format, ...) {
    va_list args;
    va_start(args, format);
    va_list again;
    va_copy(again, args);
    int n = vsnprintf(NULL, 0, format, args);
    va_end(args);
    if (n < 0) {
        va_end(again);
        fputs("NuTeX: bstr_printf: bad format\n", stderr);
        exit(2);
    }
    bstr_reserve(s, (size_t)n);
    int written = vsnprintf(s->data + s->length, (size_t)n + 1, format, again);
    va_end(again);
    if (written != n) {
        fputs("NuTeX: bstr_printf: the text changed length\n", stderr);
        exit(2);
    }
    s->length += (size_t)n;
}

static inline const char *bstr_cstr(const BStr *s) {
    if (s->data == NULL) {
        return "";
    }
    return s->data;
}

static inline void bstr_clear(BStr *s) {
    s->length = 0;
    if (s->data != NULL) {
        s->data[0] = 0;
    }
}

static inline void bstr_free(BStr *s) {
    free(s->data);
    s->data = NULL;
    s->length = 0;
    s->capacity = 0;
}

/* The bytes as a string of their own (malloc'd), and the BStr emptied. */
static inline char *bstr_take(BStr *s) {
    if (s->data == NULL) {
        char *empty = xmalloc(1);
        empty[0] = 0;
        return empty;
    }
    char *text = s->data;
    s->data = NULL;
    s->length = 0;
    s->capacity = 0;
    return text;
}

/* Decodes the character at s[*pos] (s holds n bytes of well-formed UTF-8) and moves *pos past it. */
static inline uint32_t bstr_next_cp(const char *s, size_t n, size_t *pos) {
    const uint8_t *u = (const uint8_t *)s;
    size_t i = *pos;
    uint32_t c = u[i];
    size_t extra = 0;
    if (c >= 0xF0) {
        c &= 0x07;
        extra = 3;
    } else if (c >= 0xE0) {
        c &= 0x0F;
        extra = 2;
    } else if (c >= 0xC0) {
        c &= 0x1F;
        extra = 1;
    }
    i += 1;
    for (size_t k = 0; k < extra && i < n; ++k) {
        c = (c << 6) | (u[i] & 0x3F);
        i += 1;
    }
    *pos = i;
    return c;
}

#endif
