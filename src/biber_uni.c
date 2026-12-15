/* nutex-biber, a C port of Biber 2.21 for NuTeX: Artistic License 2.0 (LICENSE), with the notices in NOTICE.
 * Ported from Perl 5.38's Unicode database (the Unicode Character Database 15.0.0) and sombok 2.4.0 (IKEDA Soji). */
/* Unicode for NuTeX's Biber: see biber_uni.h. The data are the generated tables of biber_unitab.c. */
#include "biber_uni.h"

#include "biber_str.h"
#include "biber_unitab.h"
#include "biber_xalloc.h"

#include <limits.h>
#include <string.h>

/* The flags of a BuRecord (tools/make_biber_tables.py, FLAG_BITS). */
enum {
    BU_F_WORD = 1u << 0,
    BU_F_XPERLSPACE = 1u << 1,
    BU_F_BLANK = 1u << 2,
    BU_F_ALPHA = 1u << 3,
    BU_F_ALNUM = 1u << 4,
    BU_F_XPOSIXPUNCT = 1u << 5,
    BU_F_UPPER = 1u << 6,
    BU_F_LOWER = 1u << 7,
    BU_F_DASH = 1u << 8,
    BU_F_DIA = 1u << 9,
    BU_F_EXTPICT = 1u << 10,
    BU_F_COMPEX = 1u << 11
};

/* Perl's Grapheme_Cluster_Break values (tools/make_biber_tables.py, GCB15_NAMES). */
typedef enum {
    BU_GCB_OTHER,
    BU_GCB_CR,
    BU_GCB_LF,
    BU_GCB_CONTROL,
    BU_GCB_EXTEND,
    BU_GCB_ZWJ,
    BU_GCB_RI,
    BU_GCB_PREPEND,
    BU_GCB_SPACINGMARK,
    BU_GCB_L,
    BU_GCB_V,
    BU_GCB_T,
    BU_GCB_LV,
    BU_GCB_LVT
} BuGcb15;

/* sombok's Grapheme_Cluster_Break values (sombok_constants.h, GB_...). */
enum {
    BU_SB_CR = 0,
    BU_SB_LF = 1,
    BU_SB_CONTROL = 2,
    BU_SB_EXTEND = 3,
    BU_SB_PREPEND = 4,
    BU_SB_SPACINGMARK = 5,
    BU_SB_L = 6,
    BU_SB_V = 7,
    BU_SB_T = 8,
    BU_SB_LV = 9,
    BU_SB_LVT = 10,
    BU_SB_OTHER = 11,
    BU_SB_VIRAMA = 12,
    BU_SB_OTHERLETTER = 13,
    BU_SB_RI = 14,
    BU_SB_SP_FLAG = 0x10
};

#define BU_MAX_CP 0x10FFFFu

static const char *const bu_category_names[BU_GC_COUNT] = {
    "Lu", "Ll", "Lt", "Lm", "Lo", "Mn", "Mc", "Me", "Nd", "Nl", "No", "Pc", "Pd", "Ps", "Pe", "Pi", "Pf", "Po",
    "Sm", "Sc", "Sk", "So", "Zs", "Zl", "Zp", "Cc", "Cf", "Cs", "Co", "Cn"
};

/* The record of `cp` (code points past U+10FFFF have the record of an unassigned code point, U+10FFFF's being one). */
static const BuRecord *bu_record(uint32_t cp) {
    if (cp > BU_MAX_CP) {
        cp = BU_MAX_CP;
    }
    uint32_t block = bu_prop_stage1[cp >> BU_STAGE_SHIFT];
    uint32_t low = cp & ((1u << BU_STAGE_SHIFT) - 1u);
    uint8_t index = bu_prop_stage2[(block << BU_STAGE_SHIFT) | low];
    return &bu_records[index];
}

int bu_general_category(uint32_t cp) {
    if (cp > BU_MAX_CP) {
        return BU_GC_CN;
    }
    return bu_record(cp)->gc;
}

bool bu_in_categories(uint32_t cp, uint32_t mask) {
    int category = bu_general_category(cp);
    return (mask & BU_GCM(category)) != 0;
}

const char *bu_category_name(int category) {
    if (category < 0 || category >= BU_GC_COUNT) {
        return NULL;
    }
    return bu_category_names[category];
}

static bool bu_flag(uint32_t cp, unsigned flag) {
    if (cp > BU_MAX_CP) {
        return false;
    }
    return (bu_record(cp)->flags & flag) != 0;
}

bool bu_is_word(uint32_t cp) {
    return bu_flag(cp, BU_F_WORD);
}

bool bu_is_space(uint32_t cp) {
    return bu_flag(cp, BU_F_XPERLSPACE);
}

bool bu_is_digit(uint32_t cp) {
    return bu_general_category(cp) == BU_GC_ND;
}

bool bu_is_hspace(uint32_t cp) {
    return bu_flag(cp, BU_F_BLANK);
}

bool bu_is_vspace(uint32_t cp) {
    if (cp >= 0x0A && cp <= 0x0D) {
        return true;
    }
    if (cp == 0x85 || cp == 0x2028 || cp == 0x2029) {
        return true;
    }
    return false;
}

bool bu_is_letter(uint32_t cp) {
    return bu_in_categories(cp, BU_GCM_L);
}

bool bu_is_upper(uint32_t cp) {
    return bu_general_category(cp) == BU_GC_LU;
}

bool bu_is_lower(uint32_t cp) {
    return bu_general_category(cp) == BU_GC_LL;
}

bool bu_is_title(uint32_t cp) {
    return bu_general_category(cp) == BU_GC_LT;
}

bool bu_is_mark(uint32_t cp) {
    return bu_in_categories(cp, BU_GCM_M);
}

bool bu_is_number(uint32_t cp) {
    return bu_in_categories(cp, BU_GCM_N);
}

bool bu_is_punct(uint32_t cp) {
    return bu_in_categories(cp, BU_GCM_P);
}

bool bu_is_symbol(uint32_t cp) {
    return bu_in_categories(cp, BU_GCM_S);
}

bool bu_is_separator(uint32_t cp) {
    return bu_in_categories(cp, BU_GCM_Z);
}

bool bu_is_other(uint32_t cp) {
    return bu_in_categories(cp, BU_GCM_C);
}

bool bu_is_alpha(uint32_t cp) {
    return bu_flag(cp, BU_F_ALPHA);
}

bool bu_is_alnum(uint32_t cp) {
    return bu_flag(cp, BU_F_ALNUM);
}

bool bu_is_posix_punct(uint32_t cp) {
    return bu_flag(cp, BU_F_XPOSIXPUNCT);
}

bool bu_is_uppercase(uint32_t cp) {
    return bu_flag(cp, BU_F_UPPER);
}

bool bu_is_lowercase(uint32_t cp) {
    return bu_flag(cp, BU_F_LOWER);
}

bool bu_is_dash(uint32_t cp) {
    return bu_flag(cp, BU_F_DASH);
}

bool bu_is_diacritic(uint32_t cp) {
    return bu_flag(cp, BU_F_DIA);
}

bool bu_is_hex_digit(uint32_t cp) {
    if (cp >= '0' && cp <= '9') {
        return true;
    }
    if (cp >= 'A' && cp <= 'F') {
        return true;
    }
    if (cp >= 'a' && cp <= 'f') {
        return true;
    }
    return false;
}

bool bu_is_ext_pict(uint32_t cp) {
    return bu_flag(cp, BU_F_EXTPICT);
}

int bu_ccc(uint32_t cp) {
    if (cp > BU_MAX_CP) {
        return 0;
    }
    uint32_t block = bu_ccc_stage1[cp >> BU_STAGE_SHIFT];
    uint32_t low = cp & ((1u << BU_STAGE_SHIFT) - 1u);
    return bu_ccc_stage2[(block << BU_STAGE_SHIFT) | low];
}

/* ---- UTF-8 ---- */

uint32_t bu_decode(const char *s, size_t n, size_t *pos) {
    const uint8_t *u = (const uint8_t *)s;
    size_t i = *pos;
    uint32_t c = u[i];
    if (c < 0x80) {
        *pos = i + 1;
        return c;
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
        *pos = i + 1;
        return 0xFFFD;
    }
    if (extra > n - i - 1) {
        *pos = i + 1;
        return 0xFFFD;
    }
    for (size_t k = 1; k <= extra; ++k) {
        uint32_t b = u[i + k];
        if ((b & 0xC0) != 0x80) {
            *pos = i + 1;
            return 0xFFFD;
        }
        c = (c << 6) | (b & 0x3F);
    }
    if (c < min || c > BU_MAX_CP) {
        *pos = i + 1;
        return 0xFFFD;
    }
    *pos = i + 1 + extra;
    return c;
}

/* A string as code points. */
typedef struct {
    uint32_t *cps;
    size_t length;
    size_t capacity;
} BuCps;

static void bu_cps_push(BuCps *a, uint32_t cp) {
    a->cps = xgrow(a->cps, &a->capacity, a->length + 1, sizeof(uint32_t), 32);
    a->cps[a->length] = cp;
    a->length += 1;
}

static void bu_cps_decode(BuCps *a, const char *s, size_t n) {
    size_t pos = 0;
    while (pos < n) {
        uint32_t cp = bu_decode(s, n, &pos);
        bu_cps_push(a, cp);
    }
}

static char *bu_cps_encode(const BuCps *a, size_t *out_n) {
    BStr out = {0};
    bstr_reserve(&out, a->length);
    for (size_t i = 0; i < a->length; ++i) {
        bstr_add_cp(&out, a->cps[i]);
    }
    *out_n = out.length;
    return bstr_take(&out);
}

/* ---- normalization ---- */

#define BU_HANGUL_SBASE 0xAC00u
#define BU_HANGUL_LBASE 0x1100u
#define BU_HANGUL_VBASE 0x1161u
#define BU_HANGUL_TBASE 0x11A7u
#define BU_HANGUL_LCOUNT 19u
#define BU_HANGUL_VCOUNT 21u
#define BU_HANGUL_TCOUNT 28u
#define BU_HANGUL_NCOUNT (BU_HANGUL_VCOUNT * BU_HANGUL_TCOUNT)
#define BU_HANGUL_SCOUNT (BU_HANGUL_LCOUNT * BU_HANGUL_NCOUNT)

static const BuDecomp *bu_find_decomp(uint32_t cp) {
    size_t lo = 0;
    size_t hi = bu_decomp_count;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        if (bu_decomps[mid].cp < cp) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    if (lo < bu_decomp_count && bu_decomps[lo].cp == cp) {
        return &bu_decomps[lo];
    }
    return NULL;
}

static void bu_decompose_cp(BuCps *out, uint32_t cp, bool compat) {
    if (cp >= BU_HANGUL_SBASE && cp < BU_HANGUL_SBASE + BU_HANGUL_SCOUNT) {
        uint32_t s = cp - BU_HANGUL_SBASE;
        bu_cps_push(out, BU_HANGUL_LBASE + s / BU_HANGUL_NCOUNT);
        bu_cps_push(out, BU_HANGUL_VBASE + (s % BU_HANGUL_NCOUNT) / BU_HANGUL_TCOUNT);
        if (s % BU_HANGUL_TCOUNT != 0) {
            bu_cps_push(out, BU_HANGUL_TBASE + s % BU_HANGUL_TCOUNT);
        }
        return;
    }
    const BuDecomp *d = bu_find_decomp(cp);
    if (d == NULL) {
        bu_cps_push(out, cp);
        return;
    }
    uint16_t at = d->canonical_at;
    uint16_t length = d->canonical_length;
    if (compat) {
        at = d->compat_at;
        length = d->compat_length;
    }
    if (length == 0) {
        bu_cps_push(out, cp);
        return;
    }
    for (uint16_t k = 0; k < length; ++k) {
        bu_cps_push(out, bu_decomp_pool[at + k]);
    }
}

/* The canonical ordering: each run of non-starters sorted by combining class, stably. */
static void bu_reorder(BuCps *a) {
    size_t i = 0;
    while (i < a->length) {
        if (bu_ccc(a->cps[i]) == 0) {
            i += 1;
            continue;
        }
        size_t start = i;
        while (i < a->length && bu_ccc(a->cps[i]) != 0) {
            i += 1;
        }
        for (size_t j = start + 1; j < i; ++j) {
            uint32_t cp = a->cps[j];
            int cc = bu_ccc(cp);
            size_t k = j;
            while (k > start && bu_ccc(a->cps[k - 1]) > cc) {
                a->cps[k] = a->cps[k - 1];
                k -= 1;
            }
            a->cps[k] = cp;
        }
    }
}

static void bu_decompose(BuCps *out, const char *s, size_t n, bool compat) {
    size_t pos = 0;
    while (pos < n) {
        uint32_t cp = bu_decode(s, n, &pos);
        bu_decompose_cp(out, cp, compat);
    }
    bu_reorder(out);
}

/* The primary composite of first and second (0 when there is none, or it is excluded from composition). */
static uint32_t bu_composite(uint32_t first, uint32_t second) {
    if (first >= BU_HANGUL_LBASE && first < BU_HANGUL_LBASE + BU_HANGUL_LCOUNT && second >= BU_HANGUL_VBASE &&
        second < BU_HANGUL_VBASE + BU_HANGUL_VCOUNT) {
        uint32_t l = first - BU_HANGUL_LBASE;
        uint32_t v = second - BU_HANGUL_VBASE;
        return BU_HANGUL_SBASE + (l * BU_HANGUL_VCOUNT + v) * BU_HANGUL_TCOUNT;
    }
    if (first >= BU_HANGUL_SBASE && first < BU_HANGUL_SBASE + BU_HANGUL_SCOUNT &&
        (first - BU_HANGUL_SBASE) % BU_HANGUL_TCOUNT == 0 && second > BU_HANGUL_TBASE &&
        second < BU_HANGUL_TBASE + BU_HANGUL_TCOUNT) {
        return first + (second - BU_HANGUL_TBASE);
    }
    size_t lo = 0;
    size_t hi = bu_composition_count;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        const BuComposition *c = &bu_compositions[mid];
        bool less = false;
        if (c->first < first) {
            less = true;
        } else if (c->first == first && c->second < second) {
            less = true;
        }
        if (less) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    if (lo < bu_composition_count && bu_compositions[lo].first == first && bu_compositions[lo].second == second) {
        return bu_compositions[lo].composite;
    }
    return 0;
}

/* The canonical composition of a decomposed, reordered string, in place. */
static void bu_compose(BuCps *a) {
    if (a->length == 0) {
        return;
    }
    size_t out = 0;
    bool have_starter = false;
    size_t starter = 0;
    int last_cc = 0;
    for (size_t i = 0; i < a->length; ++i) {
        uint32_t cp = a->cps[i];
        int cc = bu_ccc(cp);
        if (have_starter) {
            bool blocked = last_cc != 0 && last_cc >= cc;
            if (!blocked) {
                uint32_t composite = bu_composite(a->cps[starter], cp);
                if (composite != 0) {
                    a->cps[starter] = composite;
                    continue;
                }
            }
        }
        if (cc == 0) {
            have_starter = true;
            starter = out;
            last_cc = 0;
        } else {
            last_cc = cc;
        }
        a->cps[out] = cp;
        out += 1;
    }
    a->length = out;
}

static bool bu_is_ascii(const char *s, size_t n) {
    for (size_t i = 0; i < n; ++i) {
        if ((uint8_t)s[i] >= 0x80) {
            return false;
        }
    }
    return true;
}

/* Whether every ASCII text is its own normal form in the four forms: no ASCII character has a decomposition or a nonzero combining
 * class, and no two of them compose. True by Unicode's tables; checked once against them, so that the fast path of bu_normalize
 * gives what the general one gives. (-1: not checked yet.) */
static int bu_ascii_normal = -1;

static bool bu_ascii_is_normal(void) {
    if (bu_ascii_normal >= 0) {
        return bu_ascii_normal == 1;
    }
    bool normal = true;
    for (uint32_t cp = 0; cp < 0x80 && normal; ++cp) {
        const BuDecomp *d = bu_find_decomp(cp);
        if (d != NULL && (d->canonical_length != 0 || d->compat_length != 0)) {
            normal = false;
        }
        if (bu_ccc(cp) != 0) {
            normal = false;
        }
        for (uint32_t second = 0; second < 0x80 && normal; ++second) {
            if (bu_composite(cp, second) != 0) {
                normal = false;
            }
        }
    }
    if (normal) {
        bu_ascii_normal = 1;
    } else {
        bu_ascii_normal = 0;
    }
    return normal;
}

static char *bu_normalize(const char *s, size_t n, size_t *out_n, bool compat, bool compose) {
    if (bu_is_ascii(s, n) && bu_ascii_is_normal()) {
        BStr same = {0};
        bstr_reserve(&same, n);
        bstr_add(&same, s, n);
        *out_n = same.length;
        return bstr_take(&same);
    }
    BuCps a = {0};
    bu_decompose(&a, s, n, compat);
    if (compose) {
        bu_compose(&a);
    }
    char *result = bu_cps_encode(&a, out_n);
    free(a.cps);
    return result;
}

char *bu_nfd(const char *s, size_t n, size_t *out_n) {
    return bu_normalize(s, n, out_n, false, false);
}

char *bu_nfc(const char *s, size_t n, size_t *out_n) {
    return bu_normalize(s, n, out_n, false, true);
}

char *bu_nfkd(const char *s, size_t n, size_t *out_n) {
    return bu_normalize(s, n, out_n, true, false);
}

char *bu_nfkc(const char *s, size_t n, size_t *out_n) {
    return bu_normalize(s, n, out_n, true, true);
}

/* ---- case ---- */

static uint32_t bu_pair_lookup(const BuPair *pairs, size_t count, uint32_t cp) {
    size_t lo = 0;
    size_t hi = count;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        if (pairs[mid].from < cp) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    if (lo < count && pairs[lo].from == cp) {
        return pairs[lo].to;
    }
    return cp;
}

uint32_t bu_simple_lower(uint32_t cp) {
    return bu_pair_lookup(bu_tab_simple_lower, bu_tab_simple_lower_count, cp);
}

uint32_t bu_simple_upper(uint32_t cp) {
    return bu_pair_lookup(bu_tab_simple_upper, bu_tab_simple_upper_count, cp);
}

uint32_t bu_simple_title(uint32_t cp) {
    return bu_pair_lookup(bu_tab_simple_title, bu_tab_simple_title_count, cp);
}

uint32_t bu_simple_fold(uint32_t cp) {
    return bu_pair_lookup(bu_tab_simple_fold, bu_tab_simple_fold_count, cp);
}

typedef enum {
    BU_CASE_LOWER,
    BU_CASE_UPPER,
    BU_CASE_TITLE,
    BU_CASE_FOLD
} BuCase;

/* Appends the full mapping of `cp`: its special (multi-character) mapping when it has one, else its simple mapping. */
static void bu_add_mapped(BStr *out, uint32_t cp, BuCase which) {
    const BuSpecial *specials = NULL;
    size_t count = 0;
    const uint32_t *pool = NULL;
    const BuPair *pairs = NULL;
    size_t pair_count = 0;
    switch (which) {
    case BU_CASE_LOWER:
        specials = bu_tab_special_lower;
        count = bu_tab_special_lower_count;
        pool = bu_tab_special_lower_pool;
        pairs = bu_tab_simple_lower;
        pair_count = bu_tab_simple_lower_count;
        break;
    case BU_CASE_UPPER:
        specials = bu_tab_special_upper;
        count = bu_tab_special_upper_count;
        pool = bu_tab_special_upper_pool;
        pairs = bu_tab_simple_upper;
        pair_count = bu_tab_simple_upper_count;
        break;
    case BU_CASE_TITLE:
        specials = bu_tab_special_title;
        count = bu_tab_special_title_count;
        pool = bu_tab_special_title_pool;
        pairs = bu_tab_simple_title;
        pair_count = bu_tab_simple_title_count;
        break;
    case BU_CASE_FOLD:
        specials = bu_tab_special_fold;
        count = bu_tab_special_fold_count;
        pool = bu_tab_special_fold_pool;
        pairs = bu_tab_simple_fold;
        pair_count = bu_tab_simple_fold_count;
        break;
    }
    size_t lo = 0;
    size_t hi = count;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        if (specials[mid].cp < cp) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    if (lo < count && specials[lo].cp == cp) {
        for (uint16_t k = 0; k < specials[lo].length; ++k) {
            bstr_add_cp(out, pool[specials[lo].at + k]);
        }
        return;
    }
    bstr_add_cp(out, bu_pair_lookup(pairs, pair_count, cp));
}

/* The full mapping of each ASCII character in each case when it is one ASCII character, else -1 (bu_ascii_case; made once from
 * bu_add_mapped, so that the fast path of bu_case gives what the general one gives). */
static int16_t bu_ascii_cases[4][0x80];
static bool bu_ascii_cases_made = false;

static void bu_ascii_case_make(void) {
    if (bu_ascii_cases_made) {
        return;
    }
    for (int which = 0; which < 4; ++which) {
        for (uint32_t cp = 0; cp < 0x80; ++cp) {
            BStr one = {0};
            bu_add_mapped(&one, cp, (BuCase)which);
            int16_t mapped = -1;
            if (one.length == 1 && (uint8_t)bstr_cstr(&one)[0] < 0x80) {
                mapped = (int16_t)(uint8_t)bstr_cstr(&one)[0];
            }
            bstr_free(&one);
            bu_ascii_cases[which][cp] = mapped;
        }
    }
    bu_ascii_cases_made = true;
}

/* bu_case for an ASCII text whose characters all map to one ASCII character: true with the result, else false. */
static bool bu_ascii_case(const char *s, size_t n, size_t *out_n, char **result, BuCase first, BuCase rest, bool map_rest) {
    if (!bu_is_ascii(s, n)) {
        return false;
    }
    bu_ascii_case_make();
    char *out = xmalloc(n + 1);
    for (size_t i = 0; i < n; ++i) {
        uint8_t c = (uint8_t)s[i];
        int16_t mapped = (int16_t)c;
        if (i == 0) {
            mapped = bu_ascii_cases[first][c];
        } else if (map_rest) {
            mapped = bu_ascii_cases[rest][c];
        }
        if (mapped < 0) {
            free(out);
            return false;
        }
        out[i] = (char)mapped;
    }
    out[n] = 0;
    *out_n = n;
    *result = out;
    return true;
}

/* Maps the characters of s: the first with `first`, the rest with `rest` (or copied when `map_rest` is false). */
static char *bu_case(const char *s, size_t n, size_t *out_n, BuCase first, BuCase rest, bool map_rest) {
    char *fast = NULL;
    if (bu_ascii_case(s, n, out_n, &fast, first, rest, map_rest)) {
        return fast;
    }
    BStr out = {0};
    bstr_reserve(&out, n);
    size_t pos = 0;
    bool is_first = true;
    while (pos < n) {
        uint32_t cp = bu_decode(s, n, &pos);
        if (is_first) {
            bu_add_mapped(&out, cp, first);
            is_first = false;
        } else if (map_rest) {
            bu_add_mapped(&out, cp, rest);
        } else {
            /* Copied (a malformed byte, read as U+FFFD, is written as U+FFFD, as everywhere else). */
            bstr_add_cp(&out, cp);
        }
    }
    *out_n = out.length;
    return bstr_take(&out);
}

char *bu_lc(const char *s, size_t n, size_t *out_n) {
    return bu_case(s, n, out_n, BU_CASE_LOWER, BU_CASE_LOWER, true);
}

char *bu_uc(const char *s, size_t n, size_t *out_n) {
    return bu_case(s, n, out_n, BU_CASE_UPPER, BU_CASE_UPPER, true);
}

char *bu_fc(const char *s, size_t n, size_t *out_n) {
    return bu_case(s, n, out_n, BU_CASE_FOLD, BU_CASE_FOLD, true);
}

char *bu_ucfirst(const char *s, size_t n, size_t *out_n) {
    return bu_case(s, n, out_n, BU_CASE_TITLE, BU_CASE_TITLE, false);
}

char *bu_lcfirst(const char *s, size_t n, size_t *out_n) {
    return bu_case(s, n, out_n, BU_CASE_LOWER, BU_CASE_LOWER, false);
}

/* ---- Perl's \X (UAX #29, Unicode 15.0) ---- */

static BuGcb15 bu_gcb15(uint32_t cp) {
    return (BuGcb15)bu_record(cp)->gcb;
}

size_t bu_perl_gcb_end(const char *s, size_t n, size_t pos) {
    if (pos >= n) {
        return n;
    }
    uint32_t cp = bu_decode(s, n, &pos);
    BuGcb15 prev = bu_gcb15(cp);
    /* GB11: whether the text so far ends in ExtPict Extend* (and then ZWJ, when prev is ZWJ). */
    bool pict_run = bu_is_ext_pict(cp);
    /* GB12/GB13: the number of regional indicators in the run that ends here. */
    size_t ri_count = 0;
    if (prev == BU_GCB_RI) {
        ri_count = 1;
    }
    while (pos < n) {
        size_t next_pos = pos;
        uint32_t next_cp = bu_decode(s, n, &next_pos);
        BuGcb15 next = bu_gcb15(next_cp);
        bool join = false;
        if (prev == BU_GCB_CR && next == BU_GCB_LF) {
            join = true; /* GB3 */
        } else if (prev == BU_GCB_CONTROL || prev == BU_GCB_CR || prev == BU_GCB_LF) {
            join = false; /* GB4 */
        } else if (next == BU_GCB_CONTROL || next == BU_GCB_CR || next == BU_GCB_LF) {
            join = false; /* GB5 */
        } else if (prev == BU_GCB_L &&
                   (next == BU_GCB_L || next == BU_GCB_V || next == BU_GCB_LV || next == BU_GCB_LVT)) {
            join = true; /* GB6 */
        } else if ((prev == BU_GCB_LV || prev == BU_GCB_V) && (next == BU_GCB_V || next == BU_GCB_T)) {
            join = true; /* GB7 */
        } else if ((prev == BU_GCB_LVT || prev == BU_GCB_T) && next == BU_GCB_T) {
            join = true; /* GB8 */
        } else if (next == BU_GCB_EXTEND || next == BU_GCB_ZWJ) {
            join = true; /* GB9 */
        } else if (next == BU_GCB_SPACINGMARK) {
            join = true; /* GB9a */
        } else if (prev == BU_GCB_PREPEND) {
            join = true; /* GB9b */
        } else if (prev == BU_GCB_ZWJ && pict_run && bu_is_ext_pict(next_cp)) {
            join = true; /* GB11 */
        } else if (prev == BU_GCB_RI && next == BU_GCB_RI && ri_count % 2 == 1) {
            join = true; /* GB12, GB13 */
        }
        if (!join) {
            break;
        }
        /* The GB11 state: ExtPict starts a run, Extend continues it, ZWJ ends what may continue it. */
        if (bu_is_ext_pict(next_cp)) {
            pict_run = true;
        } else if (next == BU_GCB_EXTEND && pict_run && prev != BU_GCB_ZWJ) {
            pict_run = true;
        } else if (next == BU_GCB_ZWJ && pict_run && prev != BU_GCB_ZWJ) {
            pict_run = true;
        } else {
            pict_run = false;
        }
        if (next == BU_GCB_RI) {
            ri_count += 1;
        } else {
            ri_count = 0;
        }
        prev = next;
        pos = next_pos;
    }
    return pos;
}

/* ---- Unicode::GCString (sombok 2.4.0) ---- */

static uint8_t bu_sombok(uint32_t cp) {
    return bu_record(cp)->sombok;
}

static bool bu_sombok_extender(unsigned gcb) {
    return gcb == BU_SB_EXTEND || gcb == BU_SB_SPACINGMARK || gcb == BU_SB_VIRAMA;
}

/* The byte offset where the grapheme cluster starting at `pos` ends, as sombok's _gcinfo() finds it for a linebreak object
 * with the default options (Unicode::GCString->new($string): no LegacyCM, no ViramaAsJoiner, no custom map). */
static size_t bu_gcs_next(const char *s, size_t n, size_t pos) {
    uint32_t cp = bu_decode(s, n, &pos);
    uint8_t first = bu_sombok(cp);
    unsigned gcb = first & 0x0F;
    if (gcb == BU_SB_LF || gcb == BU_SB_CONTROL) {
        return pos;
    }
    if (gcb == BU_SB_CR) {
        if (pos < n) {
            size_t next_pos = pos;
            uint32_t next_cp = bu_decode(s, n, &next_pos);
            if ((bu_sombok(next_cp) & 0x0F) == BU_SB_LF) {
                return next_pos;
            }
        }
        return pos;
    }
    /* A cluster that starts with a space (line-break class SP) is that space alone: without LegacyCM, sombok breaks before
     * anything that follows it ("prevent degenerate case"). */
    if ((first & BU_SB_SP_FLAG) != 0) {
        return pos;
    }
    while (pos < n) {
        size_t next_pos = pos;
        uint32_t next_cp = bu_decode(s, n, &next_pos);
        unsigned next = bu_sombok(next_cp) & 0x0F;
        bool join = false;
        if (next == BU_SB_CONTROL || next == BU_SB_CR || next == BU_SB_LF) {
            join = false;
        } else if ((gcb == BU_SB_L &&
                    (next == BU_SB_L || next == BU_SB_V || next == BU_SB_LV || next == BU_SB_LVT)) ||
                   ((gcb == BU_SB_LV || gcb == BU_SB_V) && (next == BU_SB_V || next == BU_SB_T)) ||
                   ((gcb == BU_SB_LVT || gcb == BU_SB_T) && next == BU_SB_T)) {
            join = true;
        } else if (gcb == BU_SB_RI && next == BU_SB_RI) {
            join = true; /* sombok's GB8a: any number of regional indicators */
        } else if (bu_sombok_extender(next)) {
            join = true;
        } else if (gcb == BU_SB_PREPEND) {
            join = true;
        }
        if (!join) {
            break;
        }
        pos = next_pos;
        gcb = next;
    }
    return pos;
}

size_t bu_gcs_length(const char *s, size_t n) {
    size_t count = 0;
    size_t pos = 0;
    while (pos < n) {
        pos = bu_gcs_next(s, n, pos);
        count += 1;
    }
    return count;
}

size_t bu_gcs_offset(const char *s, size_t n, size_t index) {
    size_t pos = 0;
    size_t count = 0;
    while (pos < n && count < index) {
        pos = bu_gcs_next(s, n, pos);
        count += 1;
    }
    return pos;
}

char *bu_gcs_substr(const char *s, size_t n, long offset, long length, size_t *out_n) {
    size_t count_clusters = bu_gcs_length(s, n);
    if (count_clusters > (size_t)(LONG_MAX / 2)) {
        count_clusters = (size_t)(LONG_MAX / 2);
    }
    long count = (long)count_clusters;
    /* gcstring_substr(), with its int arithmetic done in long (Biber's offsets and widths are small). */
    if (offset < 0) {
        offset += count;
    }
    if (offset < 0) {
        length += offset;
        offset = 0;
    }
    if (length < 0) {
        length += count - offset;
    }
    if (length < 0 || count < offset) {
        *out_n = 0;
        return xstrndup("", 0);
    }
    if (count == offset) {
        length = 0;
    } else if (count <= offset + length) {
        length = count - offset;
    }
    size_t start = bu_gcs_offset(s, n, (size_t)offset);
    size_t end = start;
    if (length > 0) {
        end = bu_gcs_offset(s, n, (size_t)offset + (size_t)length);
    }
    BuCps a = {0};
    bu_cps_decode(&a, s + start, end - start);
    char *result = bu_cps_encode(&a, out_n);
    free(a.cps);
    return result;
}
