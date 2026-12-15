/* nutex-biber, a C port of Biber 2.21 for NuTeX: Artistic License 2.0 (LICENSE), with the notices in NOTICE.
 * This file: written for nutex-biber (Perl 5.38's regular expressions as Biber 2.21 uses them). */
/* Perl 5.38's regular expressions for NuTeX's Biber (biber_regex.h): a parser to a syntax tree, a compiler to a small
 * program, and a backtracking matcher with an explicit stack.
 *
 * Perl's behaviour reproduced on purpose, with where it comes from:
 * - Leaving an alternative of an alternation (to try the next) unsets the capture groups inside the alternative that
 *   failed, even those set by an earlier iteration of an enclosing loop (regexec.c BRANCH_next_fail, CAPTURE_CLEAR, since
 *   5.38: "foobazfoobar" =~ /((foo)baz|foo(bar))+/ leaves $2 undef).
 * - A quantified group that is the only group of its quantified body and has a fixed length of at least one character
 *   (Perl's CURLYN and CURLYM) is unset when the quantifier goes on with zero iterations: "abb" =~ /(?:(a)?b)+/ leaves $1
 *   undef (regexec.c CURLY_SETPAREN and CURLYM_B).
 * - A loop whose body matched the empty string stops iterating (regexec.c WHILEM: "degenerate A matches \"\"").
 * - With /g, a match may not end where an empty previous match ended (pp_match and pp_subst's minend), so the engine looks
 *   for a longer match there before moving on.
 * - Under /i, \p{Lu} and \p{Ll} match \p{LC}, and \p{Lt}, \p{Upper}, \p{Lower}, \p{Title} and [[:upper:]] [[:lower:]]
 *   match \p{Cased}; other properties are unaffected (perlunicode).
 * - An escaped letter that is not an escape of Perl's stands for itself (\y is y), as Perl passes it through, and a literal
 *   { right after such a two-character escape is an error ("Unescaped left brace in regex is illegal here").
 * - When the body of a negative lookahead fails, the groups it set stay set (Perl restores captures only where a construct
 *   does: a BRANCH or CURLYM that fails unsets what was set since it began, a CURLYX the groups inside it), so that
 *   "abac" =~ /(?!(a)b)a./ leaves $1 = "a". The matcher keeps what backtracking undid inside such a body (BReExec kept_*)
 *   and sets it again when the assertion holds; BRE_OP_BARRIER marks where Perl would forget.
 * - A variable-length lookbehind (an alternation of fixed lengths) tries the farthest start first: "abc" =~
 *   /(?<=(b)|(ab))c/ sets $2, not $1.
 * - {n,m} with n > m only warns, and never matches.
 * Two bugs of Perl 5.38's optimiser are not reproduced: "." =~ /x??σ|.?/ (a lazy quantifier before a literal outside
 * ASCII) matches the empty string, and "bc" =~ /(?=x?)../ fails (the start class of a lookahead that may be empty).
 */
#include "biber_regex.h"

#include "biber_uni.h"
#include "biber_xalloc.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#define BRE_PATTERN_LIMIT_BYTES ((size_t)1 << 20)
#define BRE_GROUP_LIMIT 1000u
#define BRE_DEPTH_LIMIT 200u
#define BRE_REPEAT_LIMIT 65534u
#define BRE_LOOKBEHIND_LIMIT 255u
#define BRE_STEP_LIMIT ((size_t)20000000)
#define BRE_STACK_LIMIT ((size_t)1 << 21)
#define BRE_PROGRAM_LIMIT ((size_t)1 << 20)
#define BRE_CASEMOD_LIMIT 64u
#define BRE_INF UINT32_MAX
#define BRE_NO_NODE UINT32_MAX
#define BRE_FLAG_N 16u /* (?n): plain parentheses do not capture */

/* ---------------------------------------------------------------------------------------------------------------------
 * Messages and UTF-8
 */

static void bre_error(char *error, size_t error_size, const char *format, ...) __attribute__((format(printf, 3, 4)));
static void bre_error(char *error, size_t error_size, const char *format, ...) {
    if (error == NULL || error_size == 0) {
        return;
    }
    va_list args;
    va_start(args, format);
    int n = vsnprintf(error, error_size, format, args);
    va_end(args);
    if (n < 0) {
        snprintf(error, error_size, "biber regex: error");
    }
}

/* Decodes the well-formed UTF-8 character at s[*pos] (no overlong form, no surrogate, at most U+10FFFF) and moves *pos
 * past it. Returns false, leaving *pos, when the bytes there are not one. */
static bool bre_utf8_decode(const char *text, size_t n, size_t *pos, uint32_t *cp) {
    const uint8_t *s = (const uint8_t *)text;
    size_t i = *pos;
    if (i >= n) {
        return false;
    }
    uint32_t c = s[i];
    if (c < 0x80) {
        *cp = c;
        *pos = i + 1;
        return true;
    }
    size_t extra = 0;
    uint32_t min = 0;
    if (c >= 0xC2 && c <= 0xDF) {
        extra = 1;
        c &= 0x1F;
        min = 0x80;
    } else if (c >= 0xE0 && c <= 0xEF) {
        extra = 2;
        c &= 0x0F;
        min = 0x800;
    } else if (c >= 0xF0 && c <= 0xF4) {
        extra = 3;
        c &= 0x07;
        min = 0x10000;
    } else {
        return false;
    }
    if (n - i - 1 < extra) {
        return false;
    }
    for (size_t k = 1; k <= extra; ++k) {
        uint32_t b = s[i + k];
        if ((b & 0xC0) != 0x80) {
            return false;
        }
        c = (c << 6) | (b & 0x3F);
    }
    if (c < min || c > 0x10FFFF) {
        return false;
    }
    if (c >= 0xD800 && c <= 0xDFFF) {
        return false;
    }
    *cp = c;
    *pos = i + 1 + extra;
    return true;
}

/* The offset of the first byte that is not well-formed UTF-8, or n when all is. */
static size_t bre_utf8_check(const char *s, size_t n) {
    size_t pos = 0;
    while (pos < n) {
        uint32_t cp = 0;
        if (!bre_utf8_decode(s, n, &pos, &cp)) {
            return pos;
        }
    }
    return n;
}

/* The character at s[*pos] of text already checked, moving *pos past it. */
static uint32_t bre_next(const char *s, size_t n, size_t *pos) {
    return bstr_next_cp(s, n, pos);
}

/* The offset of the character before offset `pos` (> 0) of checked text. */
static size_t bre_prev(const char *s, size_t pos) {
    const uint8_t *u = (const uint8_t *)s;
    size_t p = pos - 1;
    while (p > 0 && (u[p] & 0xC0) == 0x80) {
        p -= 1;
    }
    return p;
}

/* ---------------------------------------------------------------------------------------------------------------------
 * Unicode, through biber_uni (the one place that knows its API)
 */

static bool bre_gc_is(uint32_t cp, BuGeneralCategory category) {
    return bu_general_category(cp) == (int)category;
}

/* Unicode simple case folding (CaseFolding.txt C and S), as Perl's /i compares characters. */
static uint32_t bre_fold(uint32_t cp) {
    if (cp < 0x80) {
        if (cp >= 'A' && cp <= 'Z') {
            return cp + 32;
        }
        return cp;
    }
    return bu_simple_fold(cp);
}

/* Whether the full case folding of `cp` is several characters (ß is ss); then its folding goes into fold[0..*count). */
static bool bre_multi_fold(uint32_t cp, uint32_t fold[4], size_t *count) {
    *count = 0;
    if (cp < 0xDF) {
        return false;
    }
    BStr one = {0};
    bstr_add_cp(&one, cp);
    size_t folded_length = 0;
    char *folded = bu_fc(one.data, one.length, &folded_length);
    bstr_free(&one);
    size_t pos = 0;
    size_t k = 0;
    bool many = false;
    while (pos < folded_length) {
        uint32_t c = bre_next(folded, folded_length, &pos);
        if (k < 4) {
            fold[k] = c;
        }
        k += 1;
    }
    free(folded);
    if (k > 1) {
        many = true;
        if (k > 4) {
            k = 4;
        }
        *count = k;
    }
    return many;
}

/* Perl's /x white space: Pattern_White_Space. */
static bool bre_is_pattern_space(uint32_t c) {
    if (c >= 0x09 && c <= 0x0D) {
        return true;
    }
    return c == 0x20 || c == 0x85 || c == 0x200E || c == 0x200F || c == 0x2028 || c == 0x2029;
}

static bool bre_is_word(uint32_t c) {
    if (c < 0x80) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
    }
    return bu_is_word(c);
}

/* ---------------------------------------------------------------------------------------------------------------------
 * Character classes
 */

typedef enum {
    BRE_P_GC,       /* general category in a mask */
    BRE_P_WORD,     /* \w */
    BRE_P_DIGIT,    /* \d: Nd */
    BRE_P_SPACE,    /* \s: White_Space */
    BRE_P_HSPACE,   /* \h, Blank */
    BRE_P_VSPACE,   /* \v */
    BRE_P_ALPHA,    /* Alphabetic */
    BRE_P_ALNUM,    /* Alphabetic or Nd */
    BRE_P_UPPER,    /* Uppercase */
    BRE_P_LOWER,    /* Lowercase */
    BRE_P_CASED,    /* Uppercase, Lowercase or Lt */
    BRE_P_XPUNCT,   /* XPosixPunct: P, and S in ASCII */
    BRE_P_GRAPH,    /* not White_Space, Cc, Cs or Cn */
    BRE_P_PRINT,    /* Graph or Blank, not Cc */
    BRE_P_XDIGIT,   /* Hex_Digit */
    BRE_P_ASCII,    /* U+0000..U+007F */
    BRE_P_ANY,      /* every code point */
    BRE_P_DASH,     /* Dash */
    BRE_P_DIACRITIC /* Diacritic */
} BReProp;

typedef struct {
    BReProp prop;
    uint32_t gc_mask;
    bool negated;
    bool ascii_only; /* Perl's Posix... forms: only ASCII characters can match */
} BReItem;

typedef struct {
    uint32_t lo;
    uint32_t hi;
} BReRange;

typedef struct {
    bool negated;
    bool icase; /* ranges hold folded characters; a character matches when its folding is in them */
    BReRange *ranges;
    size_t range_count;
    size_t range_cap;
    BReItem *items;
    size_t item_count;
    size_t item_cap;
    uint32_t single; /* the character of a class of one character (a literal for Perl), else BRE_INF */
    size_t singles;  /* explicit characters added */
} BReClass;

static bool bre_prop_test(const BReItem *item, uint32_t c) {
    bool in = false;
    switch (item->prop) {
    case BRE_P_GC:
        in = bu_in_categories(c, item->gc_mask);
        break;
    case BRE_P_WORD:
        in = bre_is_word(c);
        break;
    case BRE_P_DIGIT:
        if (c < 0x80) {
            in = c >= '0' && c <= '9';
        } else {
            in = bu_is_digit(c);
        }
        break;
    case BRE_P_SPACE:
        if (c < 0x80) {
            in = (c >= 0x09 && c <= 0x0D) || c == 0x20;
        } else {
            in = bu_is_space(c);
        }
        break;
    case BRE_P_HSPACE:
        in = bu_is_hspace(c);
        break;
    case BRE_P_VSPACE:
        in = bu_is_vspace(c);
        break;
    case BRE_P_ALPHA:
        in = bu_is_alpha(c);
        break;
    case BRE_P_ALNUM:
        in = bu_is_alnum(c);
        break;
    case BRE_P_UPPER:
        in = bu_is_uppercase(c);
        break;
    case BRE_P_LOWER:
        in = bu_is_lowercase(c);
        break;
    case BRE_P_CASED:
        in = bu_is_uppercase(c) || bu_is_lowercase(c) || bre_gc_is(c, BU_GC_LT);
        break;
    case BRE_P_XPUNCT:
        in = bu_is_posix_punct(c);
        break;
    case BRE_P_GRAPH:
        /* XPosixGraph: all but white space, controls, surrogates and unassigned code points */
        in = !bu_is_space(c) && !bu_in_categories(c, BU_GCM(BU_GC_CC) | BU_GCM(BU_GC_CS) | BU_GCM(BU_GC_CN));
        break;
    case BRE_P_PRINT: {
        /* XPosixPrint: Graph and Blank, without the controls */
        bool graph = !bu_is_space(c) && !bu_in_categories(c, BU_GCM(BU_GC_CC) | BU_GCM(BU_GC_CS) | BU_GCM(BU_GC_CN));
        in = (graph || bu_is_hspace(c)) && !bre_gc_is(c, BU_GC_CC);
        break;
    }
    case BRE_P_XDIGIT:
        /* Hex_Digit: the ASCII ones and their fullwidth forms */
        in = bu_is_hex_digit(c);
        if (!in) {
            in = (c >= 0xFF10 && c <= 0xFF19) || (c >= 0xFF21 && c <= 0xFF26) || (c >= 0xFF41 && c <= 0xFF46);
        }
        break;
    case BRE_P_ASCII:
        in = c < 0x80;
        break;
    case BRE_P_ANY:
        in = true;
        break;
    case BRE_P_DASH:
        in = bu_is_dash(c);
        break;
    case BRE_P_DIACRITIC:
        in = bu_is_diacritic(c);
        break;
    }
    if (item->ascii_only && c >= 0x80) {
        in = false;
    }
    return in != item->negated;
}

static bool bre_ranges_contain(const BReRange *r, size_t count, uint32_t c) {
    size_t lo = 0;
    size_t hi = count;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        if (r[mid].hi < c) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    return lo < count && r[lo].lo <= c;
}

static bool bre_class_test(const BReClass *cls, uint32_t c) {
    bool in = false;
    if (cls->icase) {
        in = bre_ranges_contain(cls->ranges, cls->range_count, bre_fold(c));
    } else {
        in = bre_ranges_contain(cls->ranges, cls->range_count, c);
    }
    for (size_t i = 0; i < cls->item_count && !in; ++i) {
        in = bre_prop_test(&cls->items[i], c);
    }
    return in != cls->negated;
}

static void bre_class_add_range(BReClass *cls, uint32_t lo, uint32_t hi) {
    cls->ranges = xgrow(cls->ranges, &cls->range_cap, cls->range_count + 1, sizeof cls->ranges[0], 8);
    cls->ranges[cls->range_count].lo = lo;
    cls->ranges[cls->range_count].hi = hi;
    cls->range_count += 1;
}

static void bre_class_add_item(BReClass *cls, BReItem item) {
    cls->items = xgrow(cls->items, &cls->item_cap, cls->item_count + 1, sizeof cls->items[0], 4);
    cls->items[cls->item_count] = item;
    cls->item_count += 1;
}

static int bre_range_compare(const void *a, const void *b) {
    const BReRange *x = a;
    const BReRange *y = b;
    if (x->lo < y->lo) {
        return -1;
    }
    if (x->lo > y->lo) {
        return 1;
    }
    return 0;
}

/* Sorts and merges the ranges; under /i first replaces them by the foldings of their characters. */
static void bre_class_finish(BReClass *cls) {
    if (cls->icase) {
        BReRange *old = cls->ranges;
        size_t old_count = cls->range_count;
        cls->ranges = NULL;
        cls->range_count = 0;
        cls->range_cap = 0;
        for (size_t i = 0; i < old_count; ++i) {
            for (uint32_t c = old[i].lo;; ++c) {
                uint32_t f = bre_fold(c);
                bool extended = false;
                if (cls->range_count > 0) {
                    BReRange *last = &cls->ranges[cls->range_count - 1];
                    if (last->hi + 1 == f) {
                        last->hi = f;
                        extended = true;
                    }
                }
                if (!extended) {
                    bre_class_add_range(cls, f, f);
                }
                if (c == old[i].hi) {
                    break;
                }
            }
        }
        free(old);
    }
    if (cls->range_count > 1) {
        qsort(cls->ranges, cls->range_count, sizeof cls->ranges[0], bre_range_compare);
        size_t w = 0;
        for (size_t i = 1; i < cls->range_count; ++i) {
            BReRange *last = &cls->ranges[w];
            if (cls->ranges[i].lo <= last->hi || cls->ranges[i].lo == last->hi + 1) {
                if (cls->ranges[i].hi > last->hi) {
                    last->hi = cls->ranges[i].hi;
                }
            } else {
                w += 1;
                cls->ranges[w] = cls->ranges[i];
            }
        }
        cls->range_count = w + 1;
    }
}

/* Under /i, the properties that Perl widens (perlunicode, "case-insensitive matching of properties"). Returns false for
 * the ASCII-only case properties, whose widening is not implemented. */
static bool bre_item_icase(BReItem *item) {
    switch (item->prop) {
    case BRE_P_GC:
        if (item->gc_mask == BU_GCM(BU_GC_LU) || item->gc_mask == BU_GCM(BU_GC_LL)) {
            item->gc_mask = BU_GCM_LC;
        } else if (item->gc_mask == BU_GCM(BU_GC_LT)) {
            item->prop = BRE_P_CASED;
            item->gc_mask = 0;
        }
        return true;
    case BRE_P_UPPER:
    case BRE_P_LOWER:
        if (item->ascii_only) {
            return false;
        }
        item->prop = BRE_P_CASED;
        return true;
    case BRE_P_WORD:
    case BRE_P_DIGIT:
    case BRE_P_SPACE:
    case BRE_P_HSPACE:
    case BRE_P_VSPACE:
    case BRE_P_ALPHA:
    case BRE_P_ALNUM:
    case BRE_P_CASED:
    case BRE_P_XPUNCT:
    case BRE_P_GRAPH:
    case BRE_P_PRINT:
    case BRE_P_XDIGIT:
    case BRE_P_ASCII:
    case BRE_P_ANY:
    case BRE_P_DASH:
    case BRE_P_DIACRITIC:
        return true;
    }
    return true;
}

/* ---------------------------------------------------------------------------------------------------------------------
 * Property names (perlunicode's loose matching: case, spaces, underscores and hyphens do not matter, "Is" is optional)
 */

typedef struct {
    const char *name;
    BReProp prop;
    uint32_t gc_mask;
    bool ascii_only;
} BRePropName;

static const BRePropName bre_gc_names[] = {
    {"lu", BRE_P_GC, BU_GCM(BU_GC_LU), false},
    {"uppercaseletter", BRE_P_GC, BU_GCM(BU_GC_LU), false},
    {"ll", BRE_P_GC, BU_GCM(BU_GC_LL), false},
    {"lowercaseletter", BRE_P_GC, BU_GCM(BU_GC_LL), false},
    {"lt", BRE_P_GC, BU_GCM(BU_GC_LT), false},
    {"titlecaseletter", BRE_P_GC, BU_GCM(BU_GC_LT), false},
    {"lm", BRE_P_GC, BU_GCM(BU_GC_LM), false},
    {"modifierletter", BRE_P_GC, BU_GCM(BU_GC_LM), false},
    {"lo", BRE_P_GC, BU_GCM(BU_GC_LO), false},
    {"otherletter", BRE_P_GC, BU_GCM(BU_GC_LO), false},
    {"mn", BRE_P_GC, BU_GCM(BU_GC_MN), false},
    {"nonspacingmark", BRE_P_GC, BU_GCM(BU_GC_MN), false},
    {"mc", BRE_P_GC, BU_GCM(BU_GC_MC), false},
    {"spacingmark", BRE_P_GC, BU_GCM(BU_GC_MC), false},
    {"me", BRE_P_GC, BU_GCM(BU_GC_ME), false},
    {"enclosingmark", BRE_P_GC, BU_GCM(BU_GC_ME), false},
    {"nd", BRE_P_GC, BU_GCM(BU_GC_ND), false},
    {"decimalnumber", BRE_P_GC, BU_GCM(BU_GC_ND), false},
    {"nl", BRE_P_GC, BU_GCM(BU_GC_NL), false},
    {"letternumber", BRE_P_GC, BU_GCM(BU_GC_NL), false},
    {"no", BRE_P_GC, BU_GCM(BU_GC_NO), false},
    {"othernumber", BRE_P_GC, BU_GCM(BU_GC_NO), false},
    {"pc", BRE_P_GC, BU_GCM(BU_GC_PC), false},
    {"connectorpunctuation", BRE_P_GC, BU_GCM(BU_GC_PC), false},
    {"pd", BRE_P_GC, BU_GCM(BU_GC_PD), false},
    {"dashpunctuation", BRE_P_GC, BU_GCM(BU_GC_PD), false},
    {"ps", BRE_P_GC, BU_GCM(BU_GC_PS), false},
    {"openpunctuation", BRE_P_GC, BU_GCM(BU_GC_PS), false},
    {"pe", BRE_P_GC, BU_GCM(BU_GC_PE), false},
    {"closepunctuation", BRE_P_GC, BU_GCM(BU_GC_PE), false},
    {"pi", BRE_P_GC, BU_GCM(BU_GC_PI), false},
    {"initialpunctuation", BRE_P_GC, BU_GCM(BU_GC_PI), false},
    {"pf", BRE_P_GC, BU_GCM(BU_GC_PF), false},
    {"finalpunctuation", BRE_P_GC, BU_GCM(BU_GC_PF), false},
    {"po", BRE_P_GC, BU_GCM(BU_GC_PO), false},
    {"otherpunctuation", BRE_P_GC, BU_GCM(BU_GC_PO), false},
    {"sm", BRE_P_GC, BU_GCM(BU_GC_SM), false},
    {"mathsymbol", BRE_P_GC, BU_GCM(BU_GC_SM), false},
    {"sc", BRE_P_GC, BU_GCM(BU_GC_SC), false},
    {"currencysymbol", BRE_P_GC, BU_GCM(BU_GC_SC), false},
    {"sk", BRE_P_GC, BU_GCM(BU_GC_SK), false},
    {"modifiersymbol", BRE_P_GC, BU_GCM(BU_GC_SK), false},
    {"so", BRE_P_GC, BU_GCM(BU_GC_SO), false},
    {"othersymbol", BRE_P_GC, BU_GCM(BU_GC_SO), false},
    {"zs", BRE_P_GC, BU_GCM(BU_GC_ZS), false},
    {"spaceseparator", BRE_P_GC, BU_GCM(BU_GC_ZS), false},
    {"zl", BRE_P_GC, BU_GCM(BU_GC_ZL), false},
    {"lineseparator", BRE_P_GC, BU_GCM(BU_GC_ZL), false},
    {"zp", BRE_P_GC, BU_GCM(BU_GC_ZP), false},
    {"paragraphseparator", BRE_P_GC, BU_GCM(BU_GC_ZP), false},
    {"cc", BRE_P_GC, BU_GCM(BU_GC_CC), false},
    {"control", BRE_P_GC, BU_GCM(BU_GC_CC), false},
    {"cf", BRE_P_GC, BU_GCM(BU_GC_CF), false},
    {"format", BRE_P_GC, BU_GCM(BU_GC_CF), false},
    {"cs", BRE_P_GC, BU_GCM(BU_GC_CS), false},
    {"surrogate", BRE_P_GC, BU_GCM(BU_GC_CS), false},
    {"co", BRE_P_GC, BU_GCM(BU_GC_CO), false},
    {"privateuse", BRE_P_GC, BU_GCM(BU_GC_CO), false},
    {"cn", BRE_P_GC, BU_GCM(BU_GC_CN), false},
    {"unassigned", BRE_P_GC, BU_GCM(BU_GC_CN), false},
    {"l", BRE_P_GC, BU_GCM_L, false},
    {"letter", BRE_P_GC, BU_GCM_L, false},
    {"lc", BRE_P_GC, BU_GCM_LC, false},
    {"l&", BRE_P_GC, BU_GCM_LC, false},
    {"casedletter", BRE_P_GC, BU_GCM_LC, false},
    {"m", BRE_P_GC, BU_GCM_M, false},
    {"mark", BRE_P_GC, BU_GCM_M, false},
    {"combiningmark", BRE_P_GC, BU_GCM_M, false},
    {"n", BRE_P_GC, BU_GCM_N, false},
    {"number", BRE_P_GC, BU_GCM_N, false},
    {"p", BRE_P_GC, BU_GCM_P, false},
    {"punctuation", BRE_P_GC, BU_GCM_P, false},
    {"s", BRE_P_GC, BU_GCM_S, false},
    {"symbol", BRE_P_GC, BU_GCM_S, false},
    {"z", BRE_P_GC, BU_GCM_Z, false},
    {"separator", BRE_P_GC, BU_GCM_Z, false},
    {"c", BRE_P_GC, BU_GCM_C, false},
    {"other", BRE_P_GC, BU_GCM_C, false},
};

static const BRePropName bre_binary_names[] = {
    {"alpha", BRE_P_ALPHA, 0, false},
    {"alphabetic", BRE_P_ALPHA, 0, false},
    {"xposixalpha", BRE_P_ALPHA, 0, false},
    {"posixalpha", BRE_P_ALPHA, 0, true},
    {"alnum", BRE_P_ALNUM, 0, false},
    {"xposixalnum", BRE_P_ALNUM, 0, false},
    {"posixalnum", BRE_P_ALNUM, 0, true},
    {"ascii", BRE_P_ASCII, 0, false},
    {"any", BRE_P_ANY, 0, false},
    {"all", BRE_P_ANY, 0, false},
    {"unicode", BRE_P_ANY, 0, false},
    {"assigned", BRE_P_GC, ~BU_GCM(BU_GC_CN), false},
    {"blank", BRE_P_HSPACE, 0, false},
    {"xposixblank", BRE_P_HSPACE, 0, false},
    {"posixblank", BRE_P_HSPACE, 0, true},
    {"horizspace", BRE_P_HSPACE, 0, false},
    {"h", BRE_P_HSPACE, 0, false},
    {"vertspace", BRE_P_VSPACE, 0, false},
    {"v", BRE_P_VSPACE, 0, false},
    {"cased", BRE_P_CASED, 0, false},
    {"cntrl", BRE_P_GC, BU_GCM(BU_GC_CC), false},
    {"xposixcntrl", BRE_P_GC, BU_GCM(BU_GC_CC), false},
    {"posixcntrl", BRE_P_GC, BU_GCM(BU_GC_CC), true},
    {"dash", BRE_P_DASH, 0, false},
    {"dia", BRE_P_DIACRITIC, 0, false},
    {"diacritic", BRE_P_DIACRITIC, 0, false},
    {"digit", BRE_P_DIGIT, 0, false},
    {"xposixdigit", BRE_P_DIGIT, 0, false},
    {"posixdigit", BRE_P_DIGIT, 0, true},
    {"graph", BRE_P_GRAPH, 0, false},
    {"xposixgraph", BRE_P_GRAPH, 0, false},
    {"posixgraph", BRE_P_GRAPH, 0, true},
    {"hex", BRE_P_XDIGIT, 0, false},
    {"hexdigit", BRE_P_XDIGIT, 0, false},
    {"xdigit", BRE_P_XDIGIT, 0, false},
    {"xposixxdigit", BRE_P_XDIGIT, 0, false},
    {"posixxdigit", BRE_P_XDIGIT, 0, true},
    {"ahex", BRE_P_XDIGIT, 0, true},
    {"asciihexdigit", BRE_P_XDIGIT, 0, true},
    {"lower", BRE_P_LOWER, 0, false},
    {"lowercase", BRE_P_LOWER, 0, false},
    {"xposixlower", BRE_P_LOWER, 0, false},
    {"posixlower", BRE_P_LOWER, 0, true},
    {"upper", BRE_P_UPPER, 0, false},
    {"uppercase", BRE_P_UPPER, 0, false},
    {"xposixupper", BRE_P_UPPER, 0, false},
    {"posixupper", BRE_P_UPPER, 0, true},
    {"print", BRE_P_PRINT, 0, false},
    {"xposixprint", BRE_P_PRINT, 0, false},
    {"posixprint", BRE_P_PRINT, 0, true},
    {"punct", BRE_P_GC, BU_GCM_P, false},
    {"xposixpunct", BRE_P_XPUNCT, 0, false},
    {"posixpunct", BRE_P_XPUNCT, 0, true},
    {"space", BRE_P_SPACE, 0, false},
    {"spaceperl", BRE_P_SPACE, 0, false},
    {"xposixspace", BRE_P_SPACE, 0, false},
    {"xperlspace", BRE_P_SPACE, 0, false},
    {"whitespace", BRE_P_SPACE, 0, false},
    {"wspace", BRE_P_SPACE, 0, false},
    {"perlspace", BRE_P_SPACE, 0, true},
    {"posixspace", BRE_P_SPACE, 0, true},
    {"title", BRE_P_GC, BU_GCM(BU_GC_LT), false},
    {"titlecase", BRE_P_GC, BU_GCM(BU_GC_LT), false},
    {"word", BRE_P_WORD, 0, false},
    {"xposixword", BRE_P_WORD, 0, false},
    {"posixword", BRE_P_WORD, 0, true},
    {"perlword", BRE_P_WORD, 0, true},
};

static bool bre_find_prop(const BRePropName *table, size_t count, const char *name, BReItem *item) {
    for (size_t i = 0; i < count; ++i) {
        if (strcmp(table[i].name, name) == 0) {
            item->prop = table[i].prop;
            item->gc_mask = table[i].gc_mask;
            item->ascii_only = table[i].ascii_only;
            return true;
        }
    }
    return false;
}

/* Looks up a property name (the text inside \p{...} after any ^). */
static bool bre_lookup_property(const char *raw, size_t n, BReItem *item) {
    char name[64];
    size_t k = 0;
    size_t equals = SIZE_MAX;
    for (size_t i = 0; i < n; ++i) {
        unsigned char c = (unsigned char)raw[i];
        if (c == ' ' || c == '\t' || c == '_' || c == '-') {
            /* "L_" is the one name where the underscore matters (perlunicode: L& or L_) */
            if (c == '_' && k > 0 && (name[k - 1] == 'l') && i + 1 == n && (k == 1 || (k == 3 && name[0] == 'i'))) {
                c = '&';
            } else {
                continue;
            }
        }
        if (c >= 0x80 || k + 1 >= sizeof name) {
            return false;
        }
        if (c >= 'A' && c <= 'Z') {
            c = (unsigned char)(c + 32);
        }
        if ((c == '=' || c == ':') && equals == SIZE_MAX) {
            equals = k;
        }
        name[k] = (char)c;
        k += 1;
    }
    name[k] = 0;
    item->negated = false;
    size_t gc_count = sizeof bre_gc_names / sizeof bre_gc_names[0];
    size_t binary_count = sizeof bre_binary_names / sizeof bre_binary_names[0];
    if (equals != SIZE_MAX) {
        name[equals] = 0;
        const char *key = name;
        const char *value = name + equals + 1;
        if (strcmp(key, "gc") != 0 && strcmp(key, "generalcategory") != 0 && strcmp(key, "category") != 0) {
            return false;
        }
        if (strncmp(value, "is", 2) == 0 && bre_find_prop(bre_gc_names, gc_count, value + 2, item)) {
            return true;
        }
        return bre_find_prop(bre_gc_names, gc_count, value, item);
    }
    if (bre_find_prop(bre_gc_names, gc_count, name, item)) {
        return true;
    }
    if (bre_find_prop(bre_binary_names, binary_count, name, item)) {
        return true;
    }
    if (strncmp(name, "is", 2) == 0 && name[2] != 0) {
        if (bre_find_prop(bre_gc_names, gc_count, name + 2, item)) {
            return true;
        }
        if (bre_find_prop(bre_binary_names, binary_count, name + 2, item)) {
            return true;
        }
    }
    return false;
}

/* ---------------------------------------------------------------------------------------------------------------------
 * Syntax tree
 */

typedef enum {
    BRE_N_EMPTY,
    BRE_N_CHAR,    /* value: the character (its folding under icase) */
    BRE_N_ANY,     /* dotall: also \n */
    BRE_N_CLASS,   /* value: class index */
    BRE_N_ASSERT,  /* value: BReAssert */
    BRE_N_CAT,     /* children in order */
    BRE_N_ALT,     /* children: the alternatives */
    BRE_N_GROUP,   /* value: capture group number; one child */
    BRE_N_REPEAT,  /* min, max, mode; one child */
    BRE_N_BACKREF, /* value: group number */
    BRE_N_LOOK,    /* behind, negative; one child */
    BRE_N_ATOMIC,  /* one child */
    BRE_N_GRAPHEME /* \X */
} BReNodeKind;

typedef enum {
    BRE_A_BOL,  /* ^ */
    BRE_A_MBOL, /* ^ under /m */
    BRE_A_EOL,  /* $ and \Z */
    BRE_A_MEOL, /* $ under /m */
    BRE_A_BOS,  /* \A */
    BRE_A_EOS,  /* \z */
    BRE_A_WORDB,
    BRE_A_NWORDB
} BReAssert;

typedef enum {
    BRE_GREEDY,
    BRE_LAZY,
    BRE_POSSESSIVE
} BReMode;

typedef struct {
    BReNodeKind kind;
    uint32_t value;
    bool icase;
    bool dotall;
    bool behind;
    bool negative;
    uint32_t min;
    uint32_t max;
    BReMode mode;
    uint32_t first_child;
    uint32_t last_child;
    uint32_t next;
    /* from bre_analyse */
    uint32_t minlen;  /* characters */
    uint32_t maxlen;  /* characters, BRE_INF unbounded */
    uint32_t g_first; /* capture groups inside: g_first..g_last, 0 when none */
    uint32_t g_last;
} BReNode;

typedef struct {
    char *name;
    size_t length;
    uint32_t group;
} BReName;

/* ---------------------------------------------------------------------------------------------------------------------
 * Program
 */

typedef enum {
    BRE_OP_CHAR,         /* a: character */
    BRE_OP_CHARI,        /* a: folded character */
    BRE_OP_ANY,          /* any character */
    BRE_OP_ANYNL,        /* any character but \n */
    BRE_OP_CLASS,        /* a: class index */
    BRE_OP_ASSERT,       /* a: BReAssert */
    BRE_OP_STAR,         /* a: min, b: max, mode; the item is the next instruction, the rest after it */
    BRE_OP_SPLIT,        /* try a, then b */
    BRE_OP_JMP,          /* a */
    BRE_OP_CLEAR,        /* unset groups a..b */
    BRE_OP_OPEN,         /* a: group */
    BRE_OP_CLOSE,        /* a: group */
    BRE_OP_BACKREF,      /* a: group, mode 1 under /i */
    BRE_OP_LOOP_INIT,    /* a: register */
    BRE_OP_LOOP,         /* a: register, b: min, c: max, d: exit, mode; the body follows */
    BRE_OP_LOOP_END,     /* a: register, b: the LOOP */
    BRE_OP_LOOP_UNSET,   /* a: register, b: group, unset when the loop made no iteration */
    BRE_OP_ATOMIC_BEGIN, /* a: register */
    BRE_OP_ATOMIC_END,   /* a: register */
    BRE_OP_LOOK_BEGIN,   /* a: register, b: lookbehind length, c: exit, mode: 1 behind | 2 negative */
    BRE_OP_LOOK_END,     /* a: register */
    BRE_OP_GRAPHEME,     /* \X: one extended grapheme cluster */
    BRE_OP_BARRIER,      /* inside a negative lookahead, where Perl forgets the captures of a failed body: all (mode
                          * 0, a BRANCH or CURLYM) or groups a..b (mode 1, a CURLYX) */
    BRE_OP_MATCH
} BReOp;

typedef struct {
    BReOp op;
    uint32_t mode;
    uint32_t a;
    uint32_t b;
    uint32_t c;
    uint32_t d;
} BReInst;

struct BRe {
    BReInst *program;
    size_t program_length;
    size_t program_cap;
    BReClass *classes;
    size_t class_count;
    uint32_t group_count;
    uint32_t register_count;
    bool anchored; /* starts with \A or ^ without /m */
    /* folded literal runs under /i (each preceded by its length): a subject character whose full folding is several
     * characters found in one of them is a multi-character folding match, which is not implemented */
    uint32_t *fold_runs;
    size_t fold_runs_length;
    size_t fold_runs_cap;
};

/* ---------------------------------------------------------------------------------------------------------------------
 * Parser
 */

typedef struct {
    const char *src;
    size_t length;
    size_t pos;
    unsigned flags;
    BReNode *nodes;
    size_t node_count;
    size_t node_cap;
    BReClass *classes;
    size_t class_count;
    size_t class_cap;
    uint32_t groups;       /* capture groups opened so far */
    uint32_t total_groups; /* all of them, from the first pass; BRE_INF in the first pass */
    BReName *names;
    size_t name_count;
    size_t name_cap;
    bool collect_names; /* first pass: names are recorded */
    uint32_t depth;
    bool failed;
    char *error;
    size_t error_size;
} BReParser;

static void bre_fail(BReParser *p, const char *format, ...) __attribute__((format(printf, 2, 3)));
static void bre_fail(BReParser *p, const char *format, ...) {
    if (p->failed) {
        return;
    }
    p->failed = true;
    if (p->error == NULL || p->error_size == 0) {
        return;
    }
    char message[256];
    va_list args;
    va_start(args, format);
    int n = vsnprintf(message, sizeof message, format, args);
    va_end(args);
    if (n < 0) {
        snprintf(message, sizeof message, "error");
    }
    size_t shown = p->length;
    if (shown > 120) {
        shown = 120;
        while (shown > 0 && ((uint8_t)p->src[shown] & 0xC0) == 0x80) {
            shown -= 1;
        }
    }
    bre_error(p->error, p->error_size, "biber regex: %s at offset %zu of /%.*s/", message, p->pos, (int)shown, p->src);
}

static uint32_t bre_new_node(BReParser *p, BReNodeKind kind) {
    p->nodes = xgrow(p->nodes, &p->node_cap, p->node_count + 1, sizeof p->nodes[0], 32);
    BReNode *n = &p->nodes[p->node_count];
    memset(n, 0, sizeof *n);
    n->kind = kind;
    n->first_child = BRE_NO_NODE;
    n->last_child = BRE_NO_NODE;
    n->next = BRE_NO_NODE;
    n->max = 1;
    n->min = 1;
    p->node_count += 1;
    return (uint32_t)(p->node_count - 1);
}

static void bre_add_child(BReParser *p, uint32_t parent, uint32_t child) {
    BReNode *n = &p->nodes[parent];
    if (n->first_child == BRE_NO_NODE) {
        n->first_child = child;
    } else {
        p->nodes[n->last_child].next = child;
    }
    n->last_child = child;
}

static bool bre_at_end(const BReParser *p) {
    return p->pos >= p->length;
}

static char bre_peek(const BReParser *p) {
    if (p->pos >= p->length) {
        return 0;
    }
    return p->src[p->pos];
}

static char bre_peek_at(const BReParser *p, size_t offset) {
    if (p->pos + offset >= p->length) {
        return 0;
    }
    return p->src[p->pos + offset];
}

/* The pattern was checked to be UTF-8 before parsing. */
static uint32_t bre_take_cp(BReParser *p) {
    return bre_next(p->src, p->length, &p->pos);
}

/* Skips (?#...) comments and, under /x, white space and # comments. */
static void bre_skip_ignored(BReParser *p) {
    for (;;) {
        if (bre_at_end(p)) {
            return;
        }
        if (bre_peek(p) == '(' && bre_peek_at(p, 1) == '?' && bre_peek_at(p, 2) == '#') {
            size_t at = p->pos;
            p->pos += 3;
            while (!bre_at_end(p) && bre_peek(p) != ')') {
                p->pos += 1;
            }
            if (bre_at_end(p)) {
                p->pos = at;
                bre_fail(p, "Sequence (?#... not terminated");
                return;
            }
            p->pos += 1;
            continue;
        }
        if ((p->flags & BRE_X) == 0) {
            return;
        }
        size_t at = p->pos;
        uint32_t c = bre_take_cp(p);
        if (bre_is_pattern_space(c)) {
            continue;
        }
        if (c == '#') {
            while (!bre_at_end(p) && bre_peek(p) != '\n') {
                p->pos += 1;
            }
            continue;
        }
        p->pos = at;
        return;
    }
}

static uint32_t bre_char_node(BReParser *p, uint32_t cp) {
    uint32_t n = bre_new_node(p, BRE_N_CHAR);
    if ((p->flags & BRE_I) != 0) {
        uint32_t fold[4];
        size_t count = 0;
        if (bre_multi_fold(cp, fold, &count)) {
            bre_fail(p, "case-insensitive matching of U+%04X, whose case folding is several characters, is not implemented",
                     (unsigned)cp);
        }
        p->nodes[n].icase = true;
        p->nodes[n].value = bre_fold(cp);
    } else {
        p->nodes[n].value = cp;
    }
    return n;
}

static uint32_t bre_new_class(BReParser *p) {
    p->classes = xgrow(p->classes, &p->class_cap, p->class_count + 1, sizeof p->classes[0], 8);
    BReClass *cls = &p->classes[p->class_count];
    memset(cls, 0, sizeof *cls);
    cls->single = BRE_INF;
    cls->icase = (p->flags & BRE_I) != 0;
    p->class_count += 1;
    return (uint32_t)(p->class_count - 1);
}

static void bre_class_add_cp(BReParser *p, uint32_t cls_index, uint32_t cp) {
    BReClass *cls = &p->classes[cls_index];
    if (cls->icase) {
        uint32_t fold[4];
        size_t count = 0;
        if (bre_multi_fold(cp, fold, &count)) {
            bre_fail(p, "case-insensitive matching of U+%04X, whose case folding is several characters, is not implemented",
                     (unsigned)cp);
            return;
        }
    }
    bre_class_add_range(cls, cp, cp);
    cls->singles += 1;
    cls->single = cp;
}

static void bre_class_add_prop(BReParser *p, uint32_t cls_index, BReItem item) {
    BReClass *cls = &p->classes[cls_index];
    if (cls->icase && !bre_item_icase(&item)) {
        bre_fail(p, "case-insensitive matching of an ASCII-only case property is not implemented");
        return;
    }
    bre_class_add_item(cls, item);
}

/* A node for one class item (\d, \p{L}, ...). */
static uint32_t bre_item_node(BReParser *p, BReItem item) {
    uint32_t cls = bre_new_class(p);
    bre_class_add_prop(p, cls, item);
    bre_class_finish(&p->classes[cls]);
    uint32_t n = bre_new_node(p, BRE_N_CLASS);
    p->nodes[n].value = cls;
    return n;
}

static BReItem bre_make_item(BReProp prop, uint32_t gc_mask, bool negated) {
    BReItem item;
    item.prop = prop;
    item.gc_mask = gc_mask;
    item.negated = negated;
    item.ascii_only = false;
    return item;
}

static bool bre_is_hex(char c) {
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

static uint32_t bre_hex_value(char c) {
    if (c >= '0' && c <= '9') {
        return (uint32_t)(c - '0');
    }
    if (c >= 'a' && c <= 'f') {
        return (uint32_t)(c - 'a' + 10);
    }
    return (uint32_t)(c - 'A' + 10);
}

/* Reads "{digits}" (blanks allowed around) in base 16 or 8 after \x, \o or \N{U+ (p->pos at the brace, or after U+ when
 * `opened`). */
static bool bre_braced_number(BReParser *p, unsigned base, uint32_t *value, const char *what) {
    if (bre_peek(p) != '{') {
        bre_fail(p, "Missing braces on %s", what);
        return false;
    }
    p->pos += 1;
    while (bre_peek(p) == ' ' || bre_peek(p) == '\t') {
        p->pos += 1;
    }
    if (base == 0) {
        /* \N{U+...} */
        if (bre_peek(p) != 'U' || bre_peek_at(p, 1) != '+') {
            bre_fail(p, "\\N{NAME} (a character by name) is not implemented; use \\N{U+...}");
            return false;
        }
        p->pos += 2;
        base = 16;
    }
    uint64_t v = 0;
    size_t digits = 0;
    while (!bre_at_end(p)) {
        char c = bre_peek(p);
        bool ok = false;
        if (base == 16) {
            ok = bre_is_hex(c);
        } else {
            ok = c >= '0' && c <= '7';
        }
        if (!ok) {
            break;
        }
        v = v * base + bre_hex_value(c);
        if (v > 0x10FFFF) {
            bre_fail(p, "the code point in %s is above U+10FFFF (characters beyond Unicode are not implemented)", what);
            return false;
        }
        digits += 1;
        p->pos += 1;
    }
    while (bre_peek(p) == ' ' || bre_peek(p) == '\t') {
        p->pos += 1;
    }
    if (bre_peek(p) != '}') {
        bre_fail(p, "Missing right brace on %s", what);
        return false;
    }
    p->pos += 1;
    if (digits == 0) {
        bre_fail(p, "Empty %s", what);
        return false;
    }
    *value = (uint32_t)v;
    return true;
}

/* \p or \P: p->pos after the letter. */
static bool bre_parse_property(BReParser *p, bool upper, BReItem *item) {
    bool negated = upper;
    const char *name = NULL;
    size_t name_length = 0;
    if (bre_at_end(p)) {
        bre_fail(p, "Empty \\%c", upper ? 'P' : 'p');
        return false;
    }
    if (bre_peek(p) == '{') {
        size_t start = p->pos + 1;
        size_t end = start;
        while (end < p->length && p->src[end] != '}') {
            end += 1;
        }
        if (end >= p->length) {
            bre_fail(p, "Missing right brace on \\%c{}", upper ? 'P' : 'p');
            return false;
        }
        p->pos = end + 1;
        while (start < end && (p->src[start] == ' ' || p->src[start] == '\t')) {
            start += 1;
        }
        if (start < end && p->src[start] == '^') {
            negated = !negated;
            start += 1;
        }
        name = p->src + start;
        name_length = end - start;
    } else {
        name = p->src + p->pos;
        name_length = 1;
        p->pos += 1;
    }
    if (!bre_lookup_property(name, name_length, item)) {
        bre_fail(p, "the Unicode property \\p{%.*s} is not implemented", (int)name_length, name);
        return false;
    }
    item->negated = negated;
    return true;
}

static bool bre_quantifier_here(BReParser *p);

typedef enum {
    BRE_E_CHAR, /* a character: *cp */
    BRE_E_ITEM, /* a class item: *item */
    BRE_E_NODE  /* outside classes: a node made here: *node */
} BReEscapeKind;

/* An escape after the backslash (p->pos after it), inside a class or not. Letter escapes Perl does not know stand for the
 * letter itself; *letter_escape says the escape was a backslash and one ASCII letter. */
static BReEscapeKind bre_parse_escape(BReParser *p, bool in_class, uint32_t *cp, BReItem *item, uint32_t *node,
                                      bool *letter_escape) {
    *letter_escape = false;
    *cp = 0;
    *node = BRE_NO_NODE;
    if (bre_at_end(p)) {
        bre_fail(p, "Trailing \\");
        return BRE_E_CHAR;
    }
    size_t at = p->pos;
    char c = bre_peek(p);
    if ((unsigned char)c >= 0x80) {
        *cp = bre_take_cp(p);
        return BRE_E_CHAR;
    }
    p->pos += 1;
    bool letter = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
    switch (c) {
    case 't':
        *cp = 0x09;
        *letter_escape = true;
        return BRE_E_CHAR;
    case 'n':
        *cp = 0x0A;
        *letter_escape = true;
        return BRE_E_CHAR;
    case 'r':
        *cp = 0x0D;
        *letter_escape = true;
        return BRE_E_CHAR;
    case 'f':
        *cp = 0x0C;
        *letter_escape = true;
        return BRE_E_CHAR;
    case 'e':
        *cp = 0x1B;
        *letter_escape = true;
        return BRE_E_CHAR;
    case 'a':
        *cp = 0x07;
        *letter_escape = true;
        return BRE_E_CHAR;
    case 'x':
        if (bre_peek(p) == '{') {
            bre_braced_number(p, 16, cp, "\\x{}");
        } else {
            uint32_t v = 0;
            for (int k = 0; k < 2 && bre_is_hex(bre_peek(p)); ++k) {
                v = v * 16 + bre_hex_value(bre_peek(p));
                p->pos += 1;
            }
            *cp = v;
        }
        return BRE_E_CHAR;
    case 'o':
        bre_braced_number(p, 8, cp, "\\o{}");
        return BRE_E_CHAR;
    case 'c': {
        if (bre_at_end(p)) {
            bre_fail(p, "Character following \"\\c\" must be printable ASCII");
            return BRE_E_CHAR;
        }
        char x = bre_peek(p);
        if (x < 0x20 || x > 0x7E || x == '{') {
            bre_fail(p, "Character following \"\\c\" must be printable ASCII (and not {)");
            return BRE_E_CHAR;
        }
        p->pos += 1;
        if (x >= 'a' && x <= 'z') {
            x = (char)(x - 32);
        }
        *cp = (uint32_t)(x ^ 64);
        return BRE_E_CHAR;
    }
    case 'N':
        if (bre_peek(p) == '{' && !(!in_class && bre_quantifier_here(p))) {
            bre_braced_number(p, 0, cp, "\\N{U+...}");
            return BRE_E_CHAR;
        }
        if (in_class) {
            bre_fail(p, "\\N in a character class must be a named character: \\N{...}");
            return BRE_E_CHAR;
        }
        *node = bre_new_node(p, BRE_N_ANY);
        p->nodes[*node].dotall = false;
        *letter_escape = true;
        return BRE_E_NODE;
    case 'd':
    case 'D':
        *item = bre_make_item(BRE_P_DIGIT, 0, c == 'D');
        *letter_escape = true;
        return BRE_E_ITEM;
    case 'w':
    case 'W':
        *item = bre_make_item(BRE_P_WORD, 0, c == 'W');
        *letter_escape = true;
        return BRE_E_ITEM;
    case 's':
    case 'S':
        *item = bre_make_item(BRE_P_SPACE, 0, c == 'S');
        *letter_escape = true;
        return BRE_E_ITEM;
    case 'h':
    case 'H':
        *item = bre_make_item(BRE_P_HSPACE, 0, c == 'H');
        *letter_escape = true;
        return BRE_E_ITEM;
    case 'v':
    case 'V':
        *item = bre_make_item(BRE_P_VSPACE, 0, c == 'V');
        *letter_escape = true;
        return BRE_E_ITEM;
    case 'p':
    case 'P':
        bre_parse_property(p, c == 'P', item);
        return BRE_E_ITEM;
    case 'b':
        if (in_class) {
            *cp = 0x08;
            return BRE_E_CHAR;
        }
        if (bre_peek(p) == '{') {
            bre_fail(p, "\\b{...} (Unicode boundaries) is not implemented");
            return BRE_E_CHAR;
        }
        *node = bre_new_node(p, BRE_N_ASSERT);
        p->nodes[*node].value = BRE_A_WORDB;
        *letter_escape = true;
        return BRE_E_NODE;
    case 'B':
        if (in_class) {
            break;
        }
        if (bre_peek(p) == '{') {
            bre_fail(p, "\\B{...} (Unicode boundaries) is not implemented");
            return BRE_E_CHAR;
        }
        *node = bre_new_node(p, BRE_N_ASSERT);
        p->nodes[*node].value = BRE_A_NWORDB;
        *letter_escape = true;
        return BRE_E_NODE;
    case 'A':
    case 'z':
    case 'Z':
        if (in_class) {
            break;
        }
        *node = bre_new_node(p, BRE_N_ASSERT);
        if (c == 'A') {
            p->nodes[*node].value = BRE_A_BOS;
        } else if (c == 'z') {
            p->nodes[*node].value = BRE_A_EOS;
        } else {
            p->nodes[*node].value = BRE_A_EOL;
        }
        *letter_escape = true;
        return BRE_E_NODE;
    case 'R':
        if (in_class) {
            bre_fail(p, "\\R in a character class");
            return BRE_E_CHAR;
        }
        {
            /* (?>\r\n|\v) */
            uint32_t atomic = bre_new_node(p, BRE_N_ATOMIC);
            uint32_t alt = bre_new_node(p, BRE_N_ALT);
            uint32_t crlf = bre_new_node(p, BRE_N_CAT);
            uint32_t cr = bre_new_node(p, BRE_N_CHAR);
            p->nodes[cr].value = 0x0D;
            uint32_t lf = bre_new_node(p, BRE_N_CHAR);
            p->nodes[lf].value = 0x0A;
            bre_add_child(p, crlf, cr);
            bre_add_child(p, crlf, lf);
            unsigned saved = p->flags;
            p->flags &= ~BRE_I;
            uint32_t v = bre_item_node(p, bre_make_item(BRE_P_VSPACE, 0, false));
            p->flags = saved;
            bre_add_child(p, alt, crlf);
            bre_add_child(p, alt, v);
            bre_add_child(p, atomic, alt);
            *node = atomic;
            *letter_escape = true;
            return BRE_E_NODE;
        }
    case 'g':
    case 'k':
        if (in_class) {
            break;
        }
        {
            /* \g1 \g-1 \g{1} \g{-1} \g{name} \k<name> \k'name' \k{name} */
            char open = bre_peek(p);
            char close = 0;
            if (open == '{') {
                close = '}';
            } else if (c == 'k' && open == '<') {
                close = '>';
            } else if (c == 'k' && open == '\'') {
                close = '\'';
            }
            size_t start = p->pos;
            size_t end = p->pos;
            if (close != 0) {
                start = p->pos + 1;
                end = start;
                while (end < p->length && p->src[end] != close) {
                    end += 1;
                }
                if (end >= p->length) {
                    bre_fail(p, "Sequence \\%c%c... not terminated", c, open);
                    return BRE_E_CHAR;
                }
                p->pos = end + 1;
            } else if (c == 'g') {
                end = start;
                if (end < p->length && p->src[end] == '-') {
                    end += 1;
                }
                while (end < p->length && p->src[end] >= '0' && p->src[end] <= '9') {
                    end += 1;
                }
                p->pos = end;
            } else {
                bre_fail(p, "Sequence \\k... not terminated");
                return BRE_E_CHAR;
            }
            const char *ref = p->src + start;
            size_t ref_length = end - start;
            uint32_t group = 0;
            bool numeric = ref_length > 0 && c == 'g';
            bool relative = false;
            size_t digits_from = 0;
            if (numeric && ref[0] == '-') {
                relative = true;
                digits_from = 1;
            }
            if (numeric) {
                if (digits_from >= ref_length) {
                    numeric = false;
                }
                for (size_t k = digits_from; k < ref_length && numeric; ++k) {
                    if (ref[k] < '0' || ref[k] > '9') {
                        numeric = false;
                    }
                }
            }
            if (ref_length == 0) {
                bre_fail(p, "Unterminated \\%c... pattern", c);
                return BRE_E_CHAR;
            }
            if (numeric) {
                uint64_t v = 0;
                for (size_t k = digits_from; k < ref_length; ++k) {
                    v = v * 10 + (uint64_t)(ref[k] - '0');
                    if (v > BRE_GROUP_LIMIT) {
                        bre_fail(p, "Reference to nonexistent group");
                        return BRE_E_CHAR;
                    }
                }
                if (relative) {
                    if (v == 0 || v > p->groups) {
                        bre_fail(p, "Reference to nonexistent or unclosed group");
                        return BRE_E_CHAR;
                    }
                    group = p->groups + 1 - (uint32_t)v;
                } else {
                    if (v == 0) {
                        bre_fail(p, "Reference to invalid group 0");
                        return BRE_E_CHAR;
                    }
                    group = (uint32_t)v;
                }
            } else {
                bool found = false;
                for (size_t k = 0; k < p->name_count; ++k) {
                    if (p->names[k].length == ref_length && memcmp(p->names[k].name, ref, ref_length) == 0) {
                        group = p->names[k].group;
                        found = true;
                    }
                }
                if (!found && p->total_groups != BRE_INF) {
                    bre_fail(p, "Reference to nonexistent named group");
                    return BRE_E_CHAR;
                }
            }
            if (p->total_groups != BRE_INF && group > p->total_groups) {
                bre_fail(p, "Reference to nonexistent group");
                return BRE_E_CHAR;
            }
            *node = bre_new_node(p, BRE_N_BACKREF);
            p->nodes[*node].value = group;
            p->nodes[*node].icase = (p->flags & BRE_I) != 0;
            return BRE_E_NODE;
        }
    case 'G':
        bre_fail(p, "\\G is not implemented");
        return BRE_E_CHAR;
    case 'K':
        if (in_class) {
            break;
        }
        bre_fail(p, "\\K is not implemented");
        return BRE_E_CHAR;
    case 'X':
        if (in_class) {
            break;
        }
        *node = bre_new_node(p, BRE_N_GRAPHEME);
        *letter_escape = true;
        return BRE_E_NODE;
    case 'C':
        bre_fail(p, "\\C no longer supported");
        return BRE_E_CHAR;
    case '0': {
        uint32_t v = 0;
        for (int k = 0; k < 2 && bre_peek(p) >= '0' && bre_peek(p) <= '7'; ++k) {
            v = v * 8 + (uint32_t)(bre_peek(p) - '0');
            p->pos += 1;
        }
        *cp = v;
        return BRE_E_CHAR;
    }
    case '1':
    case '2':
    case '3':
    case '4':
    case '5':
    case '6':
    case '7':
    case '8':
    case '9': {
        size_t end = p->pos;
        uint64_t v = (uint64_t)(c - '0');
        while (end < p->length && p->src[end] >= '0' && p->src[end] <= '9') {
            if (v < 100000) {
                v = v * 10 + (uint64_t)(p->src[end] - '0');
            }
            end += 1;
        }
        bool backref = false;
        if (!in_class) {
            if (v <= 9) {
                backref = true;
            } else if (p->total_groups == BRE_INF || v <= p->total_groups) {
                backref = true;
            }
        }
        if (backref) {
            p->pos = end;
            if (p->total_groups != BRE_INF && v > p->total_groups) {
                bre_fail(p, "Reference to nonexistent group");
                return BRE_E_CHAR;
            }
            *node = bre_new_node(p, BRE_N_BACKREF);
            p->nodes[*node].value = (uint32_t)v;
            p->nodes[*node].icase = (p->flags & BRE_I) != 0;
            return BRE_E_NODE;
        }
        if (c >= '8') {
            bre_fail(p, "\\%c... is neither a backreference nor an octal escape", c);
            return BRE_E_CHAR;
        }
        uint32_t o = (uint32_t)(c - '0');
        for (int k = 0; k < 2 && bre_peek(p) >= '0' && bre_peek(p) <= '7'; ++k) {
            o = o * 8 + (uint32_t)(bre_peek(p) - '0');
            p->pos += 1;
        }
        *cp = o;
        return BRE_E_CHAR;
    }
    default:
        break;
    }
    /* any other escaped character stands for itself (an unknown letter too: Perl passes it through) */
    *cp = (uint32_t)(unsigned char)c;
    if (letter && p->pos == at + 1) {
        *letter_escape = true;
    }
    return BRE_E_CHAR;
}

static const char *const bre_posix_names[] = {"alpha", "alnum", "ascii", "blank", "cntrl", "digit", "graph",
                                              "lower", "print", "punct", "space", "upper", "word",  "xdigit"};

static BReItem bre_posix_item(size_t index, bool negated) {
    BReItem item = bre_make_item(BRE_P_ANY, 0, negated);
    switch (index) {
    case 0:
        item.prop = BRE_P_ALPHA;
        break;
    case 1:
        item.prop = BRE_P_ALNUM;
        break;
    case 2:
        item.prop = BRE_P_ASCII;
        break;
    case 3:
        item.prop = BRE_P_HSPACE;
        break;
    case 4:
        item.prop = BRE_P_GC;
        item.gc_mask = BU_GCM(BU_GC_CC);
        break;
    case 5:
        item.prop = BRE_P_DIGIT;
        break;
    case 6:
        item.prop = BRE_P_GRAPH;
        break;
    case 7:
        item.prop = BRE_P_LOWER;
        break;
    case 8:
        item.prop = BRE_P_PRINT;
        break;
    case 9:
        item.prop = BRE_P_XPUNCT;
        break;
    case 10:
        item.prop = BRE_P_SPACE;
        break;
    case 11:
        item.prop = BRE_P_UPPER;
        break;
    case 12:
        item.prop = BRE_P_WORD;
        break;
    default:
        item.prop = BRE_P_XDIGIT;
        break;
    }
    return item;
}

/* [...]: p->pos after the [. */
static uint32_t bre_parse_class(BReParser *p) {
    size_t open_at = p->pos - 1;
    uint32_t cls = bre_new_class(p);
    if (bre_peek(p) == '^') {
        p->classes[cls].negated = true;
        p->pos += 1;
    }
    bool first = true;
    for (;;) {
        if (p->failed) {
            return BRE_NO_NODE;
        }
        if (bre_at_end(p)) {
            p->pos = open_at;
            bre_fail(p, "Unmatched [");
            return BRE_NO_NODE;
        }
        char c = bre_peek(p);
        if (c == ']' && !first) {
            p->pos += 1;
            break;
        }
        first = false;
        /* one element: a character or an item */
        bool is_char = true;
        uint32_t cp = 0;
        BReItem item = bre_make_item(BRE_P_ANY, 0, false);
        if (c == '[' && (bre_peek_at(p, 1) == ':' || bre_peek_at(p, 1) == '=' || bre_peek_at(p, 1) == '.')) {
            char kind = bre_peek_at(p, 1);
            size_t end = p->pos + 2;
            while (end + 1 < p->length && !(p->src[end] == kind && p->src[end + 1] == ']') && p->src[end] != ']') {
                end += 1;
            }
            if (end + 1 < p->length && p->src[end] == kind && p->src[end + 1] == ']') {
                if (kind != ':') {
                    bre_fail(p, "POSIX syntax [%c %c] is reserved for future extensions", kind, kind);
                    return BRE_NO_NODE;
                }
                const char *name = p->src + p->pos + 2;
                size_t name_length = end - (p->pos + 2);
                bool negated = false;
                if (name_length > 0 && name[0] == '^') {
                    negated = true;
                    name += 1;
                    name_length -= 1;
                }
                size_t found = SIZE_MAX;
                for (size_t k = 0; k < sizeof bre_posix_names / sizeof bre_posix_names[0]; ++k) {
                    if (strlen(bre_posix_names[k]) == name_length && memcmp(bre_posix_names[k], name, name_length) == 0) {
                        found = k;
                    }
                }
                if (found == SIZE_MAX) {
                    bre_fail(p, "POSIX class [:%.*s:] unknown", (int)name_length, name);
                    return BRE_NO_NODE;
                }
                p->pos = end + 2;
                item = bre_posix_item(found, negated);
                is_char = false;
            } else {
                p->pos += 1;
                cp = '[';
            }
        } else if (c == '\\') {
            p->pos += 1;
            uint32_t node = BRE_NO_NODE;
            bool letter_escape = false;
            BReEscapeKind kind = bre_parse_escape(p, true, &cp, &item, &node, &letter_escape);
            if (p->failed) {
                return BRE_NO_NODE;
            }
            if (kind == BRE_E_ITEM) {
                is_char = false;
            } else if (kind == BRE_E_NODE) {
                bre_fail(p, "this escape is not allowed in a character class");
                return BRE_NO_NODE;
            }
        } else {
            cp = bre_take_cp(p);
        }
        if (!is_char) {
            bre_class_add_prop(p, cls, item);
            continue;
        }
        /* a range? */
        if (bre_peek(p) == '-' && p->pos + 1 < p->length && bre_peek_at(p, 1) != ']') {
            size_t dash_at = p->pos;
            p->pos += 1;
            uint32_t hi = 0;
            bool hi_is_char = true;
            BReItem hi_item = bre_make_item(BRE_P_ANY, 0, false);
            char h = bre_peek(p);
            if (h == '[' && bre_peek_at(p, 1) == ':') {
                /* [a-[:digit:]]: Perl takes the - literally */
                p->pos = dash_at;
                bre_class_add_cp(p, cls, cp);
                continue;
            }
            if (h == '\\') {
                p->pos += 1;
                uint32_t node = BRE_NO_NODE;
                bool letter_escape = false;
                BReEscapeKind kind = bre_parse_escape(p, true, &hi, &hi_item, &node, &letter_escape);
                if (p->failed) {
                    return BRE_NO_NODE;
                }
                if (kind == BRE_E_ITEM) {
                    hi_is_char = false;
                } else if (kind == BRE_E_NODE) {
                    bre_fail(p, "this escape is not allowed in a character class");
                    return BRE_NO_NODE;
                }
            } else {
                hi = bre_take_cp(p);
            }
            if (!hi_is_char) {
                /* [a-\d]: a false range, Perl takes the - literally */
                bre_class_add_cp(p, cls, cp);
                bre_class_add_cp(p, cls, '-');
                bre_class_add_prop(p, cls, hi_item);
                continue;
            }
            if (hi < cp) {
                bre_fail(p, "Invalid [] range");
                return BRE_NO_NODE;
            }
            if ((p->flags & BRE_I) != 0 && cp == hi) {
                bre_class_add_cp(p, cls, cp);
            } else {
                bre_class_add_range(&p->classes[cls], cp, hi);
                p->classes[cls].singles += 2;
            }
            continue;
        }
        bre_class_add_cp(p, cls, cp);
    }
    if (p->failed) {
        return BRE_NO_NODE;
    }
    BReClass *k = &p->classes[cls];
    if (!k->negated && k->item_count == 0 && k->singles == 1 && k->range_count == 1) {
        /* a class of one character is that character to Perl (an EXACT node), which matters under /i */
        uint32_t single = k->single;
        free(k->ranges);
        k->ranges = NULL;
        k->range_count = 0;
        k->range_cap = 0;
        return bre_char_node(p, single);
    }
    bre_class_finish(k);
    uint32_t n = bre_new_node(p, BRE_N_CLASS);
    p->nodes[n].value = cls;
    return n;
}

static uint32_t bre_parse_alternation(BReParser *p);

/* Inline flags after "(?" (p->pos at the first flag). Returns false on error; *flags gets the new flags. */
static bool bre_parse_flags(BReParser *p, unsigned *flags) {
    unsigned f = *flags;
    bool negate = false;
    if (bre_peek(p) == '^') {
        f &= ~(BRE_I | BRE_M | BRE_S | BRE_X | BRE_FLAG_N);
        p->pos += 1;
    }
    bool seen_x = false;
    for (;;) {
        char c = bre_peek(p);
        unsigned bit = 0;
        switch (c) {
        case 'i':
            bit = BRE_I;
            break;
        case 'm':
            bit = BRE_M;
            break;
        case 's':
            bit = BRE_S;
            break;
        case 'x':
            if (seen_x) {
                bre_fail(p, "the /xx modifier is not implemented");
                return false;
            }
            seen_x = true;
            bit = BRE_X;
            break;
        case 'n':
            bit = BRE_FLAG_N;
            break;
        case 'p':
        case 'u':
        case 'd':
            /* p is a no-op; u and d: Biber's strings are Unicode strings, so Perl uses Unicode rules either way */
            p->pos += 1;
            continue;
        case 'a':
        case 'l':
            bre_fail(p, "the /%c modifier is not implemented", c);
            return false;
        case '-':
            if (negate) {
                bre_fail(p, "Sequence (?-...-...) not recognized");
                return false;
            }
            negate = true;
            p->pos += 1;
            continue;
        case ':':
        case ')':
            *flags = f;
            return true;
        default:
            bre_fail(p, "Sequence (?%c...) not recognized", c);
            return false;
        }
        if (negate) {
            f &= ~bit;
        } else {
            f |= bit;
        }
        p->pos += 1;
    }
}

static bool bre_name_char(char c, bool first) {
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_') {
        return true;
    }
    return !first && c >= '0' && c <= '9';
}

/* "(": p->pos after it. Returns the node, or BRE_NO_NODE for an inline flag setting such as (?i). */
static uint32_t bre_parse_group(BReParser *p) {
    size_t open_at = p->pos - 1;
    if (p->depth >= BRE_DEPTH_LIMIT) {
        bre_fail(p, "the pattern nests groups more than %u deep", BRE_DEPTH_LIMIT);
        return BRE_NO_NODE;
    }
    uint32_t node = BRE_NO_NODE;
    uint32_t inner_parent = BRE_NO_NODE;
    unsigned saved_flags = p->flags;
    unsigned body_flags = p->flags;
    if (bre_peek(p) == '*') {
        bre_fail(p, "(*VERB) and (*...) constructs are not implemented");
        return BRE_NO_NODE;
    }
    if (bre_peek(p) == '?') {
        p->pos += 1;
        char c = bre_peek(p);
        char d = bre_peek_at(p, 1);
        if (c == ':') {
            p->pos += 1;
        } else if (c == '=' || c == '!') {
            p->pos += 1;
            node = bre_new_node(p, BRE_N_LOOK);
            p->nodes[node].negative = c == '!';
        } else if (c == '<' && (d == '=' || d == '!')) {
            p->pos += 2;
            node = bre_new_node(p, BRE_N_LOOK);
            p->nodes[node].behind = true;
            p->nodes[node].negative = d == '!';
        } else if (c == '>') {
            p->pos += 1;
            node = bre_new_node(p, BRE_N_ATOMIC);
        } else if (c == '<' || c == '\'' || (c == 'P' && d == '<')) {
            char close = '>';
            if (c == '\'') {
                close = '\'';
            }
            if (c == 'P') {
                p->pos += 1;
            }
            p->pos += 1;
            size_t start = p->pos;
            while (!bre_at_end(p) && bre_name_char(bre_peek(p), p->pos == start)) {
                p->pos += 1;
            }
            if (p->pos == start || bre_peek(p) != close) {
                bre_fail(p, "Group name must start with a non-digit word character and end with %c", close);
                return BRE_NO_NODE;
            }
            size_t name_length = p->pos - start;
            p->pos += 1;
            if (p->groups >= BRE_GROUP_LIMIT) {
                bre_fail(p, "more than %u capture groups", BRE_GROUP_LIMIT);
                return BRE_NO_NODE;
            }
            p->groups += 1;
            if (p->collect_names) {
                for (size_t k = 0; k < p->name_count; ++k) {
                    if (p->names[k].length == name_length && memcmp(p->names[k].name, p->src + start, name_length) == 0) {
                        bre_fail(p, "two groups named %.*s (duplicate names) is not implemented", (int)name_length,
                                 p->src + start);
                        return BRE_NO_NODE;
                    }
                }
                p->names = xgrow(p->names, &p->name_cap, p->name_count + 1, sizeof p->names[0], 4);
                p->names[p->name_count].name = xmalloc(name_length + 1);
                memcpy(p->names[p->name_count].name, p->src + start, name_length);
                p->names[p->name_count].name[name_length] = 0;
                p->names[p->name_count].length = name_length;
                p->names[p->name_count].group = p->groups;
                p->name_count += 1;
            }
            node = bre_new_node(p, BRE_N_GROUP);
            p->nodes[node].value = p->groups;
        } else if (c == 'P' && d == '=') {
            /* (?P=name): a backreference */
            p->pos += 2;
            size_t start = p->pos;
            while (!bre_at_end(p) && bre_peek(p) != ')') {
                p->pos += 1;
            }
            if (bre_at_end(p)) {
                bre_fail(p, "Sequence (?P=... not terminated");
                return BRE_NO_NODE;
            }
            size_t name_length = p->pos - start;
            p->pos += 1;
            uint32_t group = 0;
            bool found = false;
            for (size_t k = 0; k < p->name_count; ++k) {
                if (p->names[k].length == name_length && memcmp(p->names[k].name, p->src + start, name_length) == 0) {
                    group = p->names[k].group;
                    found = true;
                }
            }
            if (!found && p->total_groups != BRE_INF) {
                bre_fail(p, "Reference to nonexistent named group");
                return BRE_NO_NODE;
            }
            uint32_t ref = bre_new_node(p, BRE_N_BACKREF);
            p->nodes[ref].value = group;
            p->nodes[ref].icase = (p->flags & BRE_I) != 0;
            return ref;
        } else if (c == 'P' && d == '>') {
            bre_fail(p, "recursion (?P>name) is not implemented");
            return BRE_NO_NODE;
        } else if (c == '|') {
            bre_fail(p, "branch reset (?|...) is not implemented");
            return BRE_NO_NODE;
        } else if (c == '{' || (c == '?' && d == '{') || (c == '*' && d == '{')) {
            bre_fail(p, "code in a pattern ((?{...}) and the like) is not implemented");
            return BRE_NO_NODE;
        } else if (c == '(') {
            bre_fail(p, "conditionals (?(...)...) are not implemented");
            return BRE_NO_NODE;
        } else if (c == 'R' || c == '&' || (c >= '0' && c <= '9') || ((c == '+' || c == '-') && d >= '0' && d <= '9')) {
            bre_fail(p, "recursion (?R), (?1), (?&name) is not implemented");
            return BRE_NO_NODE;
        } else if (c == '[') {
            bre_fail(p, "extended bracketed classes (?[...]) are not implemented");
            return BRE_NO_NODE;
        } else {
            unsigned f = p->flags;
            if (!bre_parse_flags(p, &f)) {
                return BRE_NO_NODE;
            }
            if (bre_peek(p) == ')') {
                /* (?i): for the rest of the enclosing group */
                p->pos += 1;
                p->flags = f;
                return BRE_NO_NODE;
            }
            p->pos += 1;
            body_flags = f;
        }
    } else if ((p->flags & BRE_FLAG_N) == 0) {
        if (p->groups >= BRE_GROUP_LIMIT) {
            bre_fail(p, "more than %u capture groups", BRE_GROUP_LIMIT);
            return BRE_NO_NODE;
        }
        p->groups += 1;
        node = bre_new_node(p, BRE_N_GROUP);
        p->nodes[node].value = p->groups;
    }
    if (p->failed) {
        return BRE_NO_NODE;
    }
    inner_parent = node;
    p->flags = body_flags;
    p->depth += 1;
    uint32_t body = bre_parse_alternation(p);
    p->depth -= 1;
    p->flags = saved_flags;
    if (p->failed) {
        return BRE_NO_NODE;
    }
    if (bre_peek(p) != ')') {
        p->pos = open_at;
        bre_fail(p, "Unmatched (");
        return BRE_NO_NODE;
    }
    p->pos += 1;
    if (inner_parent == BRE_NO_NODE) {
        return body;
    }
    bre_add_child(p, inner_parent, body);
    return inner_parent;
}

/* A {n}, {n,}, {n,m} or {,m} quantifier at p->pos (blanks allowed inside, as since Perl 5.34)? */
static bool bre_brace_quantifier(const BReParser *p, uint32_t *min, uint32_t *max, size_t *end, bool *too_big) {
    size_t i = p->pos;
    *too_big = false;
    if (i >= p->length || p->src[i] != '{') {
        return false;
    }
    i += 1;
    while (i < p->length && (p->src[i] == ' ' || p->src[i] == '\t')) {
        i += 1;
    }
    uint64_t lo = 0;
    size_t lo_digits = 0;
    while (i < p->length && p->src[i] >= '0' && p->src[i] <= '9') {
        if (lo <= BRE_REPEAT_LIMIT) {
            lo = lo * 10 + (uint64_t)(p->src[i] - '0');
        }
        lo_digits += 1;
        i += 1;
    }
    while (i < p->length && (p->src[i] == ' ' || p->src[i] == '\t')) {
        i += 1;
    }
    bool comma = false;
    uint64_t hi = 0;
    size_t hi_digits = 0;
    if (i < p->length && p->src[i] == ',') {
        comma = true;
        i += 1;
        while (i < p->length && (p->src[i] == ' ' || p->src[i] == '\t')) {
            i += 1;
        }
        while (i < p->length && p->src[i] >= '0' && p->src[i] <= '9') {
            if (hi <= BRE_REPEAT_LIMIT) {
                hi = hi * 10 + (uint64_t)(p->src[i] - '0');
            }
            hi_digits += 1;
            i += 1;
        }
        while (i < p->length && (p->src[i] == ' ' || p->src[i] == '\t')) {
            i += 1;
        }
    }
    if (i >= p->length || p->src[i] != '}') {
        return false;
    }
    if (lo_digits == 0 && hi_digits == 0) {
        return false;
    }
    *end = i + 1;
    if (lo > BRE_REPEAT_LIMIT || hi > BRE_REPEAT_LIMIT) {
        *too_big = true;
    }
    *min = (uint32_t)lo;
    if (!comma) {
        *max = (uint32_t)lo;
    } else if (hi_digits == 0) {
        *max = BRE_INF;
    } else {
        *max = (uint32_t)hi;
    }
    return true;
}

static bool bre_quantifier_here(BReParser *p) {
    char c = bre_peek(p);
    if (c == '*' || c == '+' || c == '?') {
        return true;
    }
    uint32_t min = 0;
    uint32_t max = 0;
    size_t end = 0;
    bool too_big = false;
    return bre_brace_quantifier(p, &min, &max, &end, &too_big);
}

static uint32_t bre_parse_quantifier(BReParser *p, uint32_t atom, bool letter_escape) {
    bre_skip_ignored(p);
    char c = bre_peek(p);
    uint32_t min = 0;
    uint32_t max = 0;
    if (c == '*') {
        min = 0;
        max = BRE_INF;
        p->pos += 1;
    } else if (c == '+') {
        min = 1;
        max = BRE_INF;
        p->pos += 1;
    } else if (c == '?') {
        min = 0;
        max = 1;
        p->pos += 1;
    } else if (c == '{') {
        size_t end = 0;
        bool too_big = false;
        if (!bre_brace_quantifier(p, &min, &max, &end, &too_big)) {
            if (letter_escape) {
                bre_fail(p, "Unescaped left brace in regex is illegal here");
            }
            return atom;
        }
        if (too_big) {
            bre_fail(p, "Quantifier in {,} bigger than %u", BRE_REPEAT_LIMIT);
            return atom;
        }
        p->pos = end;
    } else {
        return atom;
    }
    BReMode mode = BRE_GREEDY;
    bre_skip_ignored(p);
    if (bre_peek(p) == '?') {
        mode = BRE_LAZY;
        p->pos += 1;
    } else if (bre_peek(p) == '+') {
        mode = BRE_POSSESSIVE;
        p->pos += 1;
    }
    bre_skip_ignored(p);
    if (bre_quantifier_here(p)) {
        bre_fail(p, "Nested quantifiers");
        return atom;
    }
    if (max < min) {
        /* Perl only warns ("Can't do {n,m} with n > m"): the quantified atom never matches */
        uint32_t never = bre_new_node(p, BRE_N_LOOK);
        p->nodes[never].negative = true;
        bre_add_child(p, never, bre_new_node(p, BRE_N_EMPTY));
        return never;
    }
    uint32_t r = bre_new_node(p, BRE_N_REPEAT);
    p->nodes[r].min = min;
    p->nodes[r].max = max;
    p->nodes[r].mode = mode;
    bre_add_child(p, r, atom);
    return r;
}

static uint32_t bre_parse_atom(BReParser *p, bool *letter_escape) {
    *letter_escape = false;
    char c = bre_peek(p);
    switch (c) {
    case '(':
        p->pos += 1;
        return bre_parse_group(p);
    case '[':
        p->pos += 1;
        return bre_parse_class(p);
    case '.': {
        p->pos += 1;
        uint32_t n = bre_new_node(p, BRE_N_ANY);
        p->nodes[n].dotall = (p->flags & BRE_S) != 0;
        return n;
    }
    case '^': {
        p->pos += 1;
        uint32_t n = bre_new_node(p, BRE_N_ASSERT);
        if ((p->flags & BRE_M) != 0) {
            p->nodes[n].value = BRE_A_MBOL;
        } else {
            p->nodes[n].value = BRE_A_BOL;
        }
        return n;
    }
    case '$': {
        p->pos += 1;
        uint32_t n = bre_new_node(p, BRE_N_ASSERT);
        if ((p->flags & BRE_M) != 0) {
            p->nodes[n].value = BRE_A_MEOL;
        } else {
            p->nodes[n].value = BRE_A_EOL;
        }
        return n;
    }
    case '*':
    case '+':
    case '?':
        bre_fail(p, "Quantifier follows nothing");
        return BRE_NO_NODE;
    case '\\': {
        p->pos += 1;
        uint32_t cp = 0;
        BReItem item = bre_make_item(BRE_P_ANY, 0, false);
        uint32_t node = BRE_NO_NODE;
        BReEscapeKind kind = bre_parse_escape(p, false, &cp, &item, &node, letter_escape);
        if (p->failed) {
            return BRE_NO_NODE;
        }
        switch (kind) {
        case BRE_E_CHAR:
            return bre_char_node(p, cp);
        case BRE_E_ITEM:
            return bre_item_node(p, item);
        case BRE_E_NODE:
            return node;
        }
        return BRE_NO_NODE;
    }
    default:
        break;
    }
    uint32_t cp = bre_take_cp(p);
    return bre_char_node(p, cp);
}

static uint32_t bre_parse_concat(BReParser *p) {
    uint32_t cat = bre_new_node(p, BRE_N_CAT);
    for (;;) {
        bre_skip_ignored(p);
        if (p->failed || bre_at_end(p)) {
            break;
        }
        char c = bre_peek(p);
        if (c == '|' || c == ')') {
            break;
        }
        bool letter_escape = false;
        uint32_t atom = bre_parse_atom(p, &letter_escape);
        if (p->failed) {
            break;
        }
        if (atom == BRE_NO_NODE) {
            continue;
        }
        atom = bre_parse_quantifier(p, atom, letter_escape);
        if (p->failed) {
            break;
        }
        bre_add_child(p, cat, atom);
    }
    return cat;
}

static uint32_t bre_parse_alternation(BReParser *p) {
    uint32_t first = bre_parse_concat(p);
    if (p->failed || bre_peek(p) != '|') {
        return first;
    }
    uint32_t alt = bre_new_node(p, BRE_N_ALT);
    bre_add_child(p, alt, first);
    while (!p->failed && bre_peek(p) == '|') {
        p->pos += 1;
        uint32_t next = bre_parse_concat(p);
        bre_add_child(p, alt, next);
    }
    return alt;
}

static void bre_parser_free(BReParser *p, bool keep_classes) {
    free(p->nodes);
    p->nodes = NULL;
    if (!keep_classes) {
        for (size_t i = 0; i < p->class_count; ++i) {
            free(p->classes[i].ranges);
            free(p->classes[i].items);
        }
        free(p->classes);
    }
    p->classes = NULL;
    p->class_count = 0;
    p->node_count = 0;
}

static uint32_t bre_parse(BReParser *p) {
    uint32_t root = bre_parse_alternation(p);
    if (!p->failed && !bre_at_end(p)) {
        bre_fail(p, "Unmatched )");
    }
    return root;
}

/* ---------------------------------------------------------------------------------------------------------------------
 * Analysis and code generation
 */

static uint32_t bre_add_len(uint32_t a, uint32_t b) {
    if (a == BRE_INF || b == BRE_INF) {
        return BRE_INF;
    }
    uint64_t s = (uint64_t)a + b;
    if (s >= BRE_INF) {
        return BRE_INF;
    }
    return (uint32_t)s;
}

static uint32_t bre_mul_len(uint32_t a, uint32_t b) {
    if (a == 0 || b == 0) {
        return 0;
    }
    if (a == BRE_INF || b == BRE_INF) {
        return BRE_INF;
    }
    uint64_t s = (uint64_t)a * b;
    if (s >= BRE_INF) {
        return BRE_INF;
    }
    return (uint32_t)s;
}

static void bre_note_groups(BReNode *n, uint32_t first, uint32_t last) {
    if (first == 0) {
        return;
    }
    if (n->g_first == 0 || first < n->g_first) {
        n->g_first = first;
    }
    if (last > n->g_last) {
        n->g_last = last;
    }
}

/* Lengths and contained groups of every node (depth bounded by the parser's group nesting limit). */
static void bre_analyse(BReNode *nodes, uint32_t index) {
    BReNode *n = &nodes[index];
    n->g_first = 0;
    n->g_last = 0;
    for (uint32_t c = n->first_child; c != BRE_NO_NODE; c = nodes[c].next) {
        bre_analyse(nodes, c);
    }
    n = &nodes[index];
    switch (n->kind) {
    case BRE_N_EMPTY:
    case BRE_N_ASSERT:
        n->minlen = 0;
        n->maxlen = 0;
        break;
    case BRE_N_CHAR:
    case BRE_N_ANY:
    case BRE_N_CLASS:
        n->minlen = 1;
        n->maxlen = 1;
        break;
    case BRE_N_BACKREF:
        n->minlen = 0;
        n->maxlen = BRE_INF;
        break;
    case BRE_N_GRAPHEME:
        n->minlen = 1;
        n->maxlen = BRE_INF;
        break;
    case BRE_N_CAT:
        n->minlen = 0;
        n->maxlen = 0;
        for (uint32_t c = n->first_child; c != BRE_NO_NODE; c = nodes[c].next) {
            n->minlen = bre_add_len(n->minlen, nodes[c].minlen);
            n->maxlen = bre_add_len(n->maxlen, nodes[c].maxlen);
            bre_note_groups(n, nodes[c].g_first, nodes[c].g_last);
        }
        break;
    case BRE_N_ALT: {
        bool first = true;
        for (uint32_t c = n->first_child; c != BRE_NO_NODE; c = nodes[c].next) {
            if (first || nodes[c].minlen < n->minlen) {
                n->minlen = nodes[c].minlen;
            }
            if (first || nodes[c].maxlen > n->maxlen) {
                n->maxlen = nodes[c].maxlen;
            }
            first = false;
            bre_note_groups(n, nodes[c].g_first, nodes[c].g_last);
        }
        break;
    }
    case BRE_N_GROUP: {
        BReNode *c = &nodes[n->first_child];
        n->minlen = c->minlen;
        n->maxlen = c->maxlen;
        bre_note_groups(n, n->value, n->value);
        bre_note_groups(n, c->g_first, c->g_last);
        break;
    }
    case BRE_N_REPEAT: {
        BReNode *c = &nodes[n->first_child];
        n->minlen = bre_mul_len(c->minlen, n->min);
        n->maxlen = bre_mul_len(c->maxlen, n->max);
        bre_note_groups(n, c->g_first, c->g_last);
        break;
    }
    case BRE_N_LOOK: {
        BReNode *c = &nodes[n->first_child];
        n->minlen = 0;
        n->maxlen = 0;
        bre_note_groups(n, c->g_first, c->g_last);
        break;
    }
    case BRE_N_ATOMIC: {
        BReNode *c = &nodes[n->first_child];
        n->minlen = c->minlen;
        n->maxlen = c->maxlen;
        bre_note_groups(n, c->g_first, c->g_last);
        break;
    }
    }
}

typedef struct {
    BRe *re;
    BReNode *nodes;
    uint32_t negative_ahead; /* depth of negative lookaheads around the node being compiled */
    bool failed;
    char *error;
    size_t error_size;
} BReCompiler;

static uint32_t bre_emit(BReCompiler *k, BReOp op, uint32_t a, uint32_t b, uint32_t c, uint32_t d, uint32_t mode) {
    BRe *re = k->re;
    if (re->program_length >= BRE_PROGRAM_LIMIT) {
        if (!k->failed) {
            bre_error(k->error, k->error_size, "biber regex: the compiled pattern is too large");
        }
        k->failed = true;
        return 0;
    }
    re->program = xgrow(re->program, &re->program_cap, re->program_length + 1, sizeof re->program[0], 16);
    BReInst *in = &re->program[re->program_length];
    in->op = op;
    in->a = a;
    in->b = b;
    in->c = c;
    in->d = d;
    in->mode = mode;
    re->program_length += 1;
    return (uint32_t)(re->program_length - 1);
}

static uint32_t bre_here(const BReCompiler *k) {
    return (uint32_t)k->re->program_length;
}

static void bre_compile_node(BReCompiler *k, uint32_t index);

/* The node inside non-capturing wrappers (?:...) of one element. */
static const BReNode *bre_unwrap(const BReNode *nodes, const BReNode *n) {
    while (n->kind == BRE_N_CAT && n->first_child != BRE_NO_NODE && n->first_child == n->last_child) {
        n = &nodes[n->first_child];
    }
    return n;
}

/* Whether the node is matched by one single-character instruction. */
static bool bre_single(const BReNode *n) {
    return n->kind == BRE_N_CHAR || n->kind == BRE_N_ANY || n->kind == BRE_N_CLASS;
}

static void bre_compile_single(BReCompiler *k, const BReNode *n) {
    switch (n->kind) {
    case BRE_N_CHAR:
        if (n->icase) {
            bre_emit(k, BRE_OP_CHARI, n->value, 0, 0, 0, 0);
        } else {
            bre_emit(k, BRE_OP_CHAR, n->value, 0, 0, 0, 0);
        }
        return;
    case BRE_N_ANY:
        if (n->dotall) {
            bre_emit(k, BRE_OP_ANY, 0, 0, 0, 0, 0);
        } else {
            bre_emit(k, BRE_OP_ANYNL, 0, 0, 0, 0, 0);
        }
        return;
    case BRE_N_CLASS:
        bre_emit(k, BRE_OP_CLASS, n->value, 0, 0, 0, 0);
        return;
    case BRE_N_EMPTY:
    case BRE_N_ASSERT:
    case BRE_N_CAT:
    case BRE_N_ALT:
    case BRE_N_GROUP:
    case BRE_N_REPEAT:
    case BRE_N_BACKREF:
    case BRE_N_LOOK:
    case BRE_N_ATOMIC:
    case BRE_N_GRAPHEME:
        break;
    }
}

static uint32_t bre_new_register(BReCompiler *k) {
    k->re->register_count += 1;
    return k->re->register_count - 1;
}

static void bre_compile_look(BReCompiler *k, uint32_t index, uint32_t length) {
    BReNode *n = &k->nodes[index];
    uint32_t reg = bre_new_register(k);
    uint32_t mode = 0;
    if (n->behind) {
        mode |= 1;
    }
    if (n->negative) {
        mode |= 2;
    }
    bool negative_ahead = n->negative && !n->behind;
    uint32_t begin = bre_emit(k, BRE_OP_LOOK_BEGIN, reg, length, 0, 0, mode);
    if (negative_ahead) {
        k->negative_ahead += 1;
    }
    bre_compile_node(k, n->first_child);
    if (negative_ahead) {
        k->negative_ahead -= 1;
    }
    bre_emit(k, BRE_OP_LOOK_END, reg, 0, 0, 0, 0);
    if (!k->failed) {
        k->re->program[begin].c = bre_here(k);
    }
}

/* The folded literal runs (two or more /i characters in a row) for the multi-character folding check. */
static void bre_note_fold_run(BReCompiler *k, uint32_t cat) {
    BRe *re = k->re;
    uint32_t c = k->nodes[cat].first_child;
    while (c != BRE_NO_NODE) {
        if (!(k->nodes[c].kind == BRE_N_CHAR && k->nodes[c].icase)) {
            c = k->nodes[c].next;
            continue;
        }
        size_t start = re->fold_runs_length;
        re->fold_runs = xgrow(re->fold_runs, &re->fold_runs_cap, re->fold_runs_length + 1, sizeof re->fold_runs[0], 16);
        re->fold_runs[re->fold_runs_length] = 0;
        re->fold_runs_length += 1;
        uint32_t count = 0;
        while (c != BRE_NO_NODE && k->nodes[c].kind == BRE_N_CHAR && k->nodes[c].icase) {
            re->fold_runs =
                xgrow(re->fold_runs, &re->fold_runs_cap, re->fold_runs_length + 1, sizeof re->fold_runs[0], 16);
            re->fold_runs[re->fold_runs_length] = k->nodes[c].value;
            re->fold_runs_length += 1;
            count += 1;
            c = k->nodes[c].next;
        }
        if (count < 2) {
            re->fold_runs_length = start;
        } else {
            re->fold_runs[start] = count;
        }
    }
}

static void bre_compile_node(BReCompiler *k, uint32_t index) {
    if (k->failed) {
        return;
    }
    BReNode *n = &k->nodes[index];
    switch (n->kind) {
    case BRE_N_EMPTY:
        return;
    case BRE_N_CHAR:
    case BRE_N_ANY:
    case BRE_N_CLASS:
        bre_compile_single(k, n);
        return;
    case BRE_N_ASSERT:
        bre_emit(k, BRE_OP_ASSERT, n->value, 0, 0, 0, 0);
        return;
    case BRE_N_GRAPHEME:
        bre_emit(k, BRE_OP_GRAPHEME, 0, 0, 0, 0, 0);
        return;
    case BRE_N_CAT:
        bre_note_fold_run(k, index);
        for (uint32_t c = n->first_child; c != BRE_NO_NODE; c = k->nodes[c].next) {
            bre_compile_node(k, c);
        }
        return;
    case BRE_N_ALT: {
        /* SPLIT body, next; body; JMP end; next: CLEAR (groups of the failed alternative); SPLIT ... */
        if (k->negative_ahead > 0) {
            bre_emit(k, BRE_OP_BARRIER, 0, 0, 0, 0, 0);
        }
        uint32_t jumps_head = BRE_NO_NODE;
        uint32_t previous = BRE_NO_NODE;
        for (uint32_t c = n->first_child; c != BRE_NO_NODE; c = k->nodes[c].next) {
            if (previous != BRE_NO_NODE && k->nodes[previous].g_first != 0) {
                bre_emit(k, BRE_OP_CLEAR, k->nodes[previous].g_first, k->nodes[previous].g_last, 0, 0, 0);
            }
            uint32_t split = BRE_NO_NODE;
            if (k->nodes[c].next != BRE_NO_NODE) {
                split = bre_emit(k, BRE_OP_SPLIT, 0, 0, 0, 0, 0);
                if (!k->failed) {
                    k->re->program[split].a = bre_here(k);
                }
            }
            bre_compile_node(k, c);
            if (k->nodes[c].next != BRE_NO_NODE) {
                /* chain the JMPs to the end through their b fields */
                uint32_t jmp = bre_emit(k, BRE_OP_JMP, 0, jumps_head, 0, 0, 0);
                jumps_head = jmp;
                if (!k->failed) {
                    k->re->program[split].b = bre_here(k);
                }
            }
            previous = c;
            if (k->failed) {
                return;
            }
        }
        uint32_t end = bre_here(k);
        while (jumps_head != BRE_NO_NODE && !k->failed) {
            uint32_t next = k->re->program[jumps_head].b;
            k->re->program[jumps_head].a = end;
            k->re->program[jumps_head].b = 0;
            jumps_head = next;
        }
        return;
    }
    case BRE_N_GROUP:
        bre_emit(k, BRE_OP_OPEN, n->value, 0, 0, 0, 0);
        bre_compile_node(k, n->first_child);
        bre_emit(k, BRE_OP_CLOSE, n->value, 0, 0, 0, 0);
        return;
    case BRE_N_BACKREF: {
        uint32_t icase = 0;
        if (n->icase) {
            icase = 1;
        }
        bre_emit(k, BRE_OP_BACKREF, n->value, 0, 0, 0, icase);
        return;
    }
    case BRE_N_ATOMIC: {
        uint32_t reg = bre_new_register(k);
        bre_emit(k, BRE_OP_ATOMIC_BEGIN, reg, 0, 0, 0, 0);
        bre_compile_node(k, n->first_child);
        bre_emit(k, BRE_OP_ATOMIC_END, reg, 0, 0, 0, 0);
        return;
    }
    case BRE_N_LOOK: {
        if (!n->behind) {
            bre_compile_look(k, index, 0);
            return;
        }
        BReNode *body = &k->nodes[n->first_child];
        if (body->minlen == body->maxlen) {
            if (body->maxlen > BRE_LOOKBEHIND_LIMIT) {
                bre_error(k->error, k->error_size, "biber regex: Lookbehind longer than %u not implemented",
                          BRE_LOOKBEHIND_LIMIT);
                k->failed = true;
                return;
            }
            bre_compile_look(k, index, body->maxlen);
            return;
        }
        /* (?<=a|bc): an alternation of fixed lengths, each tried as its own lookbehind; Perl tries the starts from the
         * farthest, so the longest alternatives first (in their order for one length) */
        bool fixed = body->kind == BRE_N_ALT;
        if (fixed) {
            for (uint32_t c = body->first_child; c != BRE_NO_NODE; c = k->nodes[c].next) {
                if (k->nodes[c].minlen != k->nodes[c].maxlen || k->nodes[c].maxlen > BRE_LOOKBEHIND_LIMIT) {
                    fixed = false;
                }
            }
        }
        if (!fixed) {
            bre_error(k->error, k->error_size, "biber regex: variable-length lookbehind is not implemented");
            k->failed = true;
            return;
        }
        bool negative = n->negative;
        uint32_t look_reg_mode = 1;
        if (negative) {
            look_reg_mode |= 2;
        }
        uint32_t longest = 0;
        uint32_t shortest = BRE_INF;
        uint32_t alternatives = 0;
        for (uint32_t c = body->first_child; c != BRE_NO_NODE; c = k->nodes[c].next) {
            if (k->nodes[c].maxlen > longest) {
                longest = k->nodes[c].maxlen;
            }
            if (k->nodes[c].maxlen < shortest) {
                shortest = k->nodes[c].maxlen;
            }
            alternatives += 1;
        }
        uint32_t jumps_head = BRE_NO_NODE;
        uint32_t emitted = 0;
        for (uint32_t length = longest + 1; length > shortest; --length) {
            for (uint32_t c = body->first_child; c != BRE_NO_NODE; c = k->nodes[c].next) {
                if (k->nodes[c].maxlen != length - 1) {
                    continue;
                }
                emitted += 1;
                uint32_t split = BRE_NO_NODE;
                bool last = emitted == alternatives;
                if (!negative && !last) {
                    split = bre_emit(k, BRE_OP_SPLIT, 0, 0, 0, 0, 0);
                    if (!k->failed) {
                        k->re->program[split].a = bre_here(k);
                    }
                }
                uint32_t reg = bre_new_register(k);
                uint32_t begin = bre_emit(k, BRE_OP_LOOK_BEGIN, reg, k->nodes[c].maxlen, 0, 0, look_reg_mode);
                bre_compile_node(k, c);
                bre_emit(k, BRE_OP_LOOK_END, reg, 0, 0, 0, 0);
                if (!k->failed) {
                    k->re->program[begin].c = bre_here(k);
                }
                if (!negative && !last) {
                    uint32_t jmp = bre_emit(k, BRE_OP_JMP, 0, jumps_head, 0, 0, 0);
                    jumps_head = jmp;
                    if (!k->failed) {
                        k->re->program[split].b = bre_here(k);
                    }
                }
                if (k->failed) {
                    return;
                }
            }
        }
        uint32_t end = bre_here(k);
        while (jumps_head != BRE_NO_NODE && !k->failed) {
            uint32_t next = k->re->program[jumps_head].b;
            k->re->program[jumps_head].a = end;
            k->re->program[jumps_head].b = 0;
            jumps_head = next;
        }
        return;
    }
    case BRE_N_REPEAT: {
        BReNode *body = &k->nodes[n->first_child];
        uint32_t min = n->min;
        uint32_t max = n->max;
        BReMode mode = n->mode;
        const BReNode *item = bre_unwrap(k->nodes, body);
        if (bre_single(item)) {
            bre_emit(k, BRE_OP_STAR, min, max, 0, 0, (uint32_t)mode);
            bre_compile_single(k, item);
            return;
        }
        uint32_t atomic_reg = BRE_NO_NODE;
        if (mode == BRE_POSSESSIVE) {
            atomic_reg = bre_new_register(k);
            bre_emit(k, BRE_OP_ATOMIC_BEGIN, atomic_reg, 0, 0, 0, 0);
            mode = BRE_GREEDY;
        }
        /* Perl's CURLYN and CURLYM: a body of a fixed length of at least one character, with no group or that is
         * exactly one group (the only one in it) */
        const BReNode *shape = bre_unwrap(k->nodes, body);
        bool fixed = body->minlen == body->maxlen && body->minlen >= 1;
        bool one_group = shape->kind == BRE_N_GROUP && shape->g_first == shape->value &&
                         shape->g_last == shape->value && shape->value <= 255;
        bool curlym = fixed && (body->g_first == 0 || one_group);
        if (k->negative_ahead > 0) {
            if (curlym) {
                bre_emit(k, BRE_OP_BARRIER, 0, 0, 0, 0, 0);
            } else if (body->g_first != 0) {
                bre_emit(k, BRE_OP_BARRIER, body->g_first, body->g_last, 0, 0, 1);
            }
        }
        uint32_t reg = bre_new_register(k);
        bre_emit(k, BRE_OP_LOOP_INIT, reg, 0, 0, 0, 0);
        uint32_t head = bre_emit(k, BRE_OP_LOOP, reg, min, max, 0, (uint32_t)mode);
        bre_compile_node(k, n->first_child);
        bre_emit(k, BRE_OP_LOOP_END, reg, head, 0, 0, 0);
        if (!k->failed) {
            k->re->program[head].d = bre_here(k);
        }
        /* with no iteration, the group of a CURLYN or CURLYM is unset */
        if (curlym && one_group) {
            bre_emit(k, BRE_OP_LOOP_UNSET, reg, shape->value, 0, 0, 0);
        }
        if (atomic_reg != BRE_NO_NODE) {
            bre_emit(k, BRE_OP_ATOMIC_END, atomic_reg, 0, 0, 0, 0);
        }
        return;
    }
    }
}

static void bre_free_classes(BReClass *classes, size_t count) {
    for (size_t i = 0; i < count; ++i) {
        free(classes[i].ranges);
        free(classes[i].items);
    }
    free(classes);
}

void bre_free(BRe *re) {
    if (re == NULL) {
        return;
    }
    free(re->program);
    bre_free_classes(re->classes, re->class_count);
    free(re->fold_runs);
    free(re);
}

size_t bre_group_count(const BRe *re) {
    return re->group_count;
}

BRe *bre_compile(const char *pattern, size_t length, unsigned flags, char *error, size_t error_size) {
    if (error != NULL && error_size > 0) {
        error[0] = 0;
    }
    if ((flags & ~(BRE_I | BRE_M | BRE_S | BRE_X)) != 0) {
        bre_error(error, error_size, "biber regex: unknown flags 0x%x", flags);
        return NULL;
    }
    if (length > BRE_PATTERN_LIMIT_BYTES) {
        bre_error(error, error_size, "biber regex: the pattern is longer than %zu bytes", BRE_PATTERN_LIMIT_BYTES);
        return NULL;
    }
    size_t bad = bre_utf8_check(pattern, length);
    if (bad != length) {
        bre_error(error, error_size, "biber regex: the pattern is not well-formed UTF-8 at byte %zu", bad);
        return NULL;
    }
    /* first pass: the number of groups (\10 is a backreference only with ten groups) and the group names */
    BReParser p;
    memset(&p, 0, sizeof p);
    p.src = pattern;
    p.length = length;
    p.flags = flags;
    p.total_groups = BRE_INF;
    p.collect_names = true;
    p.error = error;
    p.error_size = error_size;
    bre_parse(&p);
    uint32_t total = p.groups;
    BReName *names = p.names;
    size_t name_count = p.name_count;
    bool failed = p.failed;
    bre_parser_free(&p, false);
    if (failed) {
        for (size_t i = 0; i < name_count; ++i) {
            free(names[i].name);
        }
        free(names);
        return NULL;
    }
    memset(&p, 0, sizeof p);
    p.src = pattern;
    p.length = length;
    p.flags = flags;
    p.total_groups = total;
    p.names = names;
    p.name_count = name_count;
    p.collect_names = false;
    p.error = error;
    p.error_size = error_size;
    uint32_t root = bre_parse(&p);
    for (size_t i = 0; i < name_count; ++i) {
        free(names[i].name);
    }
    free(names);
    if (p.failed) {
        bre_parser_free(&p, false);
        return NULL;
    }
    bre_analyse(p.nodes, root);
    BRe *re = xcalloc(1, sizeof *re);
    re->group_count = total;
    re->classes = p.classes;
    re->class_count = p.class_count;
    BReCompiler k;
    memset(&k, 0, sizeof k);
    k.re = re;
    k.nodes = p.nodes;
    k.error = error;
    k.error_size = error_size;
    bre_compile_node(&k, root);
    bre_emit(&k, BRE_OP_MATCH, 0, 0, 0, 0, 0);
    bre_parser_free(&p, true);
    if (k.failed) {
        bre_free(re);
        return NULL;
    }
    if (re->program[0].op == BRE_OP_ASSERT && (re->program[0].a == BRE_A_BOS || re->program[0].a == BRE_A_BOL)) {
        re->anchored = true;
    }
    return re;
}

/* ---------------------------------------------------------------------------------------------------------------------
 * Matcher
 */

typedef enum {
    BRE_F_BRANCH,      /* resume at pc, pos */
    BRE_F_CAP,         /* undo: group pc had start x, end y */
    BRE_F_TMP,         /* undo: group pc had open position x */
    BRE_F_REG,         /* undo: register pc had x, y */
    BRE_F_STAR_GREEDY, /* give back one character: continuation pc, end pos, count x, min y */
    BRE_F_STAR_LAZY,   /* take one more: item pc, pos, count x, max y */
    BRE_F_LOOP_LAZY,   /* one more iteration: LOOP pc, pos, register x */
    BRE_F_MARK,        /* atomic group start: backtracking through it fails */
    BRE_F_LOOK,        /* lookaround start: exit pc, pos; x 1 when negative, y 1 when behind */
    BRE_F_BARRIER      /* see BRE_OP_BARRIER: backtracking through it forgets the kept captures */
} BReFrameKind;

typedef struct {
    BReFrameKind kind;
    uint32_t pc;
    size_t pos;
    size_t x;
    size_t y;
} BReFrame;

typedef struct {
    size_t a;
    size_t b;
} BReReg;

typedef struct {
    const BRe *re;
    const char *s;
    size_t n;
    size_t *cap_start;
    size_t *cap_end;
    size_t *cap_tmp;
    BReReg *regs;
    BReFrame *stack;
    size_t depth;
    size_t stack_cap;
    size_t steps;
    size_t minend; /* a match must end after this offset (BRE_UNSET: no constraint) */
    /* Perl does not restore the captures a failed negative lookahead body set (unless a construct inside forgets
     * them): the groups backtracking undid since the lookahead began, with the values they had, kept here to be set
     * again when the assertion holds. kept_at[g] is the entry of group g plus one (0: none); kept_call[g] the backtrack
     * that noted it, so that one backtrack keeps the latest value. */
    uint32_t *kept_group;
    size_t *kept_start;
    size_t *kept_end;
    size_t *kept_at;
    size_t *kept_call;
    size_t kept_count;
    size_t backtracks;
    bool failed;
    char *error;
    size_t error_size;
} BReExec;

static void bre_exec_init(BReExec *x, const BRe *re, const char *s, size_t n, char *error, size_t error_size) {
    memset(x, 0, sizeof *x);
    x->re = re;
    x->s = s;
    x->n = n;
    size_t groups = (size_t)re->group_count + 1;
    x->cap_start = xmalloc(groups * sizeof x->cap_start[0]);
    x->cap_end = xmalloc(groups * sizeof x->cap_end[0]);
    x->cap_tmp = xmalloc(groups * sizeof x->cap_tmp[0]);
    x->regs = xcalloc((size_t)re->register_count + 1, sizeof x->regs[0]);
    x->kept_group = xmalloc(groups * sizeof x->kept_group[0]);
    x->kept_start = xmalloc(groups * sizeof x->kept_start[0]);
    x->kept_end = xmalloc(groups * sizeof x->kept_end[0]);
    x->kept_at = xcalloc(groups, sizeof x->kept_at[0]);
    x->kept_call = xcalloc(groups, sizeof x->kept_call[0]);
    x->minend = BRE_UNSET;
    x->error = error;
    x->error_size = error_size;
}

static void bre_exec_free(BReExec *x) {
    free(x->cap_start);
    free(x->cap_end);
    free(x->cap_tmp);
    free(x->regs);
    free(x->kept_group);
    free(x->kept_start);
    free(x->kept_end);
    free(x->kept_at);
    free(x->kept_call);
    free(x->stack);
}

static void bre_kept_clear(BReExec *x) {
    for (size_t i = 0; i < x->kept_count; ++i) {
        x->kept_at[x->kept_group[i]] = 0;
    }
    x->kept_count = 0;
}

/* Forgets the kept value of group g. */
static void bre_kept_forget(BReExec *x, uint32_t g) {
    size_t at = x->kept_at[g];
    if (at == 0) {
        return;
    }
    size_t last = x->kept_count - 1;
    if (at - 1 != last) {
        uint32_t moved = x->kept_group[last];
        x->kept_group[at - 1] = moved;
        x->kept_start[at - 1] = x->kept_start[last];
        x->kept_end[at - 1] = x->kept_end[last];
        x->kept_at[moved] = at;
    }
    x->kept_at[g] = 0;
    x->kept_count = last;
}

/* Backtracking is about to undo group g: keeps its value (the first undo of a backtrack is the latest value). */
static void bre_kept_note(BReExec *x, uint32_t g) {
    if (x->kept_at[g] != 0 && x->kept_call[g] == x->backtracks) {
        return;
    }
    size_t at = x->kept_at[g];
    if (at == 0) {
        at = x->kept_count + 1;
        x->kept_count += 1;
        x->kept_at[g] = at;
        x->kept_group[at - 1] = g;
    }
    x->kept_start[at - 1] = x->cap_start[g];
    x->kept_end[at - 1] = x->cap_end[g];
    x->kept_call[g] = x->backtracks;
}

static bool bre_push(BReExec *x, BReFrameKind kind, uint32_t pc, size_t pos, size_t a, size_t b) {
    if (x->depth >= BRE_STACK_LIMIT) {
        if (!x->failed) {
            bre_error(x->error, x->error_size, "biber regex: the match needs more than %zu backtracking entries",
                      BRE_STACK_LIMIT);
        }
        x->failed = true;
        return false;
    }
    x->stack = xgrow(x->stack, &x->stack_cap, x->depth + 1, sizeof x->stack[0], 64);
    BReFrame *f = &x->stack[x->depth];
    f->kind = kind;
    f->pc = pc;
    f->pos = pos;
    f->x = a;
    f->y = b;
    x->depth += 1;
    return true;
}

static bool bre_step(BReExec *x) {
    x->steps += 1;
    if (x->steps > BRE_STEP_LIMIT) {
        if (!x->failed) {
            bre_error(x->error, x->error_size,
                      "biber regex: the match took more than %zu steps (catastrophic backtracking?)", BRE_STEP_LIMIT);
        }
        x->failed = true;
        return false;
    }
    return true;
}

/* Sets a capture group, recording the old value for backtracking. */
static bool bre_set_cap(BReExec *x, uint32_t group, size_t start, size_t end) {
    if (!bre_push(x, BRE_F_CAP, group, 0, x->cap_start[group], x->cap_end[group])) {
        return false;
    }
    x->cap_start[group] = start;
    x->cap_end[group] = end;
    return true;
}

static bool bre_set_reg(BReExec *x, uint32_t reg, size_t a, size_t b) {
    if (!bre_push(x, BRE_F_REG, reg, 0, x->regs[reg].a, x->regs[reg].b)) {
        return false;
    }
    x->regs[reg].a = a;
    x->regs[reg].b = b;
    return true;
}

/* Matches the single-character instruction at `pc` at *pos, moving *pos past the character. */
static bool bre_item(const BReExec *x, uint32_t pc, size_t *pos) {
    if (*pos >= x->n) {
        return false;
    }
    const BReInst *in = &x->re->program[pc];
    size_t p = *pos;
    uint32_t c = bre_next(x->s, x->n, &p);
    bool ok = false;
    switch (in->op) {
    case BRE_OP_CHAR:
        ok = c == in->a;
        break;
    case BRE_OP_CHARI:
        ok = bre_fold(c) == in->a;
        break;
    case BRE_OP_ANY:
        ok = true;
        break;
    case BRE_OP_ANYNL:
        ok = c != '\n';
        break;
    case BRE_OP_CLASS:
        ok = bre_class_test(&x->re->classes[in->a], c);
        break;
    case BRE_OP_ASSERT:
    case BRE_OP_STAR:
    case BRE_OP_SPLIT:
    case BRE_OP_JMP:
    case BRE_OP_CLEAR:
    case BRE_OP_OPEN:
    case BRE_OP_CLOSE:
    case BRE_OP_BACKREF:
    case BRE_OP_LOOP_INIT:
    case BRE_OP_LOOP:
    case BRE_OP_LOOP_END:
    case BRE_OP_LOOP_UNSET:
    case BRE_OP_ATOMIC_BEGIN:
    case BRE_OP_ATOMIC_END:
    case BRE_OP_LOOK_BEGIN:
    case BRE_OP_LOOK_END:
    case BRE_OP_GRAPHEME:
    case BRE_OP_BARRIER:
    case BRE_OP_MATCH:
        ok = false;
        break;
    }
    if (ok) {
        *pos = p;
    }
    return ok;
}

static bool bre_word_before(const BReExec *x, size_t pos) {
    if (pos == 0) {
        return false;
    }
    size_t p = bre_prev(x->s, pos);
    return bre_is_word(bre_next(x->s, x->n, &p));
}

static bool bre_word_at(const BReExec *x, size_t pos) {
    if (pos >= x->n) {
        return false;
    }
    size_t p = pos;
    return bre_is_word(bre_next(x->s, x->n, &p));
}

static bool bre_assert(const BReExec *x, uint32_t kind, size_t pos) {
    switch ((BReAssert)kind) {
    case BRE_A_BOL:
    case BRE_A_BOS:
        return pos == 0;
    case BRE_A_MBOL:
        return pos == 0 || (x->s[pos - 1] == '\n' && pos < x->n);
    case BRE_A_EOL:
        return pos == x->n || (pos + 1 == x->n && x->s[pos] == '\n');
    case BRE_A_MEOL:
        return pos == x->n || x->s[pos] == '\n';
    case BRE_A_EOS:
        return pos == x->n;
    case BRE_A_WORDB:
        return bre_word_before(x, pos) != bre_word_at(x, pos);
    case BRE_A_NWORDB:
        return bre_word_before(x, pos) == bre_word_at(x, pos);
    }
    return false;
}

/* A backreference at *pos; returns -1 on error (multi-character foldings). */
static int bre_backref(BReExec *x, uint32_t group, bool icase, size_t *pos) {
    size_t start = x->cap_start[group];
    size_t end = x->cap_end[group];
    if (end == BRE_UNSET || start == BRE_UNSET) {
        return 0;
    }
    if (!icase) {
        size_t length = end - start;
        if (x->n - *pos < length) {
            return 0;
        }
        if (memcmp(x->s + start, x->s + *pos, length) != 0) {
            return 0;
        }
        *pos += length;
        return 1;
    }
    size_t a = start;
    size_t b = *pos;
    while (a < end) {
        if (b >= x->n) {
            return 0;
        }
        uint32_t ca = bre_next(x->s, x->n, &a);
        uint32_t cb = bre_next(x->s, x->n, &b);
        uint32_t fold[4];
        size_t count = 0;
        if (bre_multi_fold(ca, fold, &count) || bre_multi_fold(cb, fold, &count)) {
            if (!x->failed) {
                bre_error(x->error, x->error_size,
                          "biber regex: a case-insensitive backreference over a character whose case folding is several "
                          "characters is not implemented");
            }
            x->failed = true;
            return -1;
        }
        if (bre_fold(ca) != bre_fold(cb)) {
            return 0;
        }
    }
    *pos = b;
    return 1;
}

/* Drops the choice points from stack entry `mark` up, keeping the undo entries (an atomic group or lookaround that
 * matched cannot be backtracked into, but what it set must still be undone by backtracking further out). */
static void bre_cut(BReExec *x, size_t mark) {
    size_t w = mark;
    for (size_t i = mark; i < x->depth; ++i) {
        BReFrameKind kind = x->stack[i].kind;
        if (kind == BRE_F_CAP || kind == BRE_F_TMP || kind == BRE_F_REG) {
            x->stack[w] = x->stack[i];
            w += 1;
        }
    }
    x->depth = w;
}

static void bre_undo(BReExec *x, const BReFrame *f) {
    switch (f->kind) {
    case BRE_F_CAP:
        x->cap_start[f->pc] = f->x;
        x->cap_end[f->pc] = f->y;
        return;
    case BRE_F_TMP:
        x->cap_tmp[f->pc] = f->x;
        return;
    case BRE_F_REG:
        x->regs[f->pc].a = f->x;
        x->regs[f->pc].b = f->y;
        return;
    case BRE_F_BRANCH:
    case BRE_F_STAR_GREEDY:
    case BRE_F_STAR_LAZY:
    case BRE_F_LOOP_LAZY:
    case BRE_F_MARK:
    case BRE_F_LOOK:
    case BRE_F_BARRIER:
        return;
    }
}

/* Pops entries, undoing, down to and including entry `mark`. */
static void bre_unwind(BReExec *x, size_t mark) {
    while (x->depth > mark) {
        x->depth -= 1;
        bre_undo(x, &x->stack[x->depth]);
    }
}

/* Backtracks to the latest choice point. Returns false when there is none (or on error, x->failed). */
static bool bre_backtrack(BReExec *x, uint32_t *pc, size_t *pos) {
    x->backtracks += 1;
    while (x->depth > 0) {
        if (!bre_step(x)) {
            return false;
        }
        x->depth -= 1;
        BReFrame f = x->stack[x->depth];
        switch (f.kind) {
        case BRE_F_BRANCH:
            *pc = f.pc;
            *pos = f.pos;
            return true;
        case BRE_F_CAP:
            bre_kept_note(x, f.pc);
            bre_undo(x, &f);
            break;
        case BRE_F_TMP:
        case BRE_F_REG:
            bre_undo(x, &f);
            break;
        case BRE_F_BARRIER: {
            const BReInst *barrier = &x->re->program[f.pc];
            if (barrier->mode == 0) {
                bre_kept_clear(x);
                break;
            }
            for (uint32_t g = barrier->a; g <= barrier->b; ++g) {
                bre_kept_forget(x, g);
            }
            break;
        }
        case BRE_F_STAR_GREEDY: {
            size_t p = bre_prev(x->s, f.pos);
            size_t count = f.x - 1;
            if (count > f.y) {
                if (!bre_push(x, BRE_F_STAR_GREEDY, f.pc, p, count, f.y)) {
                    return false;
                }
            }
            *pc = f.pc;
            *pos = p;
            return true;
        }
        case BRE_F_STAR_LAZY: {
            size_t p = f.pos;
            if (!bre_item(x, f.pc, &p)) {
                break;
            }
            size_t count = f.x + 1;
            if (count < f.y) {
                if (!bre_push(x, BRE_F_STAR_LAZY, f.pc, p, count, f.y)) {
                    return false;
                }
            }
            *pc = f.pc + 1;
            *pos = p;
            return true;
        }
        case BRE_F_LOOP_LAZY: {
            uint32_t reg = (uint32_t)f.x;
            if (!bre_set_reg(x, reg, x->regs[reg].a, f.pos)) {
                return false;
            }
            *pc = f.pc + 1;
            *pos = f.pos;
            return true;
        }
        case BRE_F_MARK:
            break;
        case BRE_F_LOOK:
            if (f.x == 1) {
                /* the body of a negative lookaround failed: the assertion holds, and after a lookahead the captures
                 * its body set stay as Perl leaves them */
                if (f.y == 0) {
                    for (size_t i = 0; i < x->kept_count; ++i) {
                        uint32_t g = x->kept_group[i];
                        if (x->cap_start[g] == x->kept_start[i] && x->cap_end[g] == x->kept_end[i]) {
                            continue;
                        }
                        if (!bre_set_cap(x, g, x->kept_start[i], x->kept_end[i])) {
                            return false;
                        }
                    }
                }
                bre_kept_clear(x);
                *pc = f.pc;
                *pos = f.pos;
                return true;
            }
            break;
        }
    }
    return false;
}

/* Runs the program from `start`. Returns 1 on a match (captures set, group 0 included), 0 for none, -1 on error. */
static int bre_run(BReExec *x, size_t start) {
    const BRe *re = x->re;
    for (uint32_t g = 0; g <= re->group_count; ++g) {
        x->cap_start[g] = BRE_UNSET;
        x->cap_end[g] = BRE_UNSET;
        x->cap_tmp[g] = BRE_UNSET;
    }
    bre_kept_clear(x);
    x->depth = 0;
    uint32_t pc = 0;
    size_t pos = start;
    for (;;) {
        if (!bre_step(x)) {
            return -1;
        }
        const BReInst *in = &re->program[pc];
        bool ok = true;
        switch (in->op) {
        case BRE_OP_CHAR:
        case BRE_OP_CHARI:
        case BRE_OP_ANY:
        case BRE_OP_ANYNL:
        case BRE_OP_CLASS:
            ok = bre_item(x, pc, &pos);
            pc += 1;
            break;
        case BRE_OP_ASSERT:
            ok = bre_assert(x, in->a, pos);
            pc += 1;
            break;
        case BRE_OP_STAR: {
            size_t min = in->a;
            size_t max = in->b;
            if (in->b == BRE_INF) {
                max = SIZE_MAX;
            }
            size_t count = 0;
            size_t p = pos;
            if ((BReMode)in->mode == BRE_LAZY) {
                while (count < min && bre_item(x, pc + 1, &p)) {
                    count += 1;
                }
                if (count < min) {
                    ok = false;
                    break;
                }
                if (count < max) {
                    if (!bre_push(x, BRE_F_STAR_LAZY, pc + 1, p, count, max)) {
                        return -1;
                    }
                }
                pos = p;
                pc += 2;
                break;
            }
            while (count < max && bre_item(x, pc + 1, &p)) {
                count += 1;
                if ((count & 1023) == 0 && !bre_step(x)) {
                    return -1;
                }
            }
            if (count < min) {
                ok = false;
                break;
            }
            if ((BReMode)in->mode == BRE_GREEDY && count > min) {
                if (!bre_push(x, BRE_F_STAR_GREEDY, pc + 2, p, count, min)) {
                    return -1;
                }
            }
            pos = p;
            pc += 2;
            break;
        }
        case BRE_OP_SPLIT:
            if (!bre_push(x, BRE_F_BRANCH, in->b, pos, 0, 0)) {
                return -1;
            }
            pc = in->a;
            break;
        case BRE_OP_JMP:
            pc = in->a;
            break;
        case BRE_OP_CLEAR:
            for (uint32_t g = in->a; g <= in->b; ++g) {
                if (x->cap_end[g] != BRE_UNSET || x->cap_start[g] != BRE_UNSET) {
                    if (!bre_set_cap(x, g, BRE_UNSET, BRE_UNSET)) {
                        return -1;
                    }
                }
            }
            pc += 1;
            break;
        case BRE_OP_OPEN:
            if (!bre_push(x, BRE_F_TMP, in->a, 0, x->cap_tmp[in->a], 0)) {
                return -1;
            }
            x->cap_tmp[in->a] = pos;
            pc += 1;
            break;
        case BRE_OP_CLOSE:
            if (!bre_set_cap(x, in->a, x->cap_tmp[in->a], pos)) {
                return -1;
            }
            pc += 1;
            break;
        case BRE_OP_BACKREF: {
            int r = bre_backref(x, in->a, in->mode != 0, &pos);
            if (r < 0) {
                return -1;
            }
            ok = r == 1;
            pc += 1;
            break;
        }
        case BRE_OP_LOOP_INIT:
            if (!bre_set_reg(x, in->a, 0, BRE_UNSET)) {
                return -1;
            }
            pc += 1;
            break;
        case BRE_OP_LOOP: {
            uint32_t reg = in->a;
            size_t count = x->regs[reg].a;
            size_t max = in->c;
            if (in->c == BRE_INF) {
                max = SIZE_MAX;
            }
            if (count < in->b) {
                if (!bre_set_reg(x, reg, count, pos)) {
                    return -1;
                }
                pc += 1;
                break;
            }
            if (x->regs[reg].b == pos) {
                /* the last iteration matched the empty string: no more */
                pc = in->d;
                break;
            }
            if ((BReMode)in->mode == BRE_LAZY) {
                if (count < max) {
                    if (!bre_push(x, BRE_F_LOOP_LAZY, pc, pos, reg, 0)) {
                        return -1;
                    }
                }
                pc = in->d;
                break;
            }
            if (count < max) {
                if (!bre_set_reg(x, reg, count, pos)) {
                    return -1;
                }
                if (!bre_push(x, BRE_F_BRANCH, in->d, pos, 0, 0)) {
                    return -1;
                }
                pc += 1;
                break;
            }
            pc = in->d;
            break;
        }
        case BRE_OP_LOOP_END:
            if (!bre_set_reg(x, in->a, x->regs[in->a].a + 1, x->regs[in->a].b)) {
                return -1;
            }
            pc = in->b;
            break;
        case BRE_OP_LOOP_UNSET:
            if (x->regs[in->a].a == 0 && (x->cap_end[in->b] != BRE_UNSET || x->cap_start[in->b] != BRE_UNSET)) {
                if (!bre_set_cap(x, in->b, BRE_UNSET, BRE_UNSET)) {
                    return -1;
                }
            }
            pc += 1;
            break;
        case BRE_OP_ATOMIC_BEGIN:
            if (!bre_set_reg(x, in->a, x->depth + 1, 0)) {
                return -1;
            }
            if (!bre_push(x, BRE_F_MARK, pc, pos, 0, 0)) {
                return -1;
            }
            pc += 1;
            break;
        case BRE_OP_ATOMIC_END:
            bre_cut(x, x->regs[in->a].a);
            pc += 1;
            break;
        case BRE_OP_LOOK_BEGIN: {
            bool behind = (in->mode & 1) != 0;
            bool negative = (in->mode & 2) != 0;
            size_t from = pos;
            if (behind) {
                bool room = true;
                for (uint32_t k = 0; k < in->b; ++k) {
                    if (from == 0) {
                        room = false;
                        break;
                    }
                    from = bre_prev(x->s, from);
                }
                if (!room) {
                    if (negative) {
                        pc = in->c;
                    } else {
                        ok = false;
                    }
                    break;
                }
            }
            if (!bre_set_reg(x, in->a, x->depth + 1, pos)) {
                return -1;
            }
            size_t negative_flag = 0;
            if (negative) {
                negative_flag = 1;
            }
            size_t behind_flag = 0;
            if (behind) {
                behind_flag = 1;
            }
            if (!bre_push(x, BRE_F_LOOK, in->c, pos, negative_flag, behind_flag)) {
                return -1;
            }
            if (negative && !behind) {
                bre_kept_clear(x);
            }
            pos = from;
            pc += 1;
            break;
        }
        case BRE_OP_LOOK_END: {
            size_t mark = x->regs[in->a].a;
            size_t origin = x->regs[in->a].b;
            const BReFrame *look = &x->stack[mark];
            bool negative = look->x == 1;
            bool behind = look->y == 1;
            uint32_t exit_pc = look->pc;
            if (behind && pos != origin) {
                /* a lookbehind body must end where the assertion is: try another way through it */
                ok = false;
                break;
            }
            if (negative) {
                bre_unwind(x, mark);
                ok = false;
                break;
            }
            bre_cut(x, mark);
            pos = origin;
            pc = exit_pc;
            break;
        }
        case BRE_OP_GRAPHEME:
            if (pos >= x->n) {
                ok = false;
                break;
            }
            pos = bu_perl_gcb_end(x->s, x->n, pos);
            pc += 1;
            break;
        case BRE_OP_BARRIER:
            if (!bre_push(x, BRE_F_BARRIER, pc, pos, 0, 0)) {
                return -1;
            }
            pc += 1;
            break;
        case BRE_OP_MATCH:
            if (x->minend != BRE_UNSET && pos <= x->minend) {
                ok = false;
                break;
            }
            x->cap_start[0] = start;
            x->cap_end[0] = pos;
            return 1;
        }
        if (!ok) {
            if (!bre_backtrack(x, &pc, &pos)) {
                if (x->failed) {
                    return -1;
                }
                return 0;
            }
        }
    }
}

/* The leftmost match at or after `start`. */
static int bre_search(BReExec *x, size_t start) {
    size_t s = start;
    for (;;) {
        int r = bre_run(x, s);
        if (r != 0) {
            return r;
        }
        if (s >= x->n || x->re->anchored) {
            return 0;
        }
        bre_next(x->s, x->n, &s);
    }
}

/* Checks the subject, and refuses a subject character whose full case folding is several characters when such a
 * folding could take part in matching a /i literal run (Perl would match "ss" against ß there). */
static bool bre_check_subject(const BRe *re, const char *s, size_t n, char *error, size_t error_size) {
    size_t bad = bre_utf8_check(s, n);
    if (bad != n) {
        bre_error(error, error_size, "biber regex: the text is not well-formed UTF-8 at byte %zu", bad);
        return false;
    }
    if (re->fold_runs_length == 0) {
        return true;
    }
    size_t pos = 0;
    while (pos < n) {
        uint32_t c = bre_next(s, n, &pos);
        uint32_t fold[4];
        size_t count = 0;
        if (!bre_multi_fold(c, fold, &count)) {
            continue;
        }
        size_t r = 0;
        while (r < re->fold_runs_length) {
            size_t run_length = re->fold_runs[r];
            const uint32_t *run = re->fold_runs + r + 1;
            for (size_t i = 0; i + count <= run_length; ++i) {
                bool same = true;
                for (size_t j = 0; j < count && same; ++j) {
                    same = run[i + j] == fold[j];
                }
                if (same) {
                    bre_error(error, error_size,
                              "biber regex: matching U+%04X case-insensitively against its multi-character case folding "
                              "is not implemented",
                              (unsigned)c);
                    return false;
                }
            }
            r += run_length + 1;
        }
    }
    return true;
}

static void bre_fill_match(const BReExec *x, BReMatch *out) {
    size_t count = (size_t)x->re->group_count + 1;
    out->spans = xrealloc(out->spans, count * sizeof out->spans[0]);
    out->count = count;
    for (size_t g = 0; g < count; ++g) {
        if (x->cap_end[g] == BRE_UNSET || x->cap_start[g] == BRE_UNSET) {
            out->spans[g].start = BRE_UNSET;
            out->spans[g].end = BRE_UNSET;
        } else {
            out->spans[g].start = x->cap_start[g];
            out->spans[g].end = x->cap_end[g];
        }
    }
}

bool bre_subject_ok(const BRe *re, const char *subject, size_t length, char *error, size_t error_size) {
    if (error != NULL && error_size > 0) {
        error[0] = 0;
    }
    return bre_check_subject(re, subject, length, error, error_size);
}

int bre_match(const BRe *re, const char *subject, size_t length, size_t start, BReMatch *out, char *error,
              size_t error_size) {
    if (!bre_subject_ok(re, subject, length, error, error_size)) {
        return -1;
    }
    return bre_match_checked(re, subject, length, start, out, error, error_size);
}

int bre_match_checked(const BRe *re, const char *subject, size_t length, size_t start, BReMatch *out, char *error,
                      size_t error_size) {
    if (error != NULL && error_size > 0) {
        error[0] = 0;
    }
    if (start > length) {
        bre_error(error, error_size, "biber regex: the start offset %zu is past the end of the text", start);
        return -1;
    }
    if (start < length && ((uint8_t)subject[start] & 0xC0) == 0x80) {
        bre_error(error, error_size, "biber regex: the start offset %zu is inside a character", start);
        return -1;
    }
    BReExec x;
    bre_exec_init(&x, re, subject, length, error, error_size);
    int r = bre_search(&x, start);
    if (r == 1) {
        bre_fill_match(&x, out);
    }
    bre_exec_free(&x);
    return r;
}

void bre_match_free(BReMatch *match) {
    free(match->spans);
    match->spans = NULL;
    match->count = 0;
}

/* Calls `each` for every match of m//g or s///g, in order. */
typedef bool (*BReEach)(const BReExec *x, void *context);

static bool bre_each_match(const BRe *re, const char *subject, size_t length, bool global, BReEach each, void *context,
                           char *error, size_t error_size) {
    if (!bre_check_subject(re, subject, length, error, error_size)) {
        return false;
    }
    BReExec x;
    bre_exec_init(&x, re, subject, length, error, error_size);
    size_t pos = 0;
    bool ok = true;
    for (;;) {
        int r = bre_search(&x, pos);
        if (r < 0) {
            ok = false;
            break;
        }
        if (r == 0) {
            break;
        }
        if (!each(&x, context)) {
            ok = false;
            break;
        }
        if (!global) {
            break;
        }
        size_t start = x.cap_start[0];
        size_t end = x.cap_end[0];
        if (start == end) {
            /* an empty match: the next one must end after it (pp_match's and pp_subst's minend) */
            x.minend = end;
        } else {
            x.minend = BRE_UNSET;
        }
        pos = end;
        if (pos > length) {
            break;
        }
    }
    bre_exec_free(&x);
    return ok;
}

typedef struct {
    BReSpan *spans;
    size_t count;
    size_t cap;
} BReSpanList;

static bool bre_collect(const BReExec *x, void *context) {
    BReSpanList *list = context;
    uint32_t groups = x->re->group_count;
    uint32_t first = 1;
    uint32_t last = groups;
    if (groups == 0) {
        first = 0;
        last = 0;
    }
    for (uint32_t g = first; g <= last; ++g) {
        list->spans = xgrow(list->spans, &list->cap, list->count + 1, sizeof list->spans[0], 8);
        BReSpan *span = &list->spans[list->count];
        if (x->cap_end[g] == BRE_UNSET || x->cap_start[g] == BRE_UNSET) {
            span->start = BRE_UNSET;
            span->end = BRE_UNSET;
        } else {
            span->start = x->cap_start[g];
            span->end = x->cap_end[g];
        }
        list->count += 1;
    }
    return true;
}

bool bre_match_all(const BRe *re, const char *subject, size_t length, BReSpan **spans, size_t *count, char *error,
                   size_t error_size) {
    if (error != NULL && error_size > 0) {
        error[0] = 0;
    }
    BReSpanList list;
    memset(&list, 0, sizeof list);
    bool ok = bre_each_match(re, subject, length, true, bre_collect, &list, error, error_size);
    if (!ok) {
        free(list.spans);
        *spans = NULL;
        *count = 0;
        return false;
    }
    *spans = list.spans;
    *count = list.count;
    return true;
}

/* ---------------------------------------------------------------------------------------------------------------------
 * Replacement: the double-quoted string of s///ee
 */

typedef enum {
    BRE_T_TEXT,  /* text[a, a + b) of the template's literal buffer */
    BRE_T_GROUP, /* $n: a = n */
    BRE_T_MATCH, /* $& */
    BRE_T_PRE,   /* $` */
    BRE_T_POST,  /* $' */
    BRE_T_OPEN,  /* a case modifier: a = 'L', 'U', 'F', 'Q', 'l' or 'u' */
    BRE_T_CLOSE
} BReTKind;

typedef struct {
    BReTKind kind;
    size_t a;
    size_t b;
} BReTItem;

typedef struct {
    BReTItem *items;
    size_t count;
    size_t cap;
    BStr text;
} BReTemplate;

static void bre_t_add(BReTemplate *t, BReTKind kind, size_t a, size_t b) {
    t->items = xgrow(t->items, &t->cap, t->count + 1, sizeof t->items[0], 8);
    t->items[t->count].kind = kind;
    t->items[t->count].a = a;
    t->items[t->count].b = b;
    t->count += 1;
}

/* Appends one character to the template's literal text (merged with a literal just before). */
static void bre_t_add_cp(BReTemplate *t, uint32_t cp) {
    size_t at = t->text.length;
    bstr_add_cp(&t->text, cp);
    size_t added = t->text.length - at;
    if (t->count > 0 && t->items[t->count - 1].kind == BRE_T_TEXT &&
        t->items[t->count - 1].a + t->items[t->count - 1].b == at) {
        t->items[t->count - 1].b += added;
        return;
    }
    bre_t_add(t, BRE_T_TEXT, at, added);
}

static void bre_template_free(BReTemplate *t) {
    free(t->items);
    bstr_free(&t->text);
    memset(t, 0, sizeof *t);
}

static bool bre_t_fail(char *error, size_t error_size, const char *what) {
    bre_error(error, error_size, "biber regex: in the replacement, %s", what);
    return false;
}

/* Parses the replacement as the body of a Perl double-quoted string (toke.c's scan_const and its case modifiers:
 * \L\u is read as \u\L and \U\l as \l\U; a new \L, \U or \F first closes the levels up to the last \L, \U or \F; \E
 * closes one level and is used up by \L \U \Q \F but passes through \l and \u to close the next; "\X\E" does nothing). */
static bool bre_parse_template(const char *source, size_t n, BReTemplate *t, char *error, size_t error_size) {
    size_t bad = bre_utf8_check(source, n);
    if (bad != n) {
        bre_error(error, error_size, "biber regex: the replacement is not well-formed UTF-8 at byte %zu", bad);
        return false;
    }
    char *s = xmalloc(n + 1);
    memcpy(s, source, n);
    s[n] = 0;
    char stack[BRE_CASEMOD_LIMIT];
    size_t depth = 0;
    size_t i = 0;
    bool ok = true;
    while (i < n && ok) {
        char c = s[i];
        if (c == '\\') {
            if (i + 1 >= n) {
                ok = bre_t_fail(error, error_size, "a final backslash escapes the closing quote (not valid Perl)");
                break;
            }
            char d = s[i + 1];
            if (d == 'L' || d == 'U' || d == 'F' || d == 'Q' || d == 'l' || d == 'u') {
                if (i + 3 < n && s[i + 2] == '\\' && s[i + 3] == 'E') {
                    i += 4;
                    continue;
                }
                if (i + 3 < n && s[i + 2] == '\\' && ((d == 'L' && s[i + 3] == 'u') || (d == 'U' && s[i + 3] == 'l'))) {
                    s[i + 1] = s[i + 3];
                    s[i + 3] = d;
                    d = s[i + 1];
                }
                if (d == 'L' || d == 'U' || d == 'F') {
                    bool open = false;
                    for (size_t k = 0; k < depth; ++k) {
                        if (stack[k] == 'L' || stack[k] == 'U' || stack[k] == 'F') {
                            open = true;
                        }
                    }
                    if (open && t->count > 0 && t->items[t->count - 1].kind == BRE_T_OPEN) {
                        /* toke.c closes the open \L, \U or \F first, which leaves the modifier just opened empty:
                         * a syntax error */
                        ok = bre_t_fail(error, error_size,
                                        "\\L, \\U or \\F right after another case modifier is a syntax error");
                        break;
                    }
                    if (open) {
                        depth -= 1;
                        bre_t_add(t, BRE_T_CLOSE, 0, 0);
                        continue;
                    }
                }
                if (depth >= BRE_CASEMOD_LIMIT) {
                    ok = bre_t_fail(error, error_size, "too many nested case modifiers");
                    break;
                }
                stack[depth] = d;
                depth += 1;
                bre_t_add(t, BRE_T_OPEN, (size_t)(unsigned char)d, 0);
                i += 2;
                continue;
            }
            if (d == 'E') {
                if (depth == 0) {
                    i += 2;
                    continue;
                }
                depth -= 1;
                char top = stack[depth];
                bre_t_add(t, BRE_T_CLOSE, 0, 0);
                if (top == 'L' || top == 'U' || top == 'Q' || top == 'F') {
                    i += 2;
                }
                continue;
            }
            i += 2;
            uint32_t cp = 0;
            switch (d) {
            case 'n':
                cp = 0x0A;
                break;
            case 't':
                cp = 0x09;
                break;
            case 'r':
                cp = 0x0D;
                break;
            case 'f':
                cp = 0x0C;
                break;
            case 'b':
                cp = 0x08;
                break;
            case 'a':
                cp = 0x07;
                break;
            case 'e':
                cp = 0x1B;
                break;
            case '0':
            case '1':
            case '2':
            case '3':
            case '4':
            case '5':
            case '6':
            case '7': {
                uint32_t v = (uint32_t)(d - '0');
                for (int k = 0; k < 2 && i < n && s[i] >= '0' && s[i] <= '7'; ++k) {
                    v = v * 8 + (uint32_t)(s[i] - '0');
                    i += 1;
                }
                cp = v;
                break;
            }
            case 'o':
            case 'x':
            case 'N': {
                unsigned base = 16;
                if (d == 'o') {
                    base = 8;
                }
                if (d == 'x' && (i >= n || s[i] != '{')) {
                    uint32_t v = 0;
                    for (int k = 0; k < 2 && i < n && bre_is_hex(s[i]); ++k) {
                        v = v * 16 + bre_hex_value(s[i]);
                        i += 1;
                    }
                    cp = v;
                    break;
                }
                if (i >= n || s[i] != '{') {
                    ok = bre_t_fail(error, error_size, "\\o and \\N need braces");
                    break;
                }
                i += 1;
                if (d == 'N') {
                    if (i + 1 >= n || s[i] != 'U' || s[i + 1] != '+') {
                        ok = bre_t_fail(error, error_size, "\\N{NAME} (a character by name) is not implemented");
                        break;
                    }
                    i += 2;
                }
                uint64_t v = 0;
                size_t digits = 0;
                while (i < n && s[i] != '}') {
                    bool digit = false;
                    if (base == 16) {
                        digit = bre_is_hex(s[i]);
                    } else {
                        digit = s[i] >= '0' && s[i] <= '7';
                    }
                    if (!digit) {
                        break;
                    }
                    v = v * base + bre_hex_value(s[i]);
                    if (v > 0x10FFFF) {
                        break;
                    }
                    digits += 1;
                    i += 1;
                }
                if (i >= n || s[i] != '}' || digits == 0 || v > 0x10FFFF) {
                    ok = bre_t_fail(error, error_size, "a \\x{...}, \\o{...} or \\N{U+...} escape is not valid");
                    break;
                }
                i += 1;
                cp = (uint32_t)v;
                break;
            }
            case 'c': {
                if (i >= n || s[i] < 0x20 || s[i] > 0x7E) {
                    ok = bre_t_fail(error, error_size, "the character after \\c must be printable ASCII");
                    break;
                }
                char x = s[i];
                i += 1;
                if (x >= 'a' && x <= 'z') {
                    x = (char)(x - 32);
                }
                cp = (uint32_t)(x ^ 64);
                break;
            }
            default: {
                /* any other character stands for itself */
                size_t at = i - 1;
                cp = bre_next(s, n, &at);
                i = at;
                break;
            }
            }
            if (ok) {
                bre_t_add_cp(t, cp);
            }
            continue;
        }
        if (c == '$') {
            size_t j = i + 1;
            BReTKind kind = BRE_T_GROUP;
            size_t group = 0;
            if (j < n && s[j] >= '0' && s[j] <= '9') {
                if (s[j] == '0' && j + 1 < n && s[j + 1] >= '0' && s[j + 1] <= '9') {
                    ok = bre_t_fail(error, error_size,
                                    "Numeric variables with more than one digit may not start with '0'");
                    break;
                }
                while (j < n && s[j] >= '0' && s[j] <= '9') {
                    if (group < 1000000) {
                        group = group * 10 + (size_t)(s[j] - '0');
                    }
                    j += 1;
                }
            } else if (j < n && s[j] == '{') {
                size_t k = j + 1;
                if (k + 1 < n && s[k] == '0' && s[k + 1] >= '0' && s[k + 1] <= '9') {
                    ok = bre_t_fail(error, error_size,
                                    "Numeric variables with more than one digit may not start with '0'");
                    break;
                }
                while (k < n && s[k] >= '0' && s[k] <= '9') {
                    if (group < 1000000) {
                        group = group * 10 + (size_t)(s[k] - '0');
                    }
                    k += 1;
                }
                if (k == j + 1 || k >= n || s[k] != '}') {
                    ok = bre_t_fail(error, error_size, "${...} other than ${digits} is Perl code (not implemented)");
                    break;
                }
                j = k + 1;
            } else if (j < n && s[j] == '&') {
                kind = BRE_T_MATCH;
                j += 1;
            } else if (j < n && s[j] == '`') {
                kind = BRE_T_PRE;
                j += 1;
            } else if (j < n && s[j] == '\'') {
                kind = BRE_T_POST;
                j += 1;
                bool name = false;
                if (j < n) {
                    size_t at = j;
                    uint32_t next = bre_next(s, n, &at);
                    if (next < 0x80) {
                        name = next == '_' || (next >= 'a' && next <= 'z') || (next >= 'A' && next <= 'Z');
                    } else {
                        name = bre_is_word(next);
                    }
                }
                if (name) {
                    ok = bre_t_fail(error, error_size,
                                    "$' before a name is the variable $'name (old package separator; not implemented)");
                    break;
                }
            } else {
                ok = bre_t_fail(error, error_size,
                                "a $ that is not $1, ${1}, $&, $` or $' is Perl code (not implemented; write \\$ for a "
                                "dollar)");
                break;
            }
            if (j < n && (s[j] == '[' || s[j] == '{')) {
                ok = bre_t_fail(error, error_size, "a subscript after a variable is Perl code (not implemented)");
                break;
            }
            if (j + 2 < n && s[j] == '-' && s[j + 1] == '>' && (s[j + 2] == '[' || s[j + 2] == '{')) {
                ok = bre_t_fail(error, error_size, "a dereference after a variable is Perl code (not implemented)");
                break;
            }
            if (kind == BRE_T_GROUP && group == 0) {
                ok = bre_t_fail(error, error_size, "$0 is the program's name (not implemented)");
                break;
            }
            bre_t_add(t, kind, group, 0);
            i = j;
            continue;
        }
        if (c == '@' && i + 1 < n) {
            unsigned char e = (unsigned char)s[i + 1];
            bool interpolates = (e >= 'a' && e <= 'z') || (e >= 'A' && e <= 'Z') || (e >= '0' && e <= '9') || e == '_' ||
                                e == ':' || e == '\'' || e == '{' || e == '$' || e == '+' || e == '-';
            if (e >= 0x80) {
                size_t at = i + 1;
                uint32_t cp = bre_next(s, n, &at);
                interpolates = bu_in_categories(cp, BU_GCM_L | BU_GCM(BU_GC_NL));
            }
            if (interpolates) {
                ok = bre_t_fail(error, error_size, "an @ before a name interpolates an array (not implemented; write \\@)");
                break;
            }
        }
        if (c == '"') {
            ok = bre_t_fail(error, error_size, "an unescaped \" ends the Perl string (not implemented; write \\\")");
            break;
        }
        uint32_t cp = bre_next(s, n, &i);
        bre_t_add_cp(t, cp);
    }
    while (ok && depth > 0) {
        depth -= 1;
        bre_t_add(t, BRE_T_CLOSE, 0, 0);
    }
    free(s);
    return ok;
}

/* Perl's quotemeta for the ASCII characters (a backslash before all but [A-Za-z0-9_]). */
static bool bre_quotemeta(BStr *out, const char *s, size_t n, char *error, size_t error_size) {
    for (size_t i = 0; i < n; ++i) {
        unsigned char c = (unsigned char)s[i];
        if (c >= 0x80) {
            bre_error(error, error_size, "biber regex: \\Q (quotemeta) of characters outside ASCII is not implemented");
            return false;
        }
        bool word = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
        if (!word) {
            bstr_addc(out, '\\');
        }
        bstr_addc(out, (char)c);
    }
    return true;
}

static bool bre_apply_case(char mod, const BStr *in, BStr *out, char *error, size_t error_size) {
    const char *s = bstr_cstr(in);
    size_t n = in->length;
    size_t length = 0;
    char *mapped = NULL;
    switch (mod) {
    case 'L':
        mapped = bu_lc(s, n, &length);
        break;
    case 'U':
        mapped = bu_uc(s, n, &length);
        break;
    case 'F':
        mapped = bu_fc(s, n, &length);
        break;
    case 'u':
        mapped = bu_ucfirst(s, n, &length);
        break;
    case 'l': {
        if (n == 0) {
            return true;
        }
        size_t first_end = 0;
        bre_next(s, n, &first_end);
        size_t first_length = 0;
        char *first = bu_lc(s, first_end, &first_length);
        if (first == NULL) {
            bre_error(error, error_size, "biber regex: lowercasing failed");
            return false;
        }
        bstr_add(out, first, first_length);
        free(first);
        bstr_add(out, s + first_end, n - first_end);
        return true;
    }
    case 'Q':
        return bre_quotemeta(out, s, n, error, error_size);
    default:
        bre_error(error, error_size, "biber regex: unknown case modifier");
        return false;
    }
    if (mapped == NULL) {
        bre_error(error, error_size, "biber regex: case mapping failed");
        return false;
    }
    bstr_add(out, mapped, length);
    free(mapped);
    return true;
}

/* Evaluates the template for the match in x, appending to *out. */
static bool bre_eval_template(const BReTemplate *t, const BReExec *x, BStr *out, char *error, size_t error_size) {
    BStr levels[BRE_CASEMOD_LIMIT + 1];
    char mods[BRE_CASEMOD_LIMIT + 1];
    size_t depth = 0;
    memset(levels, 0, sizeof levels);
    bool ok = true;
    for (size_t i = 0; i < t->count && ok; ++i) {
        const BReTItem *item = &t->items[i];
        BStr *target = out;
        if (depth > 0) {
            target = &levels[depth];
        }
        switch (item->kind) {
        case BRE_T_TEXT:
            bstr_add(target, t->text.data + item->a, item->b);
            break;
        case BRE_T_GROUP:
            if (item->a <= x->re->group_count && x->cap_end[item->a] != BRE_UNSET &&
                x->cap_start[item->a] != BRE_UNSET) {
                bstr_add(target, x->s + x->cap_start[item->a], x->cap_end[item->a] - x->cap_start[item->a]);
            }
            break;
        case BRE_T_MATCH:
            bstr_add(target, x->s + x->cap_start[0], x->cap_end[0] - x->cap_start[0]);
            break;
        case BRE_T_PRE:
            bstr_add(target, x->s, x->cap_start[0]);
            break;
        case BRE_T_POST:
            bstr_add(target, x->s + x->cap_end[0], x->n - x->cap_end[0]);
            break;
        case BRE_T_OPEN:
            depth += 1;
            mods[depth] = (char)item->a;
            bstr_clear(&levels[depth]);
            break;
        case BRE_T_CLOSE: {
            BStr *parent = out;
            if (depth > 1) {
                parent = &levels[depth - 1];
            }
            ok = bre_apply_case(mods[depth], &levels[depth], parent, error, error_size);
            depth -= 1;
            break;
        }
        }
    }
    for (size_t k = 0; k <= BRE_CASEMOD_LIMIT; ++k) {
        bstr_free(&levels[k]);
    }
    return ok;
}

typedef struct {
    const char *replacement;
    size_t replacement_length;
    BReTemplate template_;
    bool parsed;
    BStr *out;
    size_t last;
    size_t substitutions;
    char *error;
    size_t error_size;
} BReSubst;

static bool bre_replace_one(const BReExec *x, void *context) {
    BReSubst *s = context;
    if (!s->parsed) {
        /* Perl compiles the string when the first match evaluates it */
        if (!bre_parse_template(s->replacement, s->replacement_length, &s->template_, s->error, s->error_size)) {
            return false;
        }
        s->parsed = true;
    }
    size_t start = x->cap_start[0];
    bstr_add(s->out, x->s + s->last, start - s->last);
    if (!bre_eval_template(&s->template_, x, s->out, s->error, s->error_size)) {
        return false;
    }
    s->last = x->cap_end[0];
    s->substitutions += 1;
    return true;
}

bool bre_substitute(const BRe *re, const char *subject, size_t length, const char *replacement, size_t replacement_length,
                    bool global, BStr *out, size_t *substitutions, char *error, size_t error_size) {
    if (error != NULL && error_size > 0) {
        error[0] = 0;
    }
    BReSubst s;
    memset(&s, 0, sizeof s);
    s.replacement = replacement;
    s.replacement_length = replacement_length;
    s.out = out;
    s.error = error;
    s.error_size = error_size;
    bool ok = bre_each_match(re, subject, length, global, bre_replace_one, &s, error, error_size);
    if (ok) {
        bstr_add(out, subject + s.last, length - s.last);
    }
    bre_template_free(&s.template_);
    if (substitutions != NULL) {
        *substitutions = s.substitutions;
    }
    return ok;
}
