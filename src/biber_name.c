/* nutex-biber, a C port of Biber 2.21 for NuTeX: Artistic License 2.0 (LICENSE), with the notices in NOTICE.
 * Ported from Biber 2.21's lib/Biber/Input/file/bibtex.pm and libbtparse 0.89 (Text::BibTeX 0.89, Gregory P. Ward). */
/* Names as Biber 2.21 parses them (biber_name.h). The Perl and the C of libbtparse that this follows are quoted or named
 * in the comments; their quirks are kept on purpose, each with a comment. */
#include "biber_name.h"

#include "biber_name_btlower.h"
#include "biber_str.h"
#include "biber_uni.h"
#include "biber_xalloc.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- results ---- */

static void bname_message(BNameResult *r, size_t *capacity, BNameMessageKind kind, const char *text) {
    r->messages = xgrow(r->messages, capacity, r->message_count + 1, sizeof(BNameMessage), 4);
    r->messages[r->message_count].kind = kind;
    r->messages[r->message_count].text = xstrdup(text);
    r->message_count += 1;
}

void bname_result_free(BNameResult *r) {
    for (size_t i = 0; i < r->part_count; ++i) {
        free(r->parts[i].string);
        for (size_t k = 0; k < r->parts[i].initial_count; ++k) {
            free(r->parts[i].initials[k]);
        }
        free(r->parts[i].initials);
    }
    free(r->parts);
    free(r->hashid);
    for (size_t i = 0; i < r->option_count; ++i) {
        free(r->options[i].name);
        free(r->options[i].value);
    }
    free(r->options);
    for (size_t i = 0; i < r->message_count; ++i) {
        free(r->messages[i].text);
    }
    free(r->messages);
    memset(r, 0, sizeof(*r));
}

/* A list of strings (initials). */
typedef struct {
    char **items;
    size_t count;
    size_t capacity;
} BNameList;

static void bname_list_push(BNameList *l, char *item) {
    l->items = xgrow(l->items, &l->capacity, l->count + 1, sizeof(char *), 8);
    l->items[l->count] = item;
    l->count += 1;
}

static void bname_list_free(BNameList *l) {
    for (size_t i = 0; i < l->count; ++i) {
        free(l->items[i]);
    }
    free(l->items);
    memset(l, 0, sizeof(*l));
}

/* ---- characters ---- */

/* Perl's truth of a string: false for "" and "0". */
static bool bname_true(const char *s) {
    return s != NULL && s[0] != 0 && strcmp(s, "0") != 0;
}

/* The start of the character before byte `pos` (pos > 0). */
static size_t bname_prev(const char *s, size_t pos) {
    size_t p = pos - 1;
    while (p > 0 && ((uint8_t)s[p] & 0xC0) == 0x80) {
        p -= 1;
    }
    return p;
}

static uint32_t bname_cp_at(const char *s, size_t n, size_t pos) {
    size_t q = pos;
    return bu_decode(s, n, &q);
}

static size_t bname_char_count(const char *s, size_t n) {
    size_t count = 0;
    size_t pos = 0;
    while (pos < n) {
        bu_decode(s, n, &pos);
        count += 1;
    }
    return count;
}

/* ---- Biber::Utils: remove_outer, has_outer ---- */

/* remove_outer: Text::Balanced::extract_bracketed($str, '{}') must take the whole string (a '{' first, backslash-escaped
 * characters skipped, braces balanced to the very end), then s/^{(\X+)}$/$1/ removes the outer pair when something is
 * inside. Returns the flag and sets *out (malloc'd) to the string, stripped or not. */
static bool bname_remove_outer(const char *str, char **out) {
    size_t n = strlen(str);
    bool balanced = false;
    if (n > 0 && str[0] == '{') {
        size_t depth = 1;
        size_t pos = 1;
        while (pos < n) {
            if (str[pos] == '\\' && pos + 1 < n) {
                /* m/\G\\./gcs: the escaped character, whole */
                size_t q = pos + 1;
                bu_decode(str, n, &q);
                pos = q;
                continue;
            }
            if (str[pos] == '{') {
                depth += 1;
            } else if (str[pos] == '}') {
                depth -= 1;
                if (depth == 0) {
                    pos += 1;
                    break;
                }
            }
            pos += 1;
        }
        if (depth == 0 && pos == n) {
            balanced = true;
        }
    }
    if (balanced && n >= 3) {
        /* \X+ between the braces: at least one character (a lone {} is kept) */
        *out = xstrndup(str + 1, n - 2);
        return true;
    }
    *out = xstrdup(str);
    return false;
}

/* has_outer: false when m/}\s*{/ matches anywhere, else m/^{\X+}$/. */
static bool bname_has_outer(const char *str) {
    size_t n = strlen(str);
    size_t pos = 0;
    while (pos < n) {
        if (str[pos] == '}') {
            size_t q = pos + 1;
            while (q < n) {
                size_t r = q;
                uint32_t cp = bu_decode(str, n, &r);
                if (!bu_is_space(cp)) {
                    break;
                }
                q = r;
            }
            if (q < n && str[q] == '{') {
                return false;
            }
        }
        pos += 1;
    }
    if (n < 3 || str[0] != '{' || str[n - 1] != '}') {
        return false;
    }
    return bname_char_count(str, n) >= 3;
}

/* ---- Biber::Utils::strip_noinit (with the default noinit option) ---- */

char *bname_strip_noinit_default(const char *string) {
    /* return '' unless $string; */
    if (!bname_true(string)) {
        return xstrdup("");
    }
    size_t n = strlen(string);
    /* s/\b\p{Ll}{2}\p{Pd}(?=\S)//gxms, then s/[\x{2bf}\x{2018}]//gxms */
    BStr a = {0};
    size_t pos = 0;
    bool previous_word = false;   /* \b: the character before is \w (none before the start) */
    while (pos < n) {
        size_t p1 = pos;
        uint32_t c1 = bu_decode(string, n, &p1);
        if (!previous_word && bu_is_lower(c1) && p1 < n) {
            size_t p2 = p1;
            uint32_t c2 = bu_decode(string, n, &p2);
            if (bu_is_lower(c2) && p2 < n) {
                size_t p3 = p2;
                uint32_t c3 = bu_decode(string, n, &p3);
                if (bu_general_category(c3) == BU_GC_PD && p3 < n) {
                    uint32_t c4 = bname_cp_at(string, n, p3);
                    if (!bu_is_space(c4)) {
                        /* removed; the next match starts after it, and \b looks at the dash before it */
                        pos = p3;
                        previous_word = bu_is_word(c3);
                        continue;
                    }
                }
            }
        }
        bstr_add(&a, string + pos, p1 - pos);
        previous_word = bu_is_word(c1);
        pos = p1;
    }
    BStr b = {0};
    pos = 0;
    while (pos < a.length) {
        size_t q = pos;
        uint32_t cp = bu_decode(bstr_cstr(&a), a.length, &q);
        if (cp != 0x2BF && cp != 0x2018) {
            bstr_add(&b, bstr_cstr(&a) + pos, q - pos);
        }
        pos = q;
    }
    bstr_free(&a);
    /* s{\\[A-Za-z]+\s*(\{([^\}]*)?\})?}{defined($2)?$2:q{}}eg: a macro of ASCII letters, the white space after it, and
     * an argument in braces (up to the first '}'), replaced by the argument's text */
    const char *s = bstr_cstr(&b);
    n = b.length;
    BStr c = {0};
    pos = 0;
    while (pos < n) {
        if (s[pos] == '\\' && pos + 1 < n &&
            ((s[pos + 1] >= 'A' && s[pos + 1] <= 'Z') || (s[pos + 1] >= 'a' && s[pos + 1] <= 'z'))) {
            size_t q = pos + 1;
            while (q < n && ((s[q] >= 'A' && s[q] <= 'Z') || (s[q] >= 'a' && s[q] <= 'z'))) {
                q += 1;
            }
            while (q < n) {
                size_t r = q;
                uint32_t cp = bu_decode(s, n, &r);
                if (!bu_is_space(cp)) {
                    break;
                }
                q = r;
            }
            if (q < n && s[q] == '{') {
                const char *close = memchr(s + q + 1, '}', n - q - 1);
                if (close != NULL) {
                    bstr_add(&c, s + q + 1, (size_t)(close - (s + q + 1)));
                    pos = (size_t)(close - s) + 1;
                    continue;
                }
            }
            pos = q;
            continue;
        }
        bstr_addc(&c, s[pos]);
        pos += 1;
    }
    bstr_free(&b);
    /* s/^\{\}$//: the special case where only braces are left */
    if (strcmp(bstr_cstr(&c), "{}") == 0 || strcmp(bstr_cstr(&c), "{}\n") == 0) {
        bstr_free(&c);
        return xstrdup("");
    }
    return bstr_take(&c);
}

static char *bname_strip_noinit(const BNameConfig *config, const char *string) {
    if (config->strip_noinit != NULL) {
        return config->strip_noinit(config->ctx, string);
    }
    return bname_strip_noinit_default(string);
}

/* ---- Biber::Utils::gen_initials ---- */

static void bname_gen_initials(char **strings, size_t count, BNameList *out, int depth);

static void bname_gen_initial(const char *str, BNameList *out, int depth) {
    size_t n = strlen(str);
    /* $str !~ m/^\{.+\}$/ and $str =~ m/[^{]\p{Dash}[^}]/ */
    bool wrapped = false;
    if (n >= 3 && str[0] == '{' && str[n - 1] == '}' && memchr(str + 1, '\n', n - 2) == NULL) {
        wrapped = true;
    }
    bool hyphenated = false;
    if (!wrapped) {
        size_t pos = 0;
        uint32_t previous = 0;
        bool have_previous = false;
        while (pos < n) {
            size_t q = pos;
            uint32_t cp = bu_decode(str, n, &q);
            if (have_previous && previous != '{' && bu_is_dash(cp) && q < n && str[q] != '}') {
                hyphenated = true;
                break;
            }
            previous = cp;
            have_previous = true;
            pos = q;
        }
    }
    if (hyphenated) {
        /* push @strings_out, join('-', gen_initials(split(/\p{Dash}/, $str))) */
        BNameList pieces = {0};
        size_t pos = 0;
        size_t start = 0;
        while (pos < n) {
            size_t q = pos;
            uint32_t cp = bu_decode(str, n, &q);
            if (bu_is_dash(cp)) {
                bname_list_push(&pieces, xstrndup(str + start, pos - start));
                start = q;
            }
            pos = q;
        }
        bname_list_push(&pieces, xstrndup(str + start, n - start));
        /* split drops trailing empty fields */
        while (pieces.count > 0 && pieces.items[pieces.count - 1][0] == 0) {
            free(pieces.items[pieces.count - 1]);
            pieces.count -= 1;
        }
        BNameList inner = {0};
        bname_gen_initials(pieces.items, pieces.count, &inner, depth + 1);
        BStr joined = {0};
        for (size_t i = 0; i < inner.count; ++i) {
            if (i > 0) {
                bstr_addc(&joined, '-');
            }
            bstr_adds(&joined, inner.items[i]);
        }
        bname_list_push(out, bstr_take(&joined));
        bname_list_free(&inner);
        bname_list_free(&pieces);
        return;
    }
    /* $str =~ s/^\{+//; the first grapheme cluster (Unicode::GCString), or two when it starts with a diacritic */
    size_t skip = 0;
    while (skip < n && str[skip] == '{') {
        skip += 1;
    }
    size_t first_n = 0;
    char *first = bu_gcs_substr(str + skip, n - skip, 0, 1, &first_n);
    if (first_n > 0 && bu_is_diacritic(bname_cp_at(first, first_n, 0))) {
        free(first);
        first = bu_gcs_substr(str + skip, n - skip, 0, 2, &first_n);
    }
    /* copied by its length: the result is not relied on to hold a NUL when empty */
    bname_list_push(out, xstrndup(first, first_n));
    free(first);
}

static void bname_gen_initials(char **strings, size_t count, BNameList *out, int depth) {
    for (size_t i = 0; i < count; ++i) {
        bname_gen_initial(strings[i], out, depth);
    }
}

/* Perl's split: the fields between separator runs, a leading empty field kept, trailing empty fields dropped. `is_sep`
 * decides the separator runs: it returns the end of the run that starts at `pos`, or pos when none starts there. */
typedef size_t (*BNameSeparator)(const char *s, size_t n, size_t pos);

static void bname_split(const char *s, BNameSeparator is_sep, BNameList *out) {
    size_t n = strlen(s);
    size_t pos = 0;
    size_t start = 0;
    while (pos < n) {
        size_t end = is_sep(s, n, pos);
        if (end > pos) {
            bname_list_push(out, xstrndup(s + start, pos - start));
            pos = end;
            start = end;
            continue;
        }
        bu_decode(s, n, &pos);
    }
    bname_list_push(out, xstrndup(s + start, n - start));
    while (out->count > 0 && out->items[out->count - 1][0] == 0) {
        free(out->items[out->count - 1]);
        out->count -= 1;
    }
}

/* [\h~]+(?![^{]*\}): a run of horizontal space or ties not inside braces (no '}' before the next '{'). When the lookahead
 * fails after the whole run, it fails after every part of it too, so only whole runs split. */
static size_t bname_sep_h_tilde(const char *s, size_t n, size_t pos) {
    size_t end = pos;
    while (end < n) {
        size_t q = end;
        uint32_t cp = bu_decode(s, n, &q);
        if (!(bu_is_hspace(cp) || cp == '~')) {
            break;
        }
        end = q;
    }
    if (end == pos) {
        return pos;
    }
    for (size_t k = end; k < n; ++k) {
        if (s[k] == '{') {
            break;
        }
        if (s[k] == '}') {
            return pos;
        }
    }
    return end;
}

/* [\s~]+ */
static size_t bname_sep_s_tilde(const char *s, size_t n, size_t pos) {
    size_t end = pos;
    while (end < n) {
        size_t q = end;
        uint32_t cp = bu_decode(s, n, &q);
        if (!(bu_is_space(cp) || cp == '~')) {
            break;
        }
        end = q;
    }
    return end;
}

/* \s+ */
static size_t bname_sep_s(const char *s, size_t n, size_t pos) {
    size_t end = pos;
    while (end < n) {
        size_t q = end;
        uint32_t cp = bu_decode(s, n, &q);
        if (!bu_is_space(cp)) {
            break;
        }
        end = q;
    }
    return end;
}

/* s/\s+/_/gr */
static char *bname_spaces_to_underscores(const char *s) {
    size_t n = strlen(s);
    BStr out = {0};
    size_t pos = 0;
    while (pos < n) {
        size_t end = bname_sep_s(s, n, pos);
        if (end > pos) {
            bstr_addc(&out, '_');
            pos = end;
            continue;
        }
        size_t q = pos;
        bu_decode(s, n, &q);
        bstr_add(&out, s + pos, q - pos);
        pos = q;
    }
    return bstr_take(&out);
}

/* ---- libbtparse: bt_split_name and bt_format_name ---- */

/* isulower(): the first character is lowercase by btparse's own Unicode 6.2.0 table (biber_name_btlower.h) */
static bool bname_isulower(const char *token) {
    size_t n = strlen(token);
    if (n == 0) {
        return false;
    }
    uint32_t cp = bname_cp_at(token, n, 0);
    size_t count = sizeof(bname_btlower) / sizeof(bname_btlower[0]);
    size_t lo = 0;
    size_t hi = count;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        if (bname_btlower[mid] <= cp) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    return (lo % 2) == 1;
}

typedef struct {
    BNameResult *result;
    size_t *message_capacity;
} BNameLoc;

/* name_warning(): what print_error writes for a name warning from Text::BibTeX::Name->new (no file name, no line, no item
 * number): "warning: <message>". */
static void bname_bt_warning(BNameLoc *loc, const char *message) {
    BStr line = {0};
    bstr_adds(&line, "warning: ");
    bstr_adds(&line, message);
    bname_message(loc->result, loc->message_capacity, BNAME_MSG_BTPARSE, bstr_cstr(&line));
    bstr_free(&line);
}

/* update_depth */
static void bname_update_depth(char c, int *depth, BNameLoc *loc) {
    if (c == '{') {
        *depth += 1;
    } else if (c == '}') {
        if (*depth > 0) {
            *depth -= 1;
        } else {
            bname_bt_warning(loc, "unmatched '}' (ignoring)");
        }
    }
}

static bool bname_c_isspace(char c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\v' || c == '\f' || c == '\r';
}

/* find_commas: rewrites name in place (NUL-terminated) and returns the number of commas (at most 2). The caller has made
 * sure the name does not start with a comma (libbtparse reads an uninitialised flag there and the run aborts). */
static int bname_find_commas(BNameLoc *loc, char *name) {
    enum { MAX_COMMAS = 2 };
    char *i = name;
    char *j = name;
    int depth = 0;
    int num_commas = 0;
    bool warned = false;
    bool last_whitespace = false;
    while (*i) {
        char c = *i;
        i += 1;
        bname_update_depth(c, &depth, loc);
        if (depth == 0 && c == ',') {
            num_commas += 1;
            if (num_commas > MAX_COMMAS) {
                if (!warned) {
                    bname_bt_warning(loc, "too many commas in name (removing extras)");
                    warned = true;
                }
                c = ' ';
            }
            /* the white space before is replaced by the comma; the white space after is dropped */
            if (last_whitespace) {
                if (j > name) {
                    j -= 1;
                }
            } else {
                last_whitespace = true;
            }
        } else if (bname_c_isspace(c)) {
            if (last_whitespace) {
                continue;
            }
            last_whitespace = true;
        } else {
            last_whitespace = false;
        }
        *j = c;
        j += 1;
    }
    *j = 0;
    if (depth) {
        bname_bt_warning(loc, "unmatched '{' (ignoring)");
    }
    /* bt_postprocess_string(name, 1) when warned: option 1 is not BTO_COLLAPSE, so it only drops carriage returns, which
     * Biber's whitespace collapsing has already turned into spaces. */
    if (num_commas == 0) {
        return 0;
    }
    if (j > name && *(j - 1) == ',') {
        bname_bt_warning(loc, "comma(s) at end of name (removing)");
        char *k = j - 1;
        while (k >= name && *k == ',') {
            *k = 0;
            num_commas -= 1;
            if (k == name) {
                break;
            }
            k -= 1;
        }
    }
    if (num_commas > MAX_COMMAS) {
        return MAX_COMMAS;
    }
    return num_commas;
}

typedef struct {
    char **items;      /* tokens: pointers into the name, or NULL for an empty token */
    int count;
} BNameTokens;

/* find_tokens */
static void bname_find_tokens(char *name, int *comma_token, int *comma_count, BNameTokens *tokens, BNameLoc *loc) {
    int len = (int)strlen(name);
    int depth = 0;
    bool in_boundary = true;
    int cur_comma = 0;
    tokens->count = 0;
    tokens->items = NULL;
    if (len == 0) {
        *comma_count = 0;
        return;
    }
    tokens->items = xmalloc(sizeof(char *) * (size_t)len);
    for (int i = 0; i < len; ++i) {
        if (depth == 0 && in_boundary) {
            tokens->items[tokens->count] = name + i;
            tokens->count += 1;
        }
        if (depth == 0 && (name[i] == ' ' || name[i] == ',')) {
            if (name[i] == ',') {
                if (cur_comma < 2) {
                    comma_token[cur_comma] = tokens->count - 1;
                }
                cur_comma += 1;
            }
            if (in_boundary) {
                tokens->items[tokens->count - 1] = NULL;
            }
            name[i] = 0;
            in_boundary = true;
        } else {
            in_boundary = false;
        }
        bname_update_depth(name[i], &depth, loc);
    }
    if (depth) {
        bname_bt_warning(loc, "unmatched '{' (ignoring)");
    }
    *comma_count = cur_comma;
}

/* find_lc_tokens */
static void bname_find_lc_tokens(const BNameTokens *tokens, int *first_lc, int *last_lc) {
    *first_lc = -1;
    *last_lc = -1;
    int i = 0;
    while (i < tokens->count) {
        const char *token = tokens->items[i];
        if (*first_lc == -1 && token != NULL && bname_isulower(token)) {
            *first_lc = i;
            i += 1;
            while (i < tokens->count && tokens->items[i] != NULL && bname_isulower(tokens->items[i])) {
                i += 1;
            }
            *last_lc = i - 1;
        } else {
            i += 1;
        }
    }
}

enum { BN_FIRST, BN_VON, BN_LAST, BN_JR, BN_COUNT };

typedef struct {
    int start[BN_COUNT];
    int length[BN_COUNT];   /* 0: the part is absent */
} BNameSplit;

static void bname_resolve_range(int first, int last, int *start, int *length) {
    int count = last - first + 1;
    if (count <= 0) {
        *start = 0;
        *length = 0;
        return;
    }
    *start = first;
    *length = count;
}

static void bname_split_simple(BNameSplit *split, int count, int first_lc, int last_lc) {
    int end = count - 1;
    int first_t[2];
    int von_t[2];
    int last_t[2];
    if (first_lc > -1) {
        first_t[0] = 0;
        first_t[1] = first_lc - 1;
        if (last_lc == end) {
            last_lc -= 1;   /* keep a last name */
        }
        von_t[0] = first_lc;
        von_t[1] = last_lc;
        last_t[0] = last_lc + 1;
        last_t[1] = end;
    } else {
        von_t[0] = 0;
        von_t[1] = -1;
        first_t[0] = 0;
        first_t[1] = end - 1;
        last_t[0] = end;
        last_t[1] = end;
    }
    bname_resolve_range(first_t[0], first_t[1], &split->start[BN_FIRST], &split->length[BN_FIRST]);
    bname_resolve_range(von_t[0], von_t[1], &split->start[BN_VON], &split->length[BN_VON]);
    bname_resolve_range(last_t[0], last_t[1], &split->start[BN_LAST], &split->length[BN_LAST]);
    split->start[BN_JR] = 0;
    split->length[BN_JR] = 0;
}

static void bname_split_general(BNameSplit *split, int count, int num_commas, const int *comma_token, int first_lc,
                                int last_lc) {
    int end = count - 1;
    int first_t[2];
    int von_t[2];
    int last_t[2];
    int jr_t[2];
    if (first_lc == 0) {
        if (last_lc == comma_token[0]) {
            last_lc -= 1;
        }
        von_t[0] = first_lc;
        von_t[1] = last_lc;
    } else {
        von_t[0] = 0;
        von_t[1] = -1;
    }
    last_t[0] = von_t[1] + 1;
    last_t[1] = comma_token[0];
    if (num_commas == 1) {
        first_t[0] = comma_token[0] + 1;
        first_t[1] = end;
        jr_t[0] = 0;
        jr_t[1] = -1;
    } else {
        jr_t[0] = comma_token[0] + 1;
        jr_t[1] = comma_token[1];
        first_t[0] = comma_token[1] + 1;
        first_t[1] = end;
    }
    bname_resolve_range(first_t[0], first_t[1], &split->start[BN_FIRST], &split->length[BN_FIRST]);
    bname_resolve_range(von_t[0], von_t[1], &split->start[BN_VON], &split->length[BN_VON]);
    bname_resolve_range(last_t[0], last_t[1], &split->start[BN_LAST], &split->length[BN_LAST]);
    bname_resolve_range(jr_t[0], jr_t[1], &split->start[BN_JR], &split->length[BN_JR]);
}

/* get_uchar(): the bytes of the character at s[offset] with the combining marks btparse groups with it (U+0300..U+036F,
 * U+1DC0..U+1DFF, U+FE20..U+FE2F). A byte that starts no well-formed character leaves libbtparse's count uninitialised;
 * it is taken as 1 here (only control characters and broken UTF-8 get there). */
static int bname_get_uchar(const uint8_t *b, size_t n, size_t offset) {
    int init = 1;
    size_t left = n - offset;
    uint8_t c0 = b[offset];
    if (c0 >= 0xC2 && c0 <= 0xDF && left >= 2 && b[offset + 1] >= 0x80 && b[offset + 1] <= 0xBF) {
        init = 2;
    }
    if (left >= 3) {
        uint8_t c1 = b[offset + 1];
        uint8_t c2 = b[offset + 2];
        bool tail2 = c2 >= 0x80 && c2 <= 0xBF;
        if ((c0 == 0xE0 && c1 >= 0xA0 && c1 <= 0xBF && tail2) ||
            (((c0 >= 0xE1 && c0 <= 0xEC) || c0 == 0xEE || c0 == 0xEF) && c1 >= 0x80 && c1 <= 0xBF && tail2) ||
            (c0 == 0xED && c1 >= 0x80 && c1 <= 0x9F && tail2)) {
            init = 3;
        }
    }
    if (left >= 4) {
        uint8_t c1 = b[offset + 1];
        bool tails = b[offset + 2] >= 0x80 && b[offset + 2] <= 0xBF && b[offset + 3] >= 0x80 && b[offset + 3] <= 0xBF;
        if ((c0 == 0xF0 && c1 >= 0x90 && c1 <= 0xBF && tails) ||
            (c0 >= 0xF1 && c0 <= 0xF3 && c1 >= 0x80 && c1 <= 0xBF && tails) ||
            (c0 == 0xF4 && c1 >= 0x80 && c1 <= 0x8F && tails)) {
            init = 4;
        }
    }
    size_t c = 0;
    while (offset + (size_t)init + c < n) {
        size_t at = offset + (size_t)init + c;
        if (b[at] == 0xCC && at + 1 < n && b[at + 1] >= 0x80 && b[at + 1] <= 0xAF) {
            c += 2;
        } else if (b[at] == 0xE1 && at + 2 < n && b[at + 1] == 0xB7 && b[at + 2] >= 0x80 && b[at + 2] <= 0xBF) {
            c += 3;
        } else if (b[at] == 0xEF && at + 2 < n && b[at + 1] == 0xB8 && b[at + 2] >= 0xA0 && b[at + 2] <= 0xAF) {
            c += 3;
        } else {
            break;
        }
    }
    return init + (int)c;
}

/* string_length(): the number of "virtual characters" (a {\...} special character counts as one) */
static int bname_string_length(const char *string) {
    const uint8_t *b = (const uint8_t *)string;
    size_t n = strlen(string);
    int length = 0;
    int depth = 0;
    bool in_special = false;
    int utf8_length = 0;
    for (size_t i = 0; i < n; ++i) {
        switch (string[i]) {
        case '{':
            if (depth == 0 && i + 1 < n && string[i + 1] == '\\') {
                in_special = true;
            }
            depth += 1;
            break;
        case '}':
            if (depth == 1 && in_special) {
                in_special = false;
                length += 1;
            }
            depth -= 1;
            break;
        default:
            if (!in_special) {
                if (utf8_length == 0) {
                    utf8_length = bname_get_uchar(b, n, i);
                }
                if (utf8_length == 1) {
                    length += 1;
                    utf8_length = 0;
                }
                if (utf8_length > 1) {
                    utf8_length -= 1;
                }
            }
            break;
        }
    }
    return length;
}

/* bt_format_name with a one-part format (abbreviation off, BTJ_MAYTIE between tokens): the tokens joined by '~' after a
 * first token shorter than 3 virtual characters and before the last one, by ' ' elsewhere. Empty tokens are skipped with
 * their join. */
static void bname_format_part(char **tokens, int count, BStr *out) {
    for (int j = 0; j < count; ++j) {
        if (tokens[j] == NULL) {
            continue;
        }
        bstr_adds(out, tokens[j]);
        int token_vlen = bname_string_length(tokens[j]);
        if (j < count - 1) {
            bool should_tie = count > 1 && ((j == 0 && token_vlen < 3) || j == count - 2);
            if (should_tie) {
                bstr_addc(out, '~');
            } else {
                bstr_addc(out, ' ');
            }
        }
    }
}

/* ---- parsename ---- */

/* s/\s+|\\\s/ /g */
static char *bname_collapse_spaces(const char *s) {
    size_t n = strlen(s);
    BStr out = {0};
    size_t pos = 0;
    while (pos < n) {
        size_t end = bname_sep_s(s, n, pos);
        if (end > pos) {
            bstr_addc(&out, ' ');
            pos = end;
            continue;
        }
        if (s[pos] == '\\' && pos + 1 < n) {
            size_t q = pos + 1;
            uint32_t cp = bu_decode(s, n, &q);
            if (bu_is_space(cp)) {
                bstr_addc(&out, ' ');
                pos = q;
                continue;
            }
        }
        size_t q = pos;
        bu_decode(s, n, &q);
        bstr_add(&out, s + pos, q - pos);
        pos = q;
    }
    return bstr_take(&out);
}

/* s/\A\{\{+([^\{\}]+)\}+\}\z/{$1}/xms */
static char *bname_single_braces(const char *s) {
    size_t n = strlen(s);
    if (n < 5 || s[0] != '{' || s[1] != '{') {
        return xstrdup(s);
    }
    size_t open = 0;
    while (open < n && s[open] == '{') {
        open += 1;
    }
    size_t close = n;
    while (close > open && s[close - 1] == '}') {
        close -= 1;
    }
    if (n - close < 2 || close == open) {
        return xstrdup(s);
    }
    for (size_t k = open; k < close; ++k) {
        if (s[k] == '{' || s[k] == '}') {
            return xstrdup(s);
        }
    }
    BStr out = {0};
    bstr_addc(&out, '{');
    bstr_add(&out, s + open, close - open);
    bstr_addc(&out, '}');
    return bstr_take(&out);
}

/* s/(\w)\.(\w)/$1. $2/g */
static char *bname_fix_inits(const char *s) {
    size_t n = strlen(s);
    BStr out = {0};
    size_t pos = 0;
    while (pos < n) {
        size_t q1 = pos;
        uint32_t c1 = bu_decode(s, n, &q1);
        if (bu_is_word(c1) && q1 < n && s[q1] == '.' && q1 + 1 < n) {
            size_t q2 = q1 + 1;
            uint32_t c2 = bu_decode(s, n, &q2);
            if (bu_is_word(c2)) {
                bstr_add(&out, s + pos, q1 - pos);
                bstr_adds(&out, ". ");
                bstr_add(&out, s + q1 + 1, q2 - q1 - 1);
                pos = q2;
                continue;
            }
        }
        bstr_add(&out, s + pos, q1 - pos);
        pos = q1;
    }
    return bstr_take(&out);
}

static void bname_set_part(BNamePart *part, const char *name, char *string, BNameList *initials, int strip) {
    part->name = name;
    part->present = true;
    part->string = string;
    part->initials = initials->items;
    part->initial_count = initials->count;
    part->strip = strip;
    memset(initials, 0, sizeof(*initials));
}

bool bname_parsename(const BNameConfig *config, const char *namestr, BNameResult *out, char **error) {
    memset(out, 0, sizeof(*out));
    *error = NULL;
    size_t message_capacity = 0;
    BNameLoc loc = {out, &message_capacity};

    /* $namestr =~ s/\A\s*|\s*\z//xms: without /g only the first match goes, so only leading white space is removed */
    size_t n = strlen(namestr);
    size_t lead = bname_sep_s(namestr, n, 0);
    char *collapsed = bname_collapse_spaces(namestr + lead);
    char *braced = bname_single_braces(collapsed);
    free(collapsed);
    char *fixed = NULL;
    if (config->fixinits) {
        fixed = bname_fix_inits(braced);
        free(braced);
    } else {
        fixed = braced;
    }
    size_t nfc_n = 0;
    char *name = bu_nfc(fixed, strlen(fixed), &nfc_n);
    free(fixed);
    /* Text::BibTeX passes a C string: it ends at a NUL */
    nfc_n = strlen(name);

    out->has_strip = true;
    out->part_count = 4;
    out->parts = xcalloc(4, sizeof(BNamePart));
    static const char *const part_names[4] = {"prefix", "family", "given", "suffix"};
    static const int bt_parts[4] = {BN_VON, BN_LAST, BN_FIRST, BN_JR};
    for (int k = 0; k < 4; ++k) {
        out->parts[k].name = part_names[k];
        out->parts[k].present = false;
        out->parts[k].strip = -1;
    }

    if (nfc_n > 0 && name[0] == ',') {
        free(name);
        *error = xstrdup("a name starting with a comma (libbtparse aborts Biber on it)");
        return false;
    }

    /* bt_split_name */
    char *formatted[BN_COUNT] = {NULL, NULL, NULL, NULL};
    if (nfc_n > 0) {
        int num_commas = bname_find_commas(&loc, name);
        int comma_token[2] = {0, 0};   /* libbtparse's are uninitialised where fewer commas were recorded: 0 is what the
                                        * oracle shows ("Doe, , John" gives family Doe, given John) */
        int comma_count = 0;
        BNameTokens tokens = {0};
        bname_find_tokens(name, comma_token, &comma_count, &tokens, &loc);
        int first_lc = -1;
        int last_lc = -1;
        bname_find_lc_tokens(&tokens, &first_lc, &last_lc);
        /* strlen(name) after find_tokens: 0 when the name now starts with a separator */
        if (name[0] != 0 && tokens.count > 0) {
            BNameSplit split = {{0}, {0}};
            if (num_commas == 0) {
                bname_split_simple(&split, tokens.count, first_lc, last_lc);
            } else {
                bname_split_general(&split, tokens.count, num_commas, comma_token, first_lc, last_lc);
            }
            for (int p = 0; p < BN_COUNT; ++p) {
                if (split.length[p] > 0 && split.start[p] >= 0 && split.start[p] + split.length[p] <= tokens.count) {
                    BStr text = {0};
                    bname_format_part(tokens.items + split.start[p], split.length[p], &text);
                    formatted[p] = bstr_take(&text);
                } else if (split.length[p] > 0) {
                    /* a range past the tokens (only from uninitialised libbtparse state) */
                    formatted[p] = xstrdup("");
                }
            }
        }
        free(tokens.items);
    }
    free(name);

    for (int k = 0; k < 4; ++k) {
        char *raw = formatted[bt_parts[k]];
        if (raw == NULL) {
            continue;
        }
        /* _process_result: decode and NFD */
        size_t nfd_n = 0;
        char *value = bu_nfd(raw, strlen(raw), &nfd_n);
        free(raw);
        formatted[bt_parts[k]] = NULL;
        if (!bname_true(value)) {
            free(value);
            continue;
        }
        char *stripped = NULL;
        bool flag = bname_remove_outer(value, &stripped);
        /* the initials come from the part with its braces, spaces protected when the braces were outer ones */
        char *part = NULL;
        if (flag) {
            part = bname_spaces_to_underscores(value);
        } else {
            part = xstrdup(value);
        }
        char *noinit = bname_strip_noinit(config, part);
        free(part);
        BNameList words = {0};
        bname_split(noinit, bname_sep_h_tilde, &words);
        free(noinit);
        BNameList initials = {0};
        bname_gen_initials(words.items, words.count, &initials, 0);
        bname_list_free(&words);
        int strip = 0;
        if (flag) {
            strip = 1;
        }
        bname_set_part(&out->parts[k], part_names[k], stripped, &initials, strip);
        free(value);
    }
    return true;
}

/* ---- parsename_x ---- */

/* _split_initials: "ab{cd}e" -> [a, b, cd, e], by Perl's grapheme clusters (\b{gcb}). An initial closed before any
 * character was gathered is Perl's undef, given here as "". */
static void bname_split_initials(const char *value, BNameList *out) {
    size_t n = strlen(value);
    bool compound = false;
    BStr acc = {0};
    size_t pos = 0;
    while (pos < n) {
        size_t end = bu_perl_gcb_end(value, n, pos);
        if (end <= pos) {
            end = pos + 1;
        }
        size_t len = end - pos;
        if (len == 1 && value[pos] == '{') {
            compound = true;
        } else if (len == 1 && value[pos] == '}') {
            compound = false;
            bname_list_push(out, xstrdup(bstr_cstr(&acc)));
            bstr_clear(&acc);
        } else if (compound) {
            bstr_add(&acc, value + pos, len);
        } else {
            bname_list_push(out, xstrndup(value + pos, len));
        }
        pos = end;
    }
    bstr_free(&acc);
}

/* join_name_parts: ties after a first part shorter than 3 grapheme clusters and before the last part. */
static bool bname_join_name_parts(const BNameList *parts, BStr *out) {
    if (parts->count == 0) {
        return false;
    }
    if (parts->count == 1) {
        bstr_adds(out, parts->items[0]);
        return true;
    }
    if (parts->count == 2) {
        bstr_adds(out, parts->items[0]);
        bstr_addc(out, '~');
        bstr_adds(out, parts->items[1]);
        return true;
    }
    bstr_adds(out, parts->items[0]);
    if (bu_gcs_length(parts->items[0], strlen(parts->items[0])) < 3) {
        bstr_addc(out, '~');
    } else {
        bstr_addc(out, ' ');
    }
    for (size_t i = 1; i + 1 < parts->count; ++i) {
        if (i > 1) {
            bstr_addc(out, ' ');
        }
        bstr_adds(out, parts->items[i]);
    }
    bstr_addc(out, '~');
    bstr_adds(out, parts->items[parts->count - 1]);
    return true;
}

/* Text::CSV_XS->parse with {binary => 1, allow_whitespace => 1}, separator ',', quote and escape '"': the fields, or false
 * when the parse fails (then Biber's fields() is (undef)). */
static bool bname_csv(const char *s, BNameList *fields) {
    size_t n = strlen(s);
    size_t pos = 0;
    for (;;) {
        while (pos < n && (s[pos] == ' ' || s[pos] == '\t')) {
            pos += 1;
        }
        BStr field = {0};
        if (pos < n && s[pos] == '"') {
            pos += 1;
            bool closed = false;
            while (pos < n) {
                if (s[pos] == '"') {
                    if (pos + 1 < n && s[pos + 1] == '"') {
                        bstr_addc(&field, '"');
                        pos += 2;
                        continue;
                    }
                    pos += 1;
                    closed = true;
                    break;
                }
                bstr_addc(&field, s[pos]);
                pos += 1;
            }
            if (!closed) {
                bstr_free(&field);
                return false;
            }
            while (pos < n && (s[pos] == ' ' || s[pos] == '\t')) {
                pos += 1;
            }
            if (pos < n && s[pos] != ',') {
                bstr_free(&field);
                return false;
            }
        } else {
            size_t start = pos;
            while (pos < n && s[pos] != ',') {
                if (s[pos] == '"') {
                    bstr_free(&field);
                    return false;
                }
                pos += 1;
            }
            size_t end = pos;
            while (end > start && (s[end - 1] == ' ' || s[end - 1] == '\t')) {
                end -= 1;
            }
            bstr_add(&field, s + start, end - start);
        }
        bname_list_push(fields, bstr_take(&field));
        if (pos >= n) {
            return true;
        }
        pos += 1;   /* the ',' */
    }
}

static bool bname_regex_meta(const char *s) {
    for (size_t i = 0; s[i] != 0; ++i) {
        if (strchr("\\^$.|?*+()[]{}# \t\n\r\f\v", s[i]) != NULL) {
            return true;
        }
    }
    return false;
}

/* A part of namec: the name, its value (string), or its initials. */
typedef struct {
    char *key;
    bool is_initials;
    char *string;
    BNameList initials;
} BNameSlot;

typedef struct {
    BNameSlot *items;
    size_t count;
    size_t capacity;
} BNameSlots;

static BNameSlot *bname_slot(BNameSlots *slots, const char *key) {
    for (size_t i = 0; i < slots->count; ++i) {
        if (strcmp(slots->items[i].key, key) == 0) {
            return &slots->items[i];
        }
    }
    slots->items = xgrow(slots->items, &slots->capacity, slots->count + 1, sizeof(BNameSlot), 8);
    BNameSlot *slot = &slots->items[slots->count];
    memset(slot, 0, sizeof(*slot));
    slot->key = xstrdup(key);
    slots->count += 1;
    return slot;
}

static BNameSlot *bname_find_slot(BNameSlots *slots, const char *key) {
    for (size_t i = 0; i < slots->count; ++i) {
        if (strcmp(slots->items[i].key, key) == 0) {
            return &slots->items[i];
        }
    }
    return NULL;
}

static void bname_slots_free(BNameSlots *slots) {
    for (size_t i = 0; i < slots->count; ++i) {
        free(slots->items[i].key);
        free(slots->items[i].string);
        bname_list_free(&slots->items[i].initials);
    }
    free(slots->items);
    memset(slots, 0, sizeof(*slots));
}

static bool bname_is_namepart(const BNameConfig *config, const char *name, size_t n) {
    for (size_t i = 0; i < config->namepart_count; ++i) {
        if (strlen(config->nameparts[i]) == n && memcmp(config->nameparts[i], name, n) == 0) {
            return true;
        }
    }
    return false;
}

bool bname_parsename_x(const BNameConfig *config, const char *namestr, const char *fieldname, const char *key,
                       BNameResult *out, char **error) {
    memset(out, 0, sizeof(*out));
    *error = NULL;
    size_t message_capacity = 0;
    size_t option_capacity = 0;
    const char *sep = config->xnamesep;
    if (sep == NULL || sep[0] == 0 || bname_regex_meta(sep)) {
        *error = xstrdup("an xnamesep option with regular expression metacharacters or white space is not implemented");
        return false;
    }
    size_t sep_n = strlen(sep);

    BNameList fields = {0};
    bool parsed = bname_csv(namestr, &fields);
    size_t field_count = fields.count;
    if (!parsed) {
        bname_list_free(&fields);
        field_count = 1;   /* fields() returns (undef) */
    }
    BNameSlots namec = {0};
    char *hashid = NULL;
    bool ok = true;
    for (size_t f = 0; f < field_count && ok; ++f) {
        const char *np = NULL;
        if (parsed) {
            np = fields.items[f];
        }
        /* my ($npn, $npv) = $np =~ m/^(.+)\s*$xnamesep\s*(.+)$/x: (.+) is greedy, so the separator is the last one with
         * a character after it, and $npn keeps the white space before it */
        char *npn = NULL;
        char *npv = NULL;
        if (np != NULL) {
            size_t n = strlen(np);
            if (memchr(np, '\n', n) == NULL) {
                for (size_t back = 1; back < n; ++back) {
                    size_t i = n - back;
                    if (i + sep_n < n && memcmp(np + i, sep, sep_n) == 0) {
                        size_t v = i + sep_n;
                        size_t w = bname_sep_s(np, n, v);
                        if (w == n) {
                            /* only white space after: \s* gives its last character back to (.+) */
                            w = bname_prev(np, n);
                        }
                        npn = xstrndup(np, i);
                        npv = xstrdup(np + w);
                        break;
                    }
                }
            }
        }
        /* $npn = lc($npn): undef gives '' */
        char *lower = NULL;
        if (npn != NULL) {
            size_t lower_n = 0;
            lower = bu_lc(npn, strlen(npn), &lower_n);
        } else {
            lower = xstrdup("");
        }
        free(npn);
        if (config->is_name_option != NULL && npv != NULL && config->is_name_option(config->ctx, lower)) {
            out->options = xgrow(out->options, &option_capacity, out->option_count + 1, sizeof(BNameOption), 4);
            out->options[out->option_count].name = lower;
            out->options[out->option_count].value = npv;
            out->option_count += 1;
            continue;
        }
        size_t lower_n = strlen(lower);
        size_t base_n = lower_n;
        bool initials_key = false;
        if (lower_n >= 2 && strcmp(lower + lower_n - 2, "-i") == 0) {
            base_n = lower_n - 2;
            initials_key = true;
        }
        if (!(bname_is_namepart(config, lower, base_n) || strcmp(lower, "id") == 0) || npv == NULL) {
            BStr w = {0};
            bstr_printf(&w, "Invalid namepart option '%s' found in extended name format name '%s' in entry '%s', ignoring",
                        lower, fieldname, key);
            bname_message(out, &message_capacity, BNAME_MSG_WARN, bstr_cstr(&w));
            bstr_free(&w);
            free(lower);
            free(npv);
            continue;
        }
        if (initials_key) {
            BNameSlot *slot = bname_slot(&namec, lower);
            bname_list_free(&slot->initials);
            free(slot->string);
            slot->string = NULL;
            slot->is_initials = true;
            bname_split_initials(npv, &slot->initials);
        } else if (strcmp(lower, "id") == 0) {
            free(hashid);
            hashid = xstrdup(npv);
        } else {
            BNameSlot *slot = bname_slot(&namec, lower);
            free(slot->string);
            if (bname_has_outer(npv)) {
                slot->string = xstrdup(npv);
            } else {
                BNameList words = {0};
                bname_split(npv, bname_sep_s, &words);
                BStr joined = {0};
                if (!bname_join_name_parts(&words, &joined)) {
                    *error = xstrdup("an extended-format name part of only white space is not implemented");
                    ok = false;
                }
                bname_list_free(&words);
                slot->string = bstr_take(&joined);
            }
        }
        free(lower);
        free(npv);
    }
    if (parsed) {
        bname_list_free(&fields);
    }
    if (!ok) {
        bname_slots_free(&namec);
        free(hashid);
        bname_result_free(out);
        return false;
    }

    out->has_strip = false;
    out->part_count = config->namepart_count;
    out->parts = xcalloc(config->namepart_count + 1, sizeof(BNamePart));
    for (size_t p = 0; p < config->namepart_count; ++p) {
        const char *np = config->nameparts[p];
        BNamePart *part = &out->parts[p];
        part->name = np;
        part->present = false;
        part->strip = -1;
        BNameSlot *slot = bname_find_slot(&namec, np);
        if (slot == NULL || slot->is_initials) {
            continue;
        }
        char *stripped = NULL;
        bool flag = bname_remove_outer(slot->string, &stripped);
        char *text = NULL;
        if (flag) {
            text = bname_spaces_to_underscores(stripped);
        } else {
            text = xstrdup(stripped);
        }
        char *noinit = bname_strip_noinit(config, text);
        free(text);
        BStr ikey = {0};
        bstr_printf(&ikey, "%s-i", np);
        BNameSlot *given = bname_find_slot(&namec, bstr_cstr(&ikey));
        bstr_free(&ikey);
        BNameList initials = {0};
        if (given != NULL && given->is_initials) {
            for (size_t k = 0; k < given->initials.count; ++k) {
                bname_list_push(&initials, xstrdup(given->initials.items[k]));
            }
        } else {
            BNameList words = {0};
            bname_split(noinit, bname_sep_s_tilde, &words);
            bname_gen_initials(words.items, words.count, &initials, 0);
            bname_list_free(&words);
        }
        free(noinit);
        bname_set_part(part, np, stripped, &initials, -1);
    }
    bname_slots_free(&namec);
    out->hashid = hashid;
    return true;
}
