/* nutex-biber, a C port of Biber 2.21 for NuTeX: Artistic License 2.0 (LICENSE), with the notices in NOTICE.
 * Ported from Biber 2.21's lib/Biber/LaTeX/Recode.pm. */
/* Biber::LaTeX::Recode of Biber 2.21: see biber_recode.h. Each step below quotes the Perl substitution it reproduces.
 * Strings are UTF-8 and positions are byte offsets at character boundaries; "character" means a code point, as in Perl. */
#include "biber_recode.h"

#include "biber_str.h"
#include "biber_uni.h"
#include "biber_xalloc.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/* src/biber_recodetab.c */
typedef struct {
    const char *from;
    const char *to;
    unsigned char flags; /* 1: preferred, 2: raw */
} BrecTabMap;

typedef struct {
    const char *type;
    const char *sets;
    const BrecTabMap *maps;
    size_t count;
} BrecTabSection;

extern const BrecTabSection brec_tab_sections[];
extern const size_t brec_tab_section_count;
extern const char *const brec_tab_decode_exclude[];
extern const size_t brec_tab_decode_exclude_count;
extern const char *const brec_tab_encode_exclude[];
extern const size_t brec_tab_encode_exclude_count;

/* The types of Recode.pm's @types, in its order. */
typedef enum {
    BREC_LETTERS,
    BREC_DIACRITICS,
    BREC_PUNCTUATION,
    BREC_SYMBOLS,
    BREC_NEGATEDSYMBOLS,
    BREC_SUPERSCRIPTS,
    BREC_CMDSUPERSCRIPTS,
    BREC_DINGS,
    BREC_GREEK,
    BREC_TYPE_COUNT
} BrecType;

static const char *const brec_type_names[BREC_TYPE_COUNT] = {
    "letters", "diacritics", "punctuation", "symbols", "negatedsymbols", "superscripts", "cmdsuperscripts", "dings",
    "greek"
};

typedef struct {
    char *key;
    size_t key_n;       /* bytes */
    size_t key_chars;   /* characters */
    char *value;
    size_t value_n;
} BrecPair;

/* A Perl hash of key => value, kept in insertion order, and its regular expression's alternation order. */
typedef struct {
    BrecPair *pairs;
    size_t count;
    size_t capacity;
    bool exists;        /* the type has an entry in $remap_d/$remap_e (a section of it was in the set) */
} BrecMapSet;

struct BrecSets {
    BrecMapSet decode[BREC_TYPE_COUNT];
    BrecMapSet encode[BREC_TYPE_COUNT];
    BrecMapSet encode_raw;   /* $remap_e_raw: the keys only */
    bool encode_null;        /* $set_e eq 'null' */
};

static char *brec_nfd(const char *s, size_t *out_n) {
    return bu_nfd(s, strlen(s), out_n);
}

static size_t brec_char_count(const char *s, size_t n) {
    size_t count = 0;
    size_t pos = 0;
    while (pos < n) {
        bu_decode(s, n, &pos);
        count += 1;
    }
    return count;
}

static BrecPair *brec_find(BrecMapSet *m, const char *key, size_t key_n) {
    for (size_t i = 0; i < m->count; ++i) {
        if (m->pairs[i].key_n == key_n && memcmp(m->pairs[i].key, key, key_n) == 0) {
            return &m->pairs[i];
        }
    }
    return NULL;
}

/* $m->{NFD(key)} = NFD(value) */
static void brec_store(BrecMapSet *m, const char *key, const char *value) {
    size_t key_n = 0;
    char *k = brec_nfd(key, &key_n);
    size_t value_n = 0;
    char *v = brec_nfd(value, &value_n);
    BrecPair *old = brec_find(m, k, key_n);
    if (old != NULL) {
        free(k);
        free(old->value);
        old->value = v;
        old->value_n = value_n;
        return;
    }
    m->pairs = xgrow(m->pairs, &m->capacity, m->count + 1, sizeof *m->pairs, 16);
    BrecPair *p = &m->pairs[m->count];
    p->key = k;
    p->key_n = key_n;
    p->key_chars = brec_char_count(k, key_n);
    p->value = v;
    p->value_n = value_n;
    m->count += 1;
}

/* delete $m->{NFD(key)} */
static void brec_delete(BrecMapSet *m, const char *key) {
    size_t key_n = 0;
    char *k = brec_nfd(key, &key_n);
    for (size_t i = 0; i < m->count; ++i) {
        if (m->pairs[i].key_n == key_n && memcmp(m->pairs[i].key, k, key_n) == 0) {
            free(m->pairs[i].key);
            free(m->pairs[i].value);
            memmove(&m->pairs[i], &m->pairs[i + 1], (m->count - i - 1) * sizeof *m->pairs);
            m->count -= 1;
            break;
        }
    }
    free(k);
}

static void brec_map_free(BrecMapSet *m) {
    for (size_t i = 0; i < m->count; ++i) {
        free(m->pairs[i].key);
        free(m->pairs[i].value);
    }
    free(m->pairs);
    memset(m, 0, sizeof *m);
}

/* `first {$set eq $_} split(/\s*,\s* /, $maps->getAttribute('set'))` */
static bool brec_section_has_set(const char *sets, const char *set) {
    size_t set_n = strlen(set);
    const char *p = sets;
    while (true) {
        const char *end = strchr(p, ',');
        size_t len = 0;
        if (end == NULL) {
            len = strlen(p);
        } else {
            len = (size_t)(end - p);
        }
        /* split's separator takes the spaces around each comma; leading spaces of the first field and trailing ones
         * of the last stay */
        size_t a = 0;
        size_t b = len;
        if (p != sets) {
            while (a < b && (p[a] == ' ' || p[a] == '\t' || p[a] == '\n' || p[a] == '\r' || p[a] == '\f')) {
                a += 1;
            }
        }
        if (end != NULL) {
            while (b > a && (p[b - 1] == ' ' || p[b - 1] == '\t' || p[b - 1] == '\n' || p[b - 1] == '\r' ||
                             p[b - 1] == '\f')) {
                b -= 1;
            }
        }
        if (b - a == set_n && memcmp(p + a, set, set_n) == 0) {
            return true;
        }
        if (end == NULL) {
            return false;
        }
        p = end + 1;
    }
}

static int brec_type_of(const char *name) {
    for (int t = 0; t < BREC_TYPE_COUNT; ++t) {
        if (strcmp(brec_type_names[t], name) == 0) {
            return t;
        }
    }
    return -1;
}

/* Perl's `sort {length($b) <=> length($a)}` (stable; ties keep the hash's order, which cannot matter here since two keys
 * of the same length cannot both match at one place). */
static int brec_compare_length_desc(const void *a, const void *b) {
    const BrecPair *x = a;
    const BrecPair *y = b;
    if (x->key_chars > y->key_chars) {
        return -1;
    }
    if (x->key_chars < y->key_chars) {
        return 1;
    }
    return 0;
}

/* Perl's `sort keys`: code point order (UTF-8 byte order is the same). */
static int brec_compare_string(const void *a, const void *b) {
    const BrecPair *x = a;
    const BrecPair *y = b;
    size_t n = x->key_n;
    if (y->key_n < n) {
        n = y->key_n;
    }
    int c = memcmp(x->key, y->key, n);
    if (c != 0) {
        return c;
    }
    if (x->key_n < y->key_n) {
        return -1;
    }
    if (x->key_n > y->key_n) {
        return 1;
    }
    return 0;
}

/* A stable sort (insertion sort over pointers would do; the maps are small). */
static void brec_stable_sort(BrecPair *pairs, size_t count, int (*compare)(const void *, const void *)) {
    for (size_t i = 1; i < count; ++i) {
        BrecPair item = pairs[i];
        size_t j = i;
        while (j > 0 && compare(&pairs[j - 1], &item) > 0) {
            pairs[j] = pairs[j - 1];
            j -= 1;
        }
        pairs[j] = item;
    }
}

BrecSets *brec_sets_new(const char *decode_set, const char *encode_set) {
    BrecSets *sets = xcalloc(1, sizeof *sets);
    sets->encode_null = strcmp(encode_set, "null") == 0;
    /* the decode set */
    for (int t = 0; t < BREC_TYPE_COUNT; ++t) {
        BrecMapSet *m = &sets->decode[t];
        for (size_t s = 0; s < brec_tab_section_count; ++s) {
            const BrecTabSection *section = &brec_tab_sections[s];
            if (brec_type_of(section->type) != t) {
                continue;
            }
            if (!brec_section_has_set(section->sets, decode_set)) {
                continue;
            }
            m->exists = true;
            for (size_t i = 0; i < section->count; ++i) {
                brec_store(m, section->maps[i].from, section->maps[i].to);
            }
        }
        for (size_t i = 0; i < brec_tab_decode_exclude_count; ++i) {
            brec_delete(m, brec_tab_decode_exclude[i]);
        }
        brec_stable_sort(m->pairs, m->count, brec_compare_length_desc);
    }
    /* the encode set */
    for (int t = 0; t < BREC_TYPE_COUNT; ++t) {
        BrecMapSet *m = &sets->encode[t];
        for (size_t s = 0; s < brec_tab_section_count; ++s) {
            const BrecTabSection *section = &brec_tab_sections[s];
            if (brec_type_of(section->type) != t) {
                continue;
            }
            if (!brec_section_has_set(section->sets, encode_set)) {
                continue;
            }
            m->exists = true;
            for (size_t i = 0; i < section->count; ++i) {
                brec_store(m, section->maps[i].to, section->maps[i].from);
            }
            for (size_t i = 0; i < section->count; ++i) {
                if ((section->maps[i].flags & 1) != 0) {
                    brec_store(m, section->maps[i].to, section->maps[i].from);
                }
            }
            for (size_t i = 0; i < section->count; ++i) {
                if ((section->maps[i].flags & 2) != 0) {
                    brec_store(&sets->encode_raw, section->maps[i].to, "1");
                }
            }
        }
        for (size_t i = 0; i < brec_tab_encode_exclude_count; ++i) {
            brec_delete(m, brec_tab_encode_exclude[i]);
        }
        brec_stable_sort(m->pairs, m->count, brec_compare_string);
    }
    return sets;
}

void brec_sets_free(BrecSets *sets) {
    if (sets == NULL) {
        return;
    }
    for (int t = 0; t < BREC_TYPE_COUNT; ++t) {
        brec_map_free(&sets->decode[t]);
        brec_map_free(&sets->encode[t]);
    }
    brec_map_free(&sets->encode_raw);
    free(sets);
}

/* ---------------------------------------------------------------------------------------------------------------------
 * Character helpers over a UTF-8 string */

typedef struct {
    const char *s;
    size_t n;
} BrecText;

/* The character at pos (pos < n) and the position after it. */
static uint32_t brec_at(const BrecText *t, size_t pos, size_t *next) {
    size_t p = pos;
    uint32_t cp = bu_decode(t->s, t->n, &p);
    if (next != NULL) {
        *next = p;
    }
    return cp;
}

/* The start of the character before pos (pos > 0). */
static size_t brec_before(const BrecText *t, size_t pos) {
    size_t p = pos - 1;
    while (p > 0 && ((unsigned char)t->s[p] & 0xC0) == 0x80) {
        p -= 1;
    }
    return p;
}

static bool brec_has(const BrecText *t, size_t pos, const char *literal, size_t literal_n) {
    return pos + literal_n <= t->n && memcmp(t->s + pos, literal, literal_n) == 0;
}

static bool brec_ascii_letter(uint32_t c) {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
}

/* \b at pos: the characters on either side differ in \w-ness (the ends count as non-word). */
static bool brec_word_boundary(const BrecText *t, size_t pos) {
    bool before = false;
    bool after = false;
    if (pos > 0) {
        before = bu_is_word(brec_at(t, brec_before(t, pos), NULL));
    }
    if (pos < t->n) {
        after = bu_is_word(brec_at(t, pos, NULL));
    }
    return before != after;
}

/* \s* from pos: the position after the run. */
static size_t brec_skip_spaces(const BrecText *t, size_t pos) {
    while (pos < t->n) {
        size_t next = 0;
        uint32_t c = brec_at(t, pos, &next);
        if (!bu_is_space(c)) {
            break;
        }
        pos = next;
    }
    return pos;
}

/* \pM* from pos */
static size_t brec_skip_marks(const BrecText *t, size_t pos) {
    while (pos < t->n) {
        size_t next = 0;
        uint32_t c = brec_at(t, pos, &next);
        if (!bu_is_mark(c)) {
            break;
        }
        pos = next;
    }
    return pos;
}

/* \pL\pM* at pos: the end, or 0 when there is no letter (a match is never empty, so 0 is free). */
static size_t brec_letter_marks(const BrecText *t, size_t pos) {
    if (pos >= t->n) {
        return 0;
    }
    size_t next = 0;
    uint32_t c = brec_at(t, pos, &next);
    if (!bu_is_letter(c)) {
        return 0;
    }
    return brec_skip_marks(t, next);
}

/* \X at pos (pos < n) */
static size_t brec_grapheme_end(const BrecText *t, size_t pos) {
    return bu_perl_gcb_end(t->s, t->n, pos);
}

static bool brec_key_at(const BrecText *t, size_t pos, const BrecPair *p) {
    return brec_has(t, pos, p->key, p->key_n);
}

static void brec_add_range(BStr *out, const BrecText *t, size_t from, size_t to) {
    bstr_add(out, t->s + from, to - from);
}

/* A substitution's result replaces the text. */
static void brec_replace(BStr *text, BStr *out) {
    bstr_free(text);
    *text = *out;
    memset(out, 0, sizeof *out);
}

/* ---------------------------------------------------------------------------------------------------------------------
 * latex_decode */

/* The value of a numeric literal as Perl compiles it in "chr(...)" (s///ee): *ok false for a literal Perl refuses (a digit
 * that is not ASCII, or 8 and 9 in an octal literal), where the eval fails and the substitution inserts nothing. *big when
 * the value passes U+10FFFF. */
static uint64_t brec_literal_value(const char *digits, size_t n, int base, bool *ok, bool *big) {
    uint64_t v = 0;
    *ok = true;
    *big = false;
    for (size_t i = 0; i < n; ++i) {
        unsigned char c = (unsigned char)digits[i];
        unsigned d = 0;
        if (c >= '0' && c <= '9') {
            d = c - '0';
        } else if (c >= 'a' && c <= 'f') {
            d = c - 'a' + 10;
        } else if (c >= 'A' && c <= 'F') {
            d = c - 'A' + 10;
        } else {
            *ok = false;
            return 0;
        }
        if (d >= (unsigned)base) {
            *ok = false;
            return 0;
        }
        if (v > 0x10FFFF) {
            *big = true;
            continue;
        }
        v = v * (uint64_t)base + d;
    }
    if (v > 0x10FFFF) {
        *big = true;
    }
    return v;
}

/* The three \char substitutions:
 *   s/\\char"(\p{ASCII_Hex_Digit}+)/"chr(0x$1)"/gee;
 *   s/\\char'(\d+)/"chr(0$1)"/gee;
 *   s/\\char(\d+)/"chr($1)"/gee;
 * \d is Unicode's Nd; Perl compiles "chr(0123)" as octal (a decimal literal with a leading zero). */
static bool brec_decode_char(BStr *text, int kind, const char **error) {
    BrecText t = {bstr_cstr(text), text->length};
    BStr out = {0};
    size_t pos = 0;
    const char *prefix = "\\char\"";
    if (kind == 1) {
        prefix = "\\char'";
    }
    if (kind == 2) {
        prefix = "\\char";
    }
    size_t prefix_n = strlen(prefix);
    while (pos < t.n) {
        if (brec_has(&t, pos, prefix, prefix_n)) {
            size_t q = pos + prefix_n;
            size_t start = q;
            bool ascii_only = true;
            while (q < t.n) {
                size_t next = 0;
                uint32_t c = brec_at(&t, q, &next);
                bool take = false;
                if (kind == 0) {
                    take = bu_is_hex_digit(c);
                } else {
                    take = bu_is_digit(c);
                    if (c > 0x7F) {
                        ascii_only = false;
                    }
                }
                if (!take) {
                    break;
                }
                q = next;
            }
            if (q > start) {
                bool ok = ascii_only;
                bool big = false;
                uint64_t v = 0;
                if (ok) {
                    const char *digits = t.s + start;
                    size_t digits_n = q - start;
                    if (kind == 0) {
                        v = brec_literal_value(digits, digits_n, 16, &ok, &big);
                    } else if (kind == 1) {
                        v = brec_literal_value(digits, digits_n, 8, &ok, &big);
                    } else if (digits_n > 1 && digits[0] == '0') {
                        v = brec_literal_value(digits, digits_n, 8, &ok, &big);
                    } else {
                        v = brec_literal_value(digits, digits_n, 10, &ok, &big);
                    }
                }
                if (big) {
                    bstr_free(&out);
                    *error = "latex_decode: a \\char beyond U+10FFFF is not supported";
                    return false;
                }
                if (ok) {
                    bstr_add_cp(&out, (uint32_t)v);
                }
                pos = q;
                continue;
            }
        }
        size_t next = 0;
        brec_at(&t, pos, &next);
        brec_add_range(&out, &t, pos, next);
        pos = next;
    }
    brec_replace(text, &out);
    return true;
}

/* s/(\\[a-zA-Z]+)\\(\s+)/$1\{\}$2/g */
static void brec_decode_control_space(BStr *text) {
    BrecText t = {bstr_cstr(text), text->length};
    BStr out = {0};
    size_t pos = 0;
    while (pos < t.n) {
        if (t.s[pos] == '\\') {
            size_t q = pos + 1;
            while (q < t.n && brec_ascii_letter((unsigned char)t.s[q])) {
                q += 1;
            }
            if (q > pos + 1 && q < t.n && t.s[q] == '\\') {
                size_t spaces = brec_skip_spaces(&t, q + 1);
                if (spaces > q + 1) {
                    brec_add_range(&out, &t, pos, q);
                    bstr_adds(&out, "{}");
                    brec_add_range(&out, &t, q + 1, spaces);
                    pos = spaces;
                    continue;
                }
            }
        }
        size_t next = 0;
        brec_at(&t, pos, &next);
        brec_add_range(&out, &t, pos, next);
        pos = next;
    }
    brec_replace(text, &out);
}

/* s/([^{]\\\w)([;,.:%])/$1\{\}$2/g */
static void brec_decode_control_punct(BStr *text) {
    BrecText t = {bstr_cstr(text), text->length};
    BStr out = {0};
    size_t pos = 0;
    while (pos < t.n) {
        size_t first_end = 0;
        uint32_t first = brec_at(&t, pos, &first_end);
        if (first != '{' && first_end < t.n && t.s[first_end] == '\\' && first_end + 1 < t.n) {
            size_t word_end = 0;
            uint32_t w = brec_at(&t, first_end + 1, &word_end);
            if (bu_is_word(w) && word_end < t.n && strchr(";,.:%", t.s[word_end]) != NULL && t.s[word_end] != 0) {
                brec_add_range(&out, &t, pos, word_end);
                bstr_adds(&out, "{}");
                bstr_addc(&out, t.s[word_end]);
                pos = word_end + 1;
                continue;
            }
        }
        brec_add_range(&out, &t, pos, first_end);
        pos = first_end;
    }
    brec_replace(text, &out);
}

typedef enum {
    BREC_AFTER_LETTERS,      /* (?:\{\}|\s+|\b) */
    BREC_AFTER_SYMBOLS       /* (?: \{\}|\s+|\b) */
} BrecAfter;

/* The end of what follows a macro name for the letters, punctuation, symbols and greek patterns, or 0 when nothing fits. */
static size_t brec_after_macro(const BrecText *t, size_t pos, BrecAfter after) {
    if (after == BREC_AFTER_LETTERS && brec_has(t, pos, "{}", 2)) {
        return pos + 2;
    }
    if (after == BREC_AFTER_SYMBOLS && brec_has(t, pos, " {}", 3)) {
        return pos + 3;
    }
    size_t spaces = brec_skip_spaces(t, pos);
    if (spaces > pos) {
        return spaces;
    }
    if (brec_word_boundary(t, pos)) {
        return pos;
    }
    return 0;
}

/* s/\\($re)(?:\{\}|\s+|\b)/$map->{$1}/ge (letters) and s/\\($re)(?: \{\}|\s+|\b)/$map->{$1}/ge (punctuation,
 * symbols, greek). The alternation tries the macros longest first. */
static void brec_decode_macros(BStr *text, const BrecMapSet *m, BrecAfter after) {
    BrecText t = {bstr_cstr(text), text->length};
    BStr out = {0};
    size_t pos = 0;
    while (pos < t.n) {
        if (t.s[pos] == '\\') {
            bool done = false;
            for (size_t k = 0; k < m->count; ++k) {
                const BrecPair *p = &m->pairs[k];
                if (!brec_key_at(&t, pos + 1, p)) {
                    continue;
                }
                size_t end = brec_after_macro(&t, pos + 1 + p->key_n, after);
                if (end == 0) {
                    continue;
                }
                bstr_add(&out, p->value, p->value_n);
                pos = end;
                done = true;
                break;
            }
            if (done) {
                continue;
            }
        }
        size_t next = 0;
        brec_at(&t, pos, &next);
        brec_add_range(&out, &t, pos, next);
        pos = next;
    }
    brec_replace(text, &out);
}

/* s/PREFIX($re)SUFFIX/$map->{$1}/ge for negatedsymbols (\\not\\ ... ), superscripts (\\textsuperscript\{ ... \}) and
 * cmdsuperscripts (\\textsuperscript\{\\ ... \}). */
static void brec_decode_wrapped(BStr *text, const BrecMapSet *m, const char *prefix, const char *suffix) {
    BrecText t = {bstr_cstr(text), text->length};
    BStr out = {0};
    size_t prefix_n = strlen(prefix);
    size_t suffix_n = strlen(suffix);
    size_t pos = 0;
    while (pos < t.n) {
        if (brec_has(&t, pos, prefix, prefix_n)) {
            bool done = false;
            for (size_t k = 0; k < m->count; ++k) {
                const BrecPair *p = &m->pairs[k];
                size_t q = pos + prefix_n;
                if (!brec_key_at(&t, q, p)) {
                    continue;
                }
                q += p->key_n;
                if (!brec_has(&t, q, suffix, suffix_n)) {
                    continue;
                }
                bstr_add(&out, p->value, p->value_n);
                pos = q + suffix_n;
                done = true;
                break;
            }
            if (done) {
                continue;
            }
        }
        size_t next = 0;
        brec_at(&t, pos, &next);
        brec_add_range(&out, &t, pos, next);
        pos = next;
    }
    brec_replace(text, &out);
}

/* s/\\ding\{([2-9AF][0-9A-F])\}/$map->{$1}/ge: a code without a map gives "" (undef in the replacement). */
static void brec_decode_dings(BStr *text, const BrecMapSet *m) {
    BrecText t = {bstr_cstr(text), text->length};
    BStr out = {0};
    size_t pos = 0;
    while (pos < t.n) {
        if (brec_has(&t, pos, "\\ding{", 6) && pos + 9 <= t.n && t.s[pos + 8] == '}') {
            char a = t.s[pos + 6];
            char b = t.s[pos + 7];
            bool first = (a >= '2' && a <= '9') || a == 'A' || a == 'F';
            bool second = (b >= '0' && b <= '9') || (b >= 'A' && b <= 'F');
            if (first && second) {
                for (size_t k = 0; k < m->count; ++k) {
                    const BrecPair *p = &m->pairs[k];
                    if (p->key_n == 2 && p->key[0] == a && p->key[1] == b) {
                        bstr_add(&out, p->value, p->value_n);
                        break;
                    }
                }
                pos += 9;
                continue;
            }
        }
        size_t next = 0;
        brec_at(&t, pos, &next);
        brec_add_range(&out, &t, pos, next);
        pos = next;
    }
    brec_replace(text, &out);
}

/* Whether the text before pos ends with "\" followed by one of the macros: the variable-length lookbehind of
 * (?!(?=(?'a'[\s\S]*))(?'b'\\$re(?=\k'a'\z)|(?<=(?=x^|(?&b))[\s\S]))). */
static bool brec_preceded_by_macro(const BrecText *t, size_t pos, const BrecMapSet *m) {
    for (size_t k = 0; k < m->count; ++k) {
        const BrecPair *p = &m->pairs[k];
        if (pos >= p->key_n + 1 && t->s[pos - p->key_n - 1] == '\\' &&
            memcmp(t->s + pos - p->key_n, p->key, p->key_n) == 0) {
            return true;
        }
    }
    return false;
}

/* s/(?!VLB(\\$re))\{(\X)\}/\x{f}$3\x{e}/g */
static void brec_decode_protect(BStr *text, const BrecMapSet *m) {
    BrecText t = {bstr_cstr(text), text->length};
    BStr out = {0};
    size_t pos = 0;
    while (pos < t.n) {
        if (t.s[pos] == '{' && pos + 1 < t.n && !brec_preceded_by_macro(&t, pos, m)) {
            size_t end = brec_grapheme_end(&t, pos + 1);
            if (end < t.n && t.s[end] == '}') {
                bstr_addc(&out, 0x0F);
                brec_add_range(&out, &t, pos + 1, end);
                bstr_addc(&out, 0x0E);
                pos = end + 1;
                continue;
            }
        }
        size_t next = 0;
        brec_at(&t, pos, &next);
        brec_add_range(&out, &t, pos, next);
        pos = next;
    }
    brec_replace(text, &out);
}

/* s/(\{?)\\($re)\s*\{(\pL\pM*)\}(\}?)/$bracemap->{$1} . $3 . $map->{$2} . $bracemap->{$4}/ge */
static void brec_decode_braced_accents(BStr *text, const BrecMapSet *m) {
    BrecText t = {bstr_cstr(text), text->length};
    BStr out = {0};
    size_t pos = 0;
    while (pos < t.n) {
        bool brace = t.s[pos] == '{';
        size_t slash = pos;
        if (brace) {
            slash = pos + 1;
        }
        if (slash < t.n && t.s[slash] == '\\') {
            bool done = false;
            for (size_t k = 0; k < m->count; ++k) {
                const BrecPair *p = &m->pairs[k];
                if (!brec_key_at(&t, slash + 1, p)) {
                    continue;
                }
                size_t q = brec_skip_spaces(&t, slash + 1 + p->key_n);
                if (q >= t.n || t.s[q] != '{') {
                    continue;
                }
                size_t letter = q + 1;
                size_t letter_end = brec_letter_marks(&t, letter);
                if (letter_end == 0 || letter_end >= t.n || t.s[letter_end] != '}') {
                    continue;
                }
                size_t end = letter_end + 1;
                bool closing = end < t.n && t.s[end] == '}';
                if (brace) {
                    bstr_addc(&out, 0x1F);
                }
                brec_add_range(&out, &t, letter, letter_end);
                bstr_add(&out, p->value, p->value_n);
                if (closing) {
                    bstr_addc(&out, 0x1E);
                    end += 1;
                }
                pos = end;
                done = true;
                break;
            }
            if (done) {
                continue;
            }
        }
        size_t next = 0;
        brec_at(&t, pos, &next);
        brec_add_range(&out, &t, pos, next);
        pos = next;
    }
    brec_replace(text, &out);
}

/* s/(\{)(\pL\pM*)(\})/$bracemap->{$1} . $2 . $bracemap->{$3}/ge */
static void brec_decode_braced_letters(BStr *text) {
    BrecText t = {bstr_cstr(text), text->length};
    BStr out = {0};
    size_t pos = 0;
    while (pos < t.n) {
        if (t.s[pos] == '{') {
            size_t end = brec_letter_marks(&t, pos + 1);
            if (end != 0 && end < t.n && t.s[end] == '}') {
                bstr_addc(&out, 0x1F);
                brec_add_range(&out, &t, pos + 1, end);
                bstr_addc(&out, 0x1E);
                pos = end + 1;
                continue;
            }
        }
        size_t next = 0;
        brec_at(&t, pos, &next);
        brec_add_range(&out, &t, pos, next);
        pos = next;
    }
    brec_replace(text, &out);
}

/* s/\\($re)(\s*)((?(?{$1 !~ m:[A-Za-z]$:})\pL|(?(?{$2})\pL|[^A-Za-z]))\pM*)/$3 . $map->{$1}/gxe
 * A macro not ending in an ASCII letter (\') takes any letter; one ending in a letter (\c) takes a letter after spaces, or
 * else any character but an ASCII letter. The spaces are dropped. \s* gives back spaces when what follows them fails. */
static void brec_decode_accents(BStr *text, const BrecMapSet *m) {
    BrecText t = {bstr_cstr(text), text->length};
    BStr out = {0};
    size_t pos = 0;
    while (pos < t.n) {
        if (t.s[pos] == '\\') {
            bool done = false;
            for (size_t k = 0; k < m->count && !done; ++k) {
                const BrecPair *p = &m->pairs[k];
                if (!brec_key_at(&t, pos + 1, p)) {
                    continue;
                }
                bool ends_with_letter = brec_ascii_letter((unsigned char)p->key[p->key_n - 1]);
                size_t after_key = pos + 1 + p->key_n;
                /* the space positions \s* can stop at, longest first */
                size_t stops[64];
                size_t stop_count = 0;
                size_t q = after_key;
                stops[stop_count] = q;
                stop_count += 1;
                size_t extra_spaces = 0;
                while (q < t.n) {
                    size_t next = 0;
                    uint32_t c = brec_at(&t, q, &next);
                    if (!bu_is_space(c)) {
                        break;
                    }
                    q = next;
                    if (stop_count < 64) {
                        stops[stop_count] = q;
                        stop_count += 1;
                    } else {
                        extra_spaces += 1;
                    }
                }
                /* past 64 spaces only the longest run and the shorter ones kept matter: a letter after all of them,
                 * or with no space a non-letter; the intermediate counts only differ in that the character tried is a
                 * space, which no branch but [^A-Za-z] with no space takes */
                if (extra_spaces > 0) {
                    stops[stop_count - 1] = q;
                }
                for (size_t s = stop_count; s > 0 && !done; --s) {
                    size_t at = stops[s - 1];
                    bool spaces = at > after_key;
                    if (at >= t.n) {
                        continue;
                    }
                    size_t next = 0;
                    uint32_t c = brec_at(&t, at, &next);
                    bool fits = false;
                    if (!ends_with_letter) {
                        fits = bu_is_letter(c);
                    } else if (spaces) {
                        fits = bu_is_letter(c);
                    } else {
                        fits = !brec_ascii_letter(c);
                    }
                    if (!fits) {
                        continue;
                    }
                    size_t end = brec_skip_marks(&t, next);
                    brec_add_range(&out, &t, at, end);
                    bstr_add(&out, p->value, p->value_n);
                    pos = end;
                    done = true;
                }
            }
            if (done) {
                continue;
            }
        }
        size_t next = 0;
        brec_at(&t, pos, &next);
        brec_add_range(&out, &t, pos, next);
        pos = next;
    }
    brec_replace(text, &out);
}

/* Whether the text before pos ends with a match of \\\pL+(?:\{[^{]+\})* (the lookbehind of the brace elimination). */
static bool brec_preceded_by_command(const BrecText *t, size_t pos) {
    size_t p = pos;
    while (p > 0 && t->s[p - 1] == '}') {
        /* a group {[^{]+}: its "{" is the last one before the closing brace */
        size_t close = p - 1;
        size_t open = close;
        bool found = false;
        while (open > 0) {
            open -= 1;
            if (t->s[open] == '{') {
                found = true;
                break;
            }
        }
        if (!found || open + 1 >= close) {
            break;
        }
        p = open;
    }
    /* \\\pL+ ending at p, or (when no group fitted) at pos */
    size_t q = p;
    size_t letters = 0;
    while (q > 0) {
        size_t before = brec_before(t, q);
        if (!bu_is_letter(brec_at(t, before, NULL))) {
            break;
        }
        q = before;
        letters += 1;
    }
    return letters > 0 && q > 0 && t->s[q - 1] == '\\';
}

/* s/(?!VLB(\\\pL+(?:\{[^{]+\})*))[{\x{1f}](\X)[}\x{1e}]/$3/g */
static void brec_decode_unbrace(BStr *text) {
    BrecText t = {bstr_cstr(text), text->length};
    BStr out = {0};
    size_t pos = 0;
    while (pos < t.n) {
        if ((t.s[pos] == '{' || t.s[pos] == 0x1F) && pos + 1 < t.n && !brec_preceded_by_command(&t, pos)) {
            size_t end = brec_grapheme_end(&t, pos + 1);
            if (end < t.n && (t.s[end] == '}' || t.s[end] == 0x1E)) {
                brec_add_range(&out, &t, pos + 1, end);
                pos = end + 1;
                continue;
            }
        }
        size_t next = 0;
        brec_at(&t, pos, &next);
        brec_add_range(&out, &t, pos, next);
        pos = next;
    }
    brec_replace(text, &out);
}

/* The four tr-like substitutions back to braces, and s/ı́/í/g (U+0131 U+0301 to U+00ED). */
static void brec_decode_finish(BStr *text) {
    BrecText t = {bstr_cstr(text), text->length};
    BStr out = {0};
    size_t pos = 0;
    while (pos < t.n) {
        unsigned char c = (unsigned char)t.s[pos];
        if (c == 0x1F || c == 0x0F) {
            bstr_addc(&out, '{');
            pos += 1;
            continue;
        }
        if (c == 0x1E || c == 0x0E) {
            bstr_addc(&out, '}');
            pos += 1;
            continue;
        }
        bstr_addc(&out, (char)c);
        pos += 1;
    }
    brec_replace(text, &out);
    BrecText u = {bstr_cstr(text), text->length};
    BStr out2 = {0};
    pos = 0;
    while (pos < u.n) {
        if (brec_has(&u, pos, "\xC4\xB1\xCC\x81", 4)) {
            bstr_adds(&out2, "\xC3\xAD");
            pos += 4;
            continue;
        }
        bstr_addc(&out2, u.s[pos]);
        pos += 1;
    }
    brec_replace(text, &out2);
}

char *brec_latex_decode(const BrecSets *sets, const char *s, size_t n, size_t *out_n, const char **error) {
    *error = NULL;
    BStr text = {0};
    bstr_add(&text, s, n);
    for (int kind = 0; kind < 3; ++kind) {
        if (!brec_decode_char(&text, kind, error)) {
            bstr_free(&text);
            return NULL;
        }
    }
    brec_decode_control_space(&text);
    brec_decode_control_punct(&text);
    static const BrecType order[9] = {BREC_GREEK, BREC_DINGS, BREC_PUNCTUATION, BREC_SYMBOLS, BREC_NEGATEDSYMBOLS,
                                      BREC_SUPERSCRIPTS, BREC_CMDSUPERSCRIPTS, BREC_LETTERS, BREC_DIACRITICS};
    for (int i = 0; i < 9; ++i) {
        BrecType type = order[i];
        const BrecMapSet *m = &sets->decode[type];
        if (!m->exists || m->count == 0) {
            /* next unless $re */
            continue;
        }
        switch (type) {
        case BREC_NEGATEDSYMBOLS:
            brec_decode_wrapped(&text, m, "\\not\\", "");
            break;
        case BREC_SUPERSCRIPTS:
            brec_decode_wrapped(&text, m, "\\textsuperscript{", "}");
            break;
        case BREC_CMDSUPERSCRIPTS:
            brec_decode_wrapped(&text, m, "\\textsuperscript{\\", "}");
            break;
        case BREC_DINGS:
            brec_decode_dings(&text, m);
            break;
        case BREC_LETTERS:
            brec_decode_macros(&text, m, BREC_AFTER_LETTERS);
            break;
        case BREC_PUNCTUATION:
        case BREC_SYMBOLS:
        case BREC_GREEK:
            brec_decode_macros(&text, m, BREC_AFTER_SYMBOLS);
            break;
        case BREC_DIACRITICS:
            brec_decode_protect(&text, m);
            brec_decode_braced_accents(&text, m);
            brec_decode_braced_letters(&text);
            brec_decode_accents(&text, m);
            break;
        case BREC_TYPE_COUNT:
            break;
        }
    }
    brec_decode_unbrace(&text);
    brec_decode_finish(&text);
    char *result = bu_nfd(bstr_cstr(&text), text.length, out_n);
    bstr_free(&text);
    return result;
}

/* ---------------------------------------------------------------------------------------------------------------------
 * latex_encode */

/* The first key (in sorted order) that is at pos, or NULL. */
static const BrecPair *brec_first_key(const BrecText *t, size_t pos, const BrecMapSet *m) {
    for (size_t k = 0; k < m->count; ++k) {
        if (brec_key_at(t, pos, &m->pairs[k])) {
            return &m->pairs[k];
        }
    }
    return NULL;
}

static bool brec_is_raw(const BrecSets *sets, const BrecPair *p) {
    const BrecMapSet *raw = &sets->encode_raw;
    for (size_t i = 0; i < raw->count; ++i) {
        if (raw->pairs[i].key_n == p->key_n && memcmp(raw->pairs[i].key, p->key, p->key_n) == 0) {
            return true;
        }
    }
    return false;
}

typedef enum {
    BREC_ENC_NEGATED,
    BREC_ENC_SUPERSCRIPT,
    BREC_ENC_CMDSUPERSCRIPT,
    BREC_ENC_DING,
    BREC_ENC_LETTER,
    BREC_ENC_WRAP
} BrecEncodeForm;

/* s/($re)/REPLACEMENT/ge */
static void brec_encode_simple(BStr *text, const BrecSets *sets, const BrecMapSet *m, BrecEncodeForm form) {
    BrecText t = {bstr_cstr(text), text->length};
    BStr out = {0};
    size_t pos = 0;
    while (pos < t.n) {
        const BrecPair *p = brec_first_key(&t, pos, m);
        if (p != NULL) {
            switch (form) {
            case BREC_ENC_NEGATED:
                bstr_adds(&out, "{$\\not\\");
                bstr_add(&out, p->value, p->value_n);
                bstr_adds(&out, "$}");
                break;
            case BREC_ENC_SUPERSCRIPT:
                bstr_adds(&out, "\\textsuperscript{");
                bstr_add(&out, p->value, p->value_n);
                bstr_adds(&out, "}");
                break;
            case BREC_ENC_CMDSUPERSCRIPT:
                bstr_adds(&out, "\\textsuperscript{\\");
                bstr_add(&out, p->value, p->value_n);
                bstr_adds(&out, "}");
                break;
            case BREC_ENC_DING:
                bstr_adds(&out, "\\ding{");
                bstr_add(&out, p->value, p->value_n);
                bstr_adds(&out, "}");
                break;
            case BREC_ENC_LETTER: {
                bool raw = brec_is_raw(sets, p);
                if (!raw) {
                    bstr_addc(&out, '\\');
                }
                bstr_add(&out, p->value, p->value_n);
                if (!raw) {
                    bstr_adds(&out, "{}");
                }
                break;
            }
            case BREC_ENC_WRAP: {
                /* _wrap() */
                bool text_like = (p->value_n >= 4 && memcmp(p->value, "text", 4) == 0) ||
                                 (p->value_n >= 4 && memcmp(p->value, "guil", 4) == 0);
                if (text_like) {
                    bstr_addc(&out, '\\');
                    bstr_add(&out, p->value, p->value_n);
                    bstr_adds(&out, "{}");
                } else if (brec_is_raw(sets, p)) {
                    bstr_add(&out, p->value, p->value_n);
                } else {
                    bstr_adds(&out, "{$\\");
                    bstr_add(&out, p->value, p->value_n);
                    bstr_adds(&out, "$}");
                }
                break;
            }
            }
            pos += p->key_n;
            continue;
        }
        size_t next = 0;
        brec_at(&t, pos, &next);
        brec_add_range(&out, &t, pos, next);
        pos = next;
    }
    brec_replace(text, &out);
}

static void brec_add_accent(BStr *out, const BrecPair *p) {
    bstr_addc(out, '\\');
    bstr_add(out, p->value, p->value_n);
}

/* The six substitutions of the diacritics:
 *   s/i($re)/"\\" . $map->{$1} . '{\i}'/ge;
 *   s/\{(\pL\pM*)\}($re)/"\\" . $map->{$2} . "{$1}"/ge;
 *   s/(\pL\pM*)($re)/"\\" . $map->{$2} . "{$1}"/ge;
 *   s/(\PM)($re)($re)($re)/.../gex; s/(\PM)($re)($re)/.../gex; s/(\PM)($re)/.../gex; */
static void brec_encode_diacritics(BStr *text, const BrecMapSet *m) {
    /* i($re) */
    {
        BrecText t = {bstr_cstr(text), text->length};
        BStr out = {0};
        size_t pos = 0;
        while (pos < t.n) {
            if (t.s[pos] == 'i') {
                const BrecPair *p = brec_first_key(&t, pos + 1, m);
                if (p != NULL) {
                    brec_add_accent(&out, p);
                    bstr_adds(&out, "{\\i}");
                    pos += 1 + p->key_n;
                    continue;
                }
            }
            size_t next = 0;
            brec_at(&t, pos, &next);
            brec_add_range(&out, &t, pos, next);
            pos = next;
        }
        brec_replace(text, &out);
    }
    /* \{(\pL\pM*)\}($re): the marks cannot give back (a "}" must follow them) */
    {
        BrecText t = {bstr_cstr(text), text->length};
        BStr out = {0};
        size_t pos = 0;
        while (pos < t.n) {
            if (t.s[pos] == '{') {
                size_t end = brec_letter_marks(&t, pos + 1);
                if (end != 0 && end < t.n && t.s[end] == '}') {
                    const BrecPair *p = brec_first_key(&t, end + 1, m);
                    if (p != NULL) {
                        brec_add_accent(&out, p);
                        bstr_addc(&out, '{');
                        brec_add_range(&out, &t, pos + 1, end);
                        bstr_addc(&out, '}');
                        pos = end + 1 + p->key_n;
                        continue;
                    }
                }
            }
            size_t next = 0;
            brec_at(&t, pos, &next);
            brec_add_range(&out, &t, pos, next);
            pos = next;
        }
        brec_replace(text, &out);
    }
    /* (\pL\pM*)($re): \pM* gives back marks one by one until a key follows */
    {
        BrecText t = {bstr_cstr(text), text->length};
        BStr out = {0};
        size_t pos = 0;
        while (pos < t.n) {
            size_t letter_next = 0;
            uint32_t c = brec_at(&t, pos, &letter_next);
            if (bu_is_letter(c)) {
                size_t ends[256];
                size_t count = 0;
                size_t q = letter_next;
                ends[count] = q;
                count += 1;
                while (q < t.n && count < 256) {
                    size_t next = 0;
                    uint32_t mark = brec_at(&t, q, &next);
                    if (!bu_is_mark(mark)) {
                        break;
                    }
                    q = next;
                    ends[count] = q;
                    count += 1;
                }
                bool done = false;
                for (size_t k = count; k > 0; --k) {
                    const BrecPair *p = brec_first_key(&t, ends[k - 1], m);
                    if (p != NULL) {
                        brec_add_accent(&out, p);
                        bstr_addc(&out, '{');
                        brec_add_range(&out, &t, pos, ends[k - 1]);
                        bstr_addc(&out, '}');
                        pos = ends[k - 1] + p->key_n;
                        done = true;
                        break;
                    }
                }
                if (done) {
                    continue;
                }
            }
            brec_add_range(&out, &t, pos, letter_next);
            pos = letter_next;
        }
        brec_replace(text, &out);
    }
    /* (\PM)($re){3}, then {2}, then {1} */
    for (int depth = 3; depth >= 1; --depth) {
        BrecText t = {bstr_cstr(text), text->length};
        BStr out = {0};
        size_t pos = 0;
        while (pos < t.n) {
            size_t base_end = 0;
            uint32_t c = brec_at(&t, pos, &base_end);
            if (!bu_is_mark(c)) {
                const BrecPair *keys[3] = {NULL, NULL, NULL};
                size_t q = base_end;
                bool ok = true;
                for (int i = 0; i < depth; ++i) {
                    keys[i] = brec_first_key(&t, q, m);
                    if (keys[i] == NULL) {
                        ok = false;
                        break;
                    }
                    q += keys[i]->key_n;
                }
                if (ok) {
                    for (int i = depth - 1; i >= 0; --i) {
                        brec_add_accent(&out, keys[i]);
                        bstr_addc(&out, '{');
                    }
                    brec_add_range(&out, &t, pos, base_end);
                    for (int i = 0; i < depth; ++i) {
                        bstr_addc(&out, '}');
                    }
                    pos = q;
                    continue;
                }
            }
            brec_add_range(&out, &t, pos, base_end);
            pos = base_end;
        }
        brec_replace(text, &out);
    }
}

char *brec_latex_encode(const BrecSets *sets, const char *s, size_t n, size_t *out_n) {
    BStr text = {0};
    bstr_add(&text, s, n);
    if (!sets->encode_null) {
        static const BrecType order[9] = {BREC_GREEK, BREC_DINGS, BREC_NEGATEDSYMBOLS, BREC_SUPERSCRIPTS,
                                          BREC_CMDSUPERSCRIPTS, BREC_DIACRITICS, BREC_LETTERS, BREC_PUNCTUATION,
                                          BREC_SYMBOLS};
        for (int i = 0; i < 9; ++i) {
            BrecType type = order[i];
            const BrecMapSet *m = &sets->encode[type];
            if (!m->exists || m->count == 0) {
                continue;
            }
            switch (type) {
            case BREC_NEGATEDSYMBOLS:
                brec_encode_simple(&text, sets, m, BREC_ENC_NEGATED);
                break;
            case BREC_SUPERSCRIPTS:
                brec_encode_simple(&text, sets, m, BREC_ENC_SUPERSCRIPT);
                break;
            case BREC_CMDSUPERSCRIPTS:
                brec_encode_simple(&text, sets, m, BREC_ENC_CMDSUPERSCRIPT);
                break;
            case BREC_DINGS:
                brec_encode_simple(&text, sets, m, BREC_ENC_DING);
                break;
            case BREC_LETTERS:
                brec_encode_simple(&text, sets, m, BREC_ENC_LETTER);
                break;
            case BREC_PUNCTUATION:
            case BREC_SYMBOLS:
            case BREC_GREEK:
                brec_encode_simple(&text, sets, m, BREC_ENC_WRAP);
                break;
            case BREC_DIACRITICS:
                brec_encode_diacritics(&text, m);
                break;
            case BREC_TYPE_COUNT:
                break;
            }
        }
    }
    *out_n = text.length;
    return bstr_take(&text);
}
