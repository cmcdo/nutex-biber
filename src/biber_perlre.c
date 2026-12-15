/* nutex-biber, a C port of Biber 2.21 for NuTeX: Artistic License 2.0 (LICENSE), with the notices in NOTICE.
 * This file: written for nutex-biber (Perl's regular-expression operators as Biber 2.21 uses them). */
/* Perl's regular-expression operators for the Biber port (the pl_match .. pl_split of biber_perl.h), on the regex engine of
 * biber_regex. Compiled patterns are kept in a bounded cache keyed by their text and modifiers. */
#include "biber_perl.h"
#include "biber_regex.h"
#include "biber_str.h"

#include <stdlib.h>
#include <string.h>

/* ---- the cache of compiled patterns ----
 * Patterns come from Biber's own code and from the .bcf (sourcemaps, nosort, noinit, ...): a few hundred at most in a run.
 * The table is bounded all the same: when it is full it is emptied and filled again. A BRe is immutable once compiled. */
enum {
    PERLRE_CACHE_SLOTS = 2048,   /* a power of two */
    PERLRE_CACHE_LIMIT = 1024    /* entries kept before the cache is emptied (half the slots, for short probes) */
};

typedef struct {
    char *pattern;          /* NULL: an empty slot */
    size_t length;
    unsigned flags;
    uint64_t hash;
    BRe *re;
} PerlreEntry;

static PerlreEntry perlre_cache[PERLRE_CACHE_SLOTS];
static size_t perlre_cache_count = 0;

static uint64_t perlre_hash(const char *pattern, size_t length, unsigned flags) {
    uint64_t h = 1469598103934665603ull;
    for (size_t i = 0; i < length; ++i) {
        h ^= (unsigned char)pattern[i];
        h *= 1099511628211ull;
    }
    h ^= flags;
    h *= 1099511628211ull;
    return h;
}

static void perlre_cache_clear(void) {
    for (size_t i = 0; i < PERLRE_CACHE_SLOTS; ++i) {
        if (perlre_cache[i].pattern != NULL) {
            free(perlre_cache[i].pattern);
            bre_free(perlre_cache[i].re);
            perlre_cache[i].pattern = NULL;
            perlre_cache[i].re = NULL;
        }
    }
    perlre_cache_count = 0;
}

/* Ends the run for a pattern that does not compile or a match that fails: what the engine does not implement is an explicit
 * not-implemented error; anything else is Perl's die. */
static void perlre_error(const char *pattern, size_t length, const char *message) __attribute__((noreturn));
static void perlre_error(const char *pattern, size_t length, const char *message) {
    PV *shown = pv_strn(pattern, length);
    if (strstr(message, "not implemented") != NULL) {
        PV *feature = pv_fmt("the regular expression /%s/: %s", pv_s(shown), message);
        pl_not_implemented(pv_s(feature));
    }
    pl_die("Utils.pm:0", "Regular expression /%s/: %s", pv_s(shown), message);
}

/* The modifiers of `flags` as bre_compile's flags; "g" is read by the caller. */
static unsigned perlre_flags(const char *flags, bool *global) {
    unsigned result = 0;
    *global = false;
    for (const char *f = flags; *f != 0; ++f) {
        switch (*f) {
        case 'i':
            result |= BRE_I;
            break;
        case 'm':
            result |= BRE_M;
            break;
        case 's':
            result |= BRE_S;
            break;
        case 'x':
            result |= BRE_X;
            break;
        case 'g':
            *global = true;
            break;
        default:
            pl_die("Utils.pm:0", "Unknown regular-expression modifier '%c' in '%s'", *f, flags);
        }
    }
    return result;
}

static const BRe *perlre_compile(const char *pattern, size_t length, unsigned flags) {
    uint64_t h = perlre_hash(pattern, length, flags);
    size_t slot = (size_t)(h & (PERLRE_CACHE_SLOTS - 1));
    while (perlre_cache[slot].pattern != NULL) {
        PerlreEntry *e = &perlre_cache[slot];
        if (e->hash == h && e->flags == flags && e->length == length && memcmp(e->pattern, pattern, length) == 0) {
            return e->re;
        }
        slot = (slot + 1) & (PERLRE_CACHE_SLOTS - 1);
    }
    char error[512];
    error[0] = 0;
    BRe *re = bre_compile(pattern, length, flags, error, sizeof error);
    if (re == NULL) {
        perlre_error(pattern, length, error);
    }
    if (perlre_cache_count >= PERLRE_CACHE_LIMIT) {
        perlre_cache_clear();
        slot = (size_t)(h & (PERLRE_CACHE_SLOTS - 1));
    }
    char *copy = malloc(length + 1);
    if (copy == NULL) {
        bre_free(re);
        pl_die("Utils.pm:0", "out of memory caching a regular expression");
    }
    memcpy(copy, pattern, length);
    copy[length] = 0;
    PerlreEntry *e = &perlre_cache[slot];
    e->pattern = copy;
    e->length = length;
    e->flags = flags;
    e->hash = h;
    e->re = re;
    perlre_cache_count += 1;
    return re;
}

/* bre_match, ending the run on an engine error (the step budget, ill-formed UTF-8). */
static bool perlre_match(const BRe *re, const char *pattern, size_t pattern_length, PV *subject, size_t start,
                         BReMatch *m) {
    char error[512];
    error[0] = 0;
    int r = bre_match(re, pv_s(subject), pv_len(subject), start, m, error, sizeof error);
    if (r < 0) {
        bre_match_free(m);
        perlre_error(pattern, pattern_length, error);
    }
    return r == 1;
}

/* For a loop of matches in one subject: the subject is checked once (perlre_check), each match then found without checking it
 * again (perlre_match_next), which would make the loop quadratic in the subject's length. */
static void perlre_check(const BRe *re, const char *pattern, size_t pattern_length, PV *subject) {
    char error[512];
    error[0] = 0;
    if (!bre_subject_ok(re, pv_s(subject), pv_len(subject), error, sizeof error)) {
        perlre_error(pattern, pattern_length, error);
    }
}

static bool perlre_match_next(const BRe *re, const char *pattern, size_t pattern_length, PV *subject, size_t start,
                              BReMatch *m) {
    char error[512];
    error[0] = 0;
    int r = bre_match_checked(re, pv_s(subject), pv_len(subject), start, m, error, sizeof error);
    if (r < 0) {
        bre_match_free(m);
        perlre_error(pattern, pattern_length, error);
    }
    return r == 1;
}

static PV *perlre_span(PV *subject, BReSpan span) {
    if (span.start == BRE_UNSET) {
        return pv_undef();
    }
    return pv_strn(pv_s(subject) + span.start, span.end - span.start);
}

/* ---- m// ---- */

static bool perlre_test(PV *subject, const char *pattern, size_t length, const char *flags) {
    bool global = false;
    unsigned f = perlre_flags(flags, &global);
    const BRe *re = perlre_compile(pattern, length, f);
    BReMatch m;
    memset(&m, 0, sizeof m);
    /* m//g in a boolean test without pos(): the first match decides, as for m// */
    bool found = perlre_match(re, pattern, length, subject, 0, &m);
    bre_match_free(&m);
    return found;
}

bool pl_match(PV *subject, const char *pattern, const char *flags) {
    return perlre_test(subject, pattern, strlen(pattern), flags);
}

bool pl_match_pv(PV *subject, PV *pattern, const char *flags) {
    return perlre_test(subject, pv_s(pattern), pv_len(pattern), flags);
}

static PV *perlre_captures(PV *subject, const char *pattern, size_t length, const char *flags) {
    bool global = false;
    unsigned f = perlre_flags(flags, &global);
    const BRe *re = perlre_compile(pattern, length, f);
    if (global) {
        BReSpan *spans = NULL;
        size_t count = 0;
        char error[512];
        error[0] = 0;
        if (!bre_match_all(re, pv_s(subject), pv_len(subject), &spans, &count, error, sizeof error)) {
            free(spans);
            perlre_error(pattern, length, error);
        }
        if (count == 0) {
            free(spans);
            return NULL;
        }
        PV *list = pv_array();
        for (size_t i = 0; i < count; ++i) {
            pv_push(list, perlre_span(subject, spans[i]));
        }
        free(spans);
        return list;
    }
    BReMatch m;
    memset(&m, 0, sizeof m);
    if (!perlre_match(re, pattern, length, subject, 0, &m)) {
        bre_match_free(&m);
        return NULL;
    }
    PV *list = pv_array();
    for (size_t i = 0; i < m.count; ++i) {
        pv_push(list, perlre_span(subject, m.spans[i]));
    }
    bre_match_free(&m);
    return list;
}

PV *pl_match_captures(PV *subject, const char *pattern, const char *flags) {
    return perlre_captures(subject, pattern, strlen(pattern), flags);
}

PV *pl_match_captures_pv(PV *subject, PV *pattern, const char *flags) {
    return perlre_captures(subject, pv_s(pattern), pv_len(pattern), flags);
}

/* `while ($subject =~ m/$pattern/g) { ($-[0], $+[0]) }`: the offsets in characters of each match. After an empty match, the
 * next must not be empty at the same place; the search then moves on by a character. */
static size_t perlre_char_count(const char *s, size_t from, size_t to) {
    size_t count = 0;
    for (size_t i = from; i < to; ++i) {
        if (((unsigned char)s[i] & 0xC0) != 0x80) {
            count += 1;
        }
    }
    return count;
}

static size_t perlre_next_char(const char *s, size_t n, size_t pos);

PV *pl_match_offsets_pv(PV *subject, PV *pattern, const char *flags) {
    bool global = false;
    unsigned f = perlre_flags(flags, &global);
    const BRe *re = perlre_compile(pv_s(pattern), pv_len(pattern), f);
    PV *offsets = pv_array();
    const char *s = pv_s(subject);
    size_t n = pv_len(subject);
    size_t search = 0;
    bool last_empty_here = false;
    size_t last_end = 0;
    size_t chars_before = 0;
    size_t counted_to = 0;
    BReMatch m;
    memset(&m, 0, sizeof m);
    perlre_check(re, pv_s(pattern), pv_len(pattern), subject);
    while (search <= n) {
        bool found = perlre_match_next(re, pv_s(pattern), pv_len(pattern), subject, search, &m);
        if (!found) {
            break;
        }
        size_t start = m.spans[0].start;
        size_t end = m.spans[0].end;
        if (start == end && last_empty_here && start == last_end) {
            if (search >= n) {
                break;
            }
            search = perlre_next_char(s, n, search);
            continue;
        }
        chars_before += perlre_char_count(s, counted_to, start);
        counted_to = start;
        size_t start_chars = chars_before;
        size_t end_chars = start_chars + perlre_char_count(s, start, end);
        PV *pair = pv_array();
        pv_push(pair, pv_int((long long)start_chars));
        pv_push(pair, pv_int((long long)end_chars));
        pv_push(offsets, pair);
        last_end = end;
        last_empty_here = (start == end);
        search = end;
        if (!global) {
            break;
        }
    }
    bre_match_free(&m);
    return offsets;
}

/* ---- quotemeta ----
 * Perl's rules for a string with Unicode semantics: an ASCII character other than [A-Za-z0-9_] is quoted; beyond ASCII, a
 * character is quoted when it is Pattern_Syntax, Pattern_White_Space, White_Space, Default_Ignorable_Code_Point or a
 * control (perlfunc quotemeta). The ranges are Unicode's (stable properties). */
typedef struct {
    uint32_t first;
    uint32_t last;
} PerlreRange;

static const PerlreRange perlre_quoted_ranges[] = {
    {0x0080, 0x009F}, {0x00A0, 0x00A7}, {0x00A9, 0x00A9}, {0x00AB, 0x00AE}, {0x00B0, 0x00B1}, {0x00B6, 0x00B6},
    {0x00BB, 0x00BB}, {0x00BF, 0x00BF}, {0x00D7, 0x00D7}, {0x00F7, 0x00F7}, {0x034F, 0x034F}, {0x061C, 0x061C},
    {0x115F, 0x1160}, {0x1680, 0x1680}, {0x17B4, 0x17B5}, {0x180B, 0x180F}, {0x2000, 0x203E}, {0x2041, 0x2053},
    {0x2055, 0x206F}, {0x2190, 0x245F}, {0x2500, 0x2775}, {0x2794, 0x2BFF}, {0x2E00, 0x2E7F}, {0x3000, 0x3003},
    {0x3008, 0x3020}, {0x3030, 0x3030}, {0x3164, 0x3164}, {0xFD3E, 0xFD3F}, {0xFE00, 0xFE0F}, {0xFE45, 0xFE46},
    {0xFEFF, 0xFEFF}, {0xFFA0, 0xFFA0}, {0xFFF0, 0xFFF8}, {0x1BCA0, 0x1BCA3}, {0x1D173, 0x1D17A}, {0xE0000, 0xE0FFF}
};

static bool perlre_quoted(uint32_t cp) {
    if (cp < 0x80) {
        bool word = (cp >= 'a' && cp <= 'z') || (cp >= 'A' && cp <= 'Z') || (cp >= '0' && cp <= '9') || cp == '_';
        return !word;
    }
    for (size_t i = 0; i < sizeof perlre_quoted_ranges / sizeof perlre_quoted_ranges[0]; ++i) {
        if (cp >= perlre_quoted_ranges[i].first && cp <= perlre_quoted_ranges[i].last) {
            return true;
        }
    }
    return false;
}

PV *pl_quotemeta(PV *s) {
    const char *text = pv_s(s);
    size_t n = pv_len(s);
    BStr out = {0};
    size_t pos = 0;
    while (pos < n) {
        size_t start = pos;
        uint32_t cp = bstr_next_cp(text, n, &pos);
        if (perlre_quoted(cp)) {
            bstr_addc(&out, '\\');
        }
        bstr_add(&out, text + start, pos - start);
    }
    PV *result = pv_strn(bstr_cstr(&out), out.length);
    bstr_free(&out);
    return result;
}

/* ---- s/// ----
 * Both forms run on bre_substitute, which evaluates a Perl double-quoted string after each match. A replacement template
 * ($1, ${1}, $&, \\ \$ \n \t) means the same in a double-quoted string, once its double quotes and @ signs are escaped. */

static PV *perlre_substitute(PV *subject, const char *pattern, size_t pattern_length, const char *replacement,
                             size_t replacement_length, const char *flags, size_t *count) {
    bool global = false;
    unsigned f = perlre_flags(flags, &global);
    const BRe *re = perlre_compile(pattern, pattern_length, f);
    BStr out = {0};
    size_t substitutions = 0;
    char error[512];
    error[0] = 0;
    bool ok = bre_substitute(re, pv_s(subject), pv_len(subject), replacement, replacement_length, global, &out,
                             &substitutions, error, sizeof error);
    if (!ok) {
        bstr_free(&out);
        perlre_error(pattern, pattern_length, error);
    }
    if (count != NULL) {
        *count = substitutions;
    }
    if (substitutions == 0) {
        bstr_free(&out);
        return subject;
    }
    PV *result = pv_strn(bstr_cstr(&out), out.length);
    bstr_free(&out);
    return result;
}

static PV *perlre_template(const char *replacement, size_t length) {
    BStr quoted = {0};
    for (size_t i = 0; i < length; ++i) {
        char c = replacement[i];
        if (c == '\\' && i + 1 < length) {
            bstr_addc(&quoted, c);
            bstr_addc(&quoted, replacement[i + 1]);
            i += 1;
            continue;
        }
        if (c == '"' || c == '@') {
            bstr_addc(&quoted, '\\');
        }
        bstr_addc(&quoted, c);
    }
    PV *result = pv_strn(bstr_cstr(&quoted), quoted.length);
    bstr_free(&quoted);
    return result;
}

PV *pl_subst(PV *subject, const char *pattern, const char *replacement, const char *flags, size_t *count) {
    PV *quoted = perlre_template(replacement, strlen(replacement));
    return perlre_substitute(subject, pattern, strlen(pattern), pv_s(quoted), pv_len(quoted), flags, count);
}

PV *pl_subst_pv(PV *subject, PV *pattern, PV *replacement, const char *flags, size_t *count) {
    PV *quoted = perlre_template(pv_s(replacement), pv_len(replacement));
    return perlre_substitute(subject, pv_s(pattern), pv_len(pattern), pv_s(quoted), pv_len(quoted), flags, count);
}

PV *pl_subst_ee(PV *subject, PV *pattern, PV *replacement, const char *flags, size_t *count) {
    return perlre_substitute(subject, pv_s(pattern), pv_len(pattern), pv_s(replacement), pv_len(replacement), flags,
                             count);
}

/* ---- split ----
 * pp_split's loop: each match must end past the place the search starts (its minend of 1), so an empty match there is
 * refused and the search moves on by a character; the fields between matches and the groups of each match are pushed; the
 * rest of the string is the last field; with limit 0 the trailing empty fields go. With a positive limit, at most limit
 * fields. An empty string gives no fields. */

static size_t perlre_next_char(const char *s, size_t n, size_t pos) {
    size_t next = pos + 1;
    while (next < n && ((unsigned char)s[next] & 0xC0) == 0x80) {
        next += 1;
    }
    return next;
}

static PV *perlre_split(const char *pattern, size_t length, const char *flags, PV *subject, long limit) {
    bool global = false;
    unsigned f = perlre_flags(flags, &global);
    const BRe *re = perlre_compile(pattern, length, f);
    PV *fields = pv_array();
    const char *s = pv_s(subject);
    size_t n = pv_len(subject);
    if (n == 0) {
        return fields;
    }
    size_t field_start = 0;
    size_t search = 0;
    long remaining = limit;
    BReMatch m;
    memset(&m, 0, sizeof m);
    perlre_check(re, pattern, length, subject);
    while (search < n) {
        if (limit > 0) {
            remaining -= 1;
            if (remaining <= 0) {
                break;
            }
        }
        bool found = perlre_match_next(re, pattern, length, subject, search, &m);
        if (!found) {
            break;
        }
        if (m.spans[0].end <= field_start) {
            /* an empty match where the field starts: look again from the next character */
            size_t retry = perlre_next_char(s, n, field_start);
            if (retry >= n) {
                break;
            }
            found = perlre_match_next(re, pattern, length, subject, retry, &m);
            if (!found) {
                break;
            }
        }
        pv_push(fields, pv_strn(s + field_start, m.spans[0].start - field_start));
        for (size_t g = 1; g < m.count; ++g) {
            pv_push(fields, perlre_span(subject, m.spans[g]));
        }
        field_start = m.spans[0].end;
        search = field_start;
    }
    bre_match_free(&m);
    pv_push(fields, pv_strn(s + field_start, n - field_start));
    if (limit == 0) {
        while (pv_count(fields) > 0 && pv_len(pv_last(fields)) == 0) {
            pv_pop(fields);
        }
    }
    return fields;
}

PV *pl_split(const char *pattern, const char *flags, PV *subject, long limit) {
    return perlre_split(pattern, strlen(pattern), flags, subject, limit);
}

PV *pl_split_pv(PV *pattern, const char *flags, PV *subject, long limit) {
    return perlre_split(pv_s(pattern), pv_len(pattern), flags, subject, limit);
}
