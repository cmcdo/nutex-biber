/* nutex-biber, a C port of Biber 2.21 for NuTeX: Artistic License 2.0 (LICENSE), with the notices in NOTICE.
 * Ported from Unicode::Collate 1.31 and Unicode::Collate::Locale 1.31 (SADAHIRO Tomoyuki). */
/* Collation for NuTeX's Biber: Unicode::Collate 1.31 (its XS build, UCA_Version 43) and Unicode::Collate::Locale 1.31.
 * See biber_collate.h. The functions below follow the Perl and XS code they reproduce, named in their comments
 * (Collate.pm's new, change, checkCollator, splitEnt, getWt, getSortKey; Collate.xs's mk_SortKey, varCE, _derivCE_43,
 * visualizeSortKey; Locale.pm's _locale and new). */
#include "biber_collate.h"

#include "biber_ducet.h"
#include "biber_uni.h"
#include "biber_xalloc.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/* The longest code point sequence a mapping may have (DUCET's are 3 long, the locales' at most 4; the generator checks). */
#define BCOLL_MAX_KEY 8

/* A collation element with its variable flag: Unicode::Collate's VCE, pack('Cn4', variable, w1, w2, w3, w4). */
typedef struct {
    uint8_t variable;
    uint16_t w[4];
} BCollCe;

/* A key of the mapping: a code point sequence (Unicode::Collate's JCPS, "65;768"). */
typedef struct {
    uint32_t cps[BCOLL_MAX_KEY];
    size_t length;
} BCollSeq;

/* An entry of $self->{mapping} (and of $self->{contraction}), in an open-addressing hash table. */
typedef struct {
    BCollSeq key;
    bool used;
    bool mapped;        /* exists $self->{mapping}{key} */
    bool contraction;   /* exists $self->{contraction}{key} */
    size_t at;          /* its CEs: c->ces[at .. at+count) (count 0: completely ignorable, the mapping []) */
    size_t count;
} BCollEntry;

/* $self->{maxlength}{cp}. */
typedef struct {
    uint32_t cp;
    bool used;
    size_t length;
} BCollMax;

/* The options of change() (@ChangeOK), in Collate.pm's order. */
typedef enum {
    BCOLL_OPT_ALTERNATE,
    BCOLL_OPT_BACKWARDS,
    BCOLL_OPT_LEVEL,
    BCOLL_OPT_NORMALIZATION,
    BCOLL_OPT_REARRANGE,
    BCOLL_OPT_KATAKANA_BEFORE_HIRAGANA,
    BCOLL_OPT_UPPER_BEFORE_LOWER,
    BCOLL_OPT_IGNORE_LEVEL2,
    BCOLL_OPT_OVERRIDE_CJK,
    BCOLL_OPT_OVERRIDE_HANGUL,
    BCOLL_OPT_OVERRIDE_OUT,
    BCOLL_OPT_PREPROCESS,
    BCOLL_OPT_UCA_VERSION,
    BCOLL_OPT_HANGUL_TERMINATOR,
    BCOLL_OPT_VARIABLE,
    BCOLL_OPT_IDENTICAL,
    BCOLL_OPT_HIGHEST_FFFF,
    BCOLL_OPT_MINIMAL_FFFE,
    BCOLL_OPT_LONG_CONTRACTION,
    BCOLL_OPT_COUNT
} BCollOpt;

static const char *const bcoll_option_names[BCOLL_OPT_COUNT] = {
    "alternate", "backwards", "level", "normalization", "rearrange", "katakana_before_hiragana", "upper_before_lower",
    "ignore_level2", "overrideCJK", "overrideHangul", "overrideOut", "preprocess", "UCA_Version", "hangul_terminator",
    "variable", "identical", "highestFFFF", "minimalFFFE", "long_contraction"
};

/* @ChangeNG: refused by change(). */
static const char *const bcoll_refused_names[] = {
    "entry", "mapping", "table", "maxlength", "contraction", "ignoreChar", "ignoreName", "undefChar", "undefName",
    "rewrite", "versionTable", "alternateTable", "backwardsTable", "forwardsTable", "rearrangeTable", "variableTable",
    "derivCode", "normCode", "rearrangeHash", "backwardsFlag", "suppress", "suppressHash", "__useXS"
};

typedef enum {
    BCOLL_VAR_NON_IGNORABLE,
    BCOLL_VAR_SHIFTED,
    BCOLL_VAR_SHIFT_TRIMMED,
    BCOLL_VAR_BLANKED
} BCollVariable;

typedef enum {
    BCOLL_NORM_NONE,           /* undef: no normalization, and no discontiguous contractions */
    BCOLL_NORM_PRENORMALIZED,  /* no normalization, but discontiguous contractions */
    BCOLL_NORM_NFD,
    BCOLL_NORM_NFC,
    BCOLL_NORM_NFKD,
    BCOLL_NORM_NFKC
} BCollNorm;

typedef struct {
    bool defined;
    char *value;
} BCollValue;

struct BColl {
    char *accepted_locale;
    BCollValue options[BCOLL_OPT_COUNT];

    /* What checkCollator() and the XS derive from the options. */
    int level;
    unsigned backwards_flag;
    BCollVariable variable;
    BCollNorm normalization;
    bool upper_before_lower;
    bool katakana_before_hiragana;
    bool ignore_level2;
    bool identical;
    bool highest_ffff;
    bool minimal_fffe;
    bool long_contraction;
    bool hangul_terminator;
    uint16_t hangul_terminator_weight;
    bool hangul_derived;   /* overrideHangul is undef: Hangul syllables get derived (implicit) weights */

    BCollEntry *entries;
    size_t entry_capacity;   /* a power of two */
    size_t entry_count;
    BCollMax *maxes;
    size_t max_capacity;     /* a power of two */
    size_t max_count;
    BCollCe *ces;
    size_t ce_count;
    size_t ce_capacity;
};

/* ---- Perl's scalars ---- */

/* Perl's truth of a string: false when undef, "" or "0". */
static bool bcoll_true(const BCollValue *v) {
    if (!v->defined) {
        return false;
    }
    if (v->value[0] == 0) {
        return false;
    }
    if (strcmp(v->value, "0") == 0) {
        return false;
    }
    return true;
}

/* Perl's numeric value of a string (leading white space skipped, then the longest decimal number; 0 when there is none). */
static double bcoll_number(const char *text) {
    const char *p = text;
    while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r' || *p == '\f') {
        p += 1;
    }
    char *end = NULL;
    double value = strtod(p, &end);
    if (end == p) {
        return 0.0;
    }
    /* strtod also reads hex, infinity and nan, which Perl's numification of a string does not. */
    for (const char *q = p; q < end; ++q) {
        if (*q == 'x' || *q == 'X' || *q == 'n' || *q == 'N' || *q == 'i' || *q == 'I') {
            return 0.0;
        }
    }
    return value;
}

/* Perl's IV of a number (truncated toward zero, clamped). */
static long bcoll_iv(double value) {
    if (value >= 2147483647.0) {
        return 2147483647L;
    }
    if (value <= -2147483648.0) {
        return -2147483647L - 1L;
    }
    return (long)value;
}

static void bcoll_set_value(BCollValue *v, const char *text) {
    free(v->value);
    v->value = NULL;
    v->defined = false;
    if (text != NULL) {
        v->value = xstrdup(text);
        v->defined = true;
    }
}

/* ---- the mapping ---- */

static uint64_t bcoll_hash_seq(const BCollSeq *s) {
    uint64_t h = 1469598103934665603ULL;
    for (size_t i = 0; i < s->length; ++i) {
        h ^= s->cps[i];
        h *= 1099511628211ULL;
    }
    h ^= s->length;
    h *= 1099511628211ULL;
    return h;
}

static bool bcoll_seq_equal(const BCollSeq *a, const BCollSeq *b) {
    if (a->length != b->length) {
        return false;
    }
    for (size_t i = 0; i < a->length; ++i) {
        if (a->cps[i] != b->cps[i]) {
            return false;
        }
    }
    return true;
}

static BCollEntry *bcoll_find(const BColl *c, const BCollSeq *key) {
    if (c->entry_capacity == 0) {
        return NULL;
    }
    size_t mask = c->entry_capacity - 1;
    size_t i = (size_t)bcoll_hash_seq(key) & mask;
    while (c->entries[i].used) {
        if (bcoll_seq_equal(&c->entries[i].key, key)) {
            return &c->entries[i];
        }
        i = (i + 1) & mask;
    }
    return NULL;
}

static void bcoll_grow_entries(BColl *c);

/* The entry of `key`, made (neither mapped nor a contraction) when it is not there. */
static BCollEntry *bcoll_entry(BColl *c, const BCollSeq *key) {
    BCollEntry *found = bcoll_find(c, key);
    if (found != NULL) {
        return found;
    }
    if ((c->entry_count + 1) * 2 > c->entry_capacity) {
        bcoll_grow_entries(c);
    }
    size_t mask = c->entry_capacity - 1;
    size_t i = (size_t)bcoll_hash_seq(key) & mask;
    while (c->entries[i].used) {
        i = (i + 1) & mask;
    }
    BCollEntry *e = &c->entries[i];
    memset(e, 0, sizeof *e);
    e->key = *key;
    e->used = true;
    c->entry_count += 1;
    return e;
}

static void bcoll_grow_entries(BColl *c) {
    size_t old_capacity = c->entry_capacity;
    BCollEntry *old = c->entries;
    size_t capacity = 1024;
    if (old_capacity != 0) {
        capacity = old_capacity * 2;
    }
    c->entries = xcalloc(capacity, sizeof(BCollEntry));
    c->entry_capacity = capacity;
    c->entry_count = 0;
    for (size_t i = 0; i < old_capacity; ++i) {
        if (old[i].used) {
            BCollEntry *e = bcoll_entry(c, &old[i].key);
            *e = old[i];
        }
    }
    free(old);
}

static BCollMax *bcoll_find_max(const BColl *c, uint32_t cp) {
    if (c->max_capacity == 0) {
        return NULL;
    }
    size_t mask = c->max_capacity - 1;
    size_t i = (size_t)((cp * 2654435761u) & mask);
    while (c->maxes[i].used) {
        if (c->maxes[i].cp == cp) {
            return &c->maxes[i];
        }
        i = (i + 1) & mask;
    }
    return NULL;
}

static void bcoll_set_max(BColl *c, uint32_t cp, size_t length) {
    BCollMax *found = bcoll_find_max(c, cp);
    if (found != NULL) {
        if (found->length < length) {
            found->length = length;
        }
        return;
    }
    if ((c->max_count + 1) * 2 > c->max_capacity) {
        size_t old_capacity = c->max_capacity;
        BCollMax *old = c->maxes;
        size_t capacity = 256;
        if (old_capacity != 0) {
            capacity = old_capacity * 2;
        }
        c->maxes = xcalloc(capacity, sizeof(BCollMax));
        c->max_capacity = capacity;
        c->max_count = 0;
        for (size_t i = 0; i < old_capacity; ++i) {
            if (old[i].used) {
                bcoll_set_max(c, old[i].cp, old[i].length);
            }
        }
        free(old);
    }
    size_t mask = c->max_capacity - 1;
    size_t i = (size_t)((cp * 2654435761u) & mask);
    while (c->maxes[i].used) {
        i = (i + 1) & mask;
    }
    c->maxes[i].used = true;
    c->maxes[i].cp = cp;
    c->maxes[i].length = length;
    c->max_count += 1;
}

static size_t bcoll_max_length(const BColl *c, uint32_t cp) {
    BCollMax *m = bcoll_find_max(c, cp);
    if (m == NULL) {
        return 0;
    }
    return m->length;
}

static void bcoll_push_ce(BColl *c, BCollCe ce) {
    c->ces = xgrow(c->ces, &c->ce_capacity, c->ce_count + 1, sizeof(BCollCe), 1024);
    c->ces[c->ce_count] = ce;
    c->ce_count += 1;
}

/* parseEntry: the mapping of `key` becomes ces[0..count) ([] when `ignorable`), with maxlength and contraction. */
static void bcoll_parse_entry(BColl *c, const BCollSeq *key, const BCollCe *ces, size_t count, bool ignorable) {
    BCollEntry *e = bcoll_entry(c, key);
    e->mapped = true;
    e->at = c->ce_count;
    e->count = 0;
    if (!ignorable) {
        for (size_t i = 0; i < count; ++i) {
            bcoll_push_ce(c, ces[i]);
        }
        e = bcoll_find(c, key);
        e->count = count;
    }
    if (key->length > 1) {
        bcoll_set_max(c, key->cps[0], key->length);
    }
    BCollSeq prefix = *key;
    while (prefix.length > 2) {
        prefix.length -= 1;
        BCollEntry *p = bcoll_entry(c, &prefix);
        p->contraction = true;
    }
}

static BCollCe bcoll_unpack_ducet(uint32_t packed) {
    BCollCe ce;
    ce.variable = (uint8_t)BCOLL_TAB_VARIABLE(packed);
    ce.w[0] = (uint16_t)BCOLL_TAB_PRIMARY(packed);
    ce.w[1] = (uint16_t)BCOLL_TAB_SECONDARY(packed);
    ce.w[2] = (uint16_t)BCOLL_TAB_TERTIARY(packed);
    ce.w[3] = 0;
    return ce;
}

/* The XS simple table: the entry of a single code point, or 0 when it has none. */
static uint32_t bcoll_simple(uint32_t cp, bool *exists) {
    *exists = false;
    if (cp > 0x10FFFF) {
        return 0;
    }
    uint32_t block = bcoll_tab_stage1[cp >> BCOLL_TAB_SHIFT];
    uint32_t index = bcoll_tab_stage2[(block << BCOLL_TAB_SHIFT) | (cp & ((1u << BCOLL_TAB_SHIFT) - 1u))];
    if (index == 0) {
        return 0;
    }
    *exists = true;
    return bcoll_tab_simple[index - 1];
}

/* ---- the locale (Locale.pm) ---- */

static const BCollTabLocaleName *bcoll_locale_file(const char *name) {
    for (size_t i = 0; i < bcoll_tab_locale_name_count; ++i) {
        if (strcmp(bcoll_tab_locale_names[i].name, name) == 0) {
            return &bcoll_tab_locale_names[i];
        }
    }
    return NULL;
}

/* $LocaleFile{$name} is true: the name has a file (the default's is '', false). */
static bool bcoll_locale_has_file(const char *name) {
    const BCollTabLocaleName *n = bcoll_locale_file(name);
    if (n == NULL) {
        return false;
    }
    return n->locale >= 0;
}

/* %TypeAlias. */
static const char *bcoll_type_alias(const char *type) {
    static const char *const aliases[][2] = {
        {"phone", "phonebook"}, {"phonebk", "phonebook"}, {"dict", "dictionary"}, {"reform", "reformed"},
        {"trad", "traditional"}, {"big5", "big5han"}, {"gb2312", "gb2312han"}
    };
    for (size_t i = 0; i < sizeof aliases / sizeof aliases[0]; ++i) {
        if (strcmp(aliases[i][0], type) == 0) {
            return aliases[i][1];
        }
    }
    return NULL;
}

/* Locale.pm's _locale: the accepted locale name for `locale` (malloc'd). */
static char *bcoll_accept_locale(const char *locale) {
    if (locale == NULL || locale[0] == 0 || strcmp(locale, "0") == 0) {
        return xstrdup("default");
    }
    size_t n = 0;
    char *lower = bu_lc(locale, strlen(locale), &n);
    for (size_t i = 0; i < n; ++i) {
        if (lower[i] == '-' || lower[i] == ' ' || lower[i] == '.') {
            lower[i] = '_';
        }
    }
    /* s/_([0-9a-z]+)\z/.../e: the last component, when it is [0-9a-z]+, through %TypeAlias. */
    BStr name = {0};
    size_t last = n;
    while (last > 0 && ((lower[last - 1] >= '0' && lower[last - 1] <= '9') ||
                        (lower[last - 1] >= 'a' && lower[last - 1] <= 'z'))) {
        last -= 1;
    }
    if (last < n && last > 0 && lower[last - 1] == '_') {
        const char *alias = bcoll_type_alias(lower + last);
        bstr_add(&name, lower, last);
        if (alias != NULL) {
            bstr_adds(&name, alias);
        } else {
            bstr_add(&name, lower + last, n - last);
        }
    } else {
        bstr_add(&name, lower, n);
    }
    free(lower);
    if (bcoll_locale_has_file(bstr_cstr(&name))) {
        return bstr_take(&name);
    }
    /* split /_/: the fields, trailing empty ones dropped. */
    const char *text = bstr_cstr(&name);
    size_t text_n = name.length;
    size_t field_start[64];
    size_t field_end[64];
    size_t fields = 0;
    size_t start = 0;
    for (size_t i = 0; i <= text_n; ++i) {
        if (i == text_n || text[i] == '_') {
            if (fields < 64) {
                field_start[fields] = start;
                field_end[fields] = i;
                fields += 1;
            }
            start = i + 1;
        }
    }
    while (fields > 0 && field_end[fields - 1] == field_start[fields - 1]) {
        fields -= 1;
    }
    size_t next = 0;
    BStr lan = {0};
    BStr scr = {0};
    BStr reg = {0};
    BStr var = {0};
    if (next < fields) {
        bstr_add(&lan, text + field_start[next], field_end[next] - field_start[next]);
        next += 1;
    }
    if (next < fields && field_end[next] - field_start[next] == 4) {
        size_t m = 0;
        char *t = bu_ucfirst(text + field_start[next], 4, &m);
        bstr_add(&scr, t, m);
        free(t);
        next += 1;
    }
    if (next < fields && field_end[next] - field_start[next] < 4) {
        size_t m = 0;
        char *t = bu_uc(text + field_start[next], field_end[next] - field_start[next], &m);
        bstr_add(&reg, t, m);
        free(t);
        next += 1;
    }
    if (next < fields) {
        bstr_add(&var, text + field_start[next], field_end[next] - field_start[next]);
        next += 1;
    }
    BStr candidates[8];
    size_t candidate_count = 0;
    for (size_t i = 0; i < 8; ++i) {
        candidates[i] = (BStr){0};
    }
    const char *l = bstr_cstr(&lan);
    const char *s = bstr_cstr(&scr);
    const char *r = bstr_cstr(&reg);
    const char *v = bstr_cstr(&var);
    if (var.length > 0) {
        bstr_printf(&candidates[candidate_count], "%s_%s_%s_%s", l, s, r, v);
        candidate_count += 1;
        bstr_printf(&candidates[candidate_count], "%s_%s__%s", l, s, v);
        candidate_count += 1;
        bstr_printf(&candidates[candidate_count], "%s_%s_%s", l, r, v);
        candidate_count += 1;
        bstr_printf(&candidates[candidate_count], "%s__%s", l, v);
        candidate_count += 1;
    }
    bstr_printf(&candidates[candidate_count], "%s_%s_%s", l, s, r);
    candidate_count += 1;
    bstr_printf(&candidates[candidate_count], "%s_%s", l, s);
    candidate_count += 1;
    bstr_printf(&candidates[candidate_count], "%s_%s", l, r);
    candidate_count += 1;
    bstr_printf(&candidates[candidate_count], "%s", l);
    candidate_count += 1;
    char *accepted = NULL;
    for (size_t i = 0; i < candidate_count; ++i) {
        if (accepted == NULL && bcoll_locale_has_file(bstr_cstr(&candidates[i]))) {
            accepted = xstrdup(bstr_cstr(&candidates[i]));
        }
        bstr_free(&candidates[i]);
    }
    bstr_free(&lan);
    bstr_free(&scr);
    bstr_free(&reg);
    bstr_free(&var);
    bstr_free(&name);
    if (accepted == NULL) {
        accepted = xstrdup("default");
    }
    return accepted;
}

/* ---- checkCollator ---- */

static bool bcoll_check_level(double level, const char *key, BStr *err) {
    if (!(1.0 <= level)) {
        bstr_printf(err, "Illegal level %ld (in value for key '%s') lower than 1.", bcoll_iv(level), key);
        return false;
    }
    if (!(level <= 4.0)) {
        bstr_printf(err, "Unsupported level %ld (in value for key '%s') higher than 4.", bcoll_iv(level), key);
        return false;
    }
    return true;
}

static bool bcoll_check(BColl *c, BStr *err) {
    BCollValue *o = c->options;
    double level = 0.0;
    if (o[BCOLL_OPT_LEVEL].defined) {
        level = bcoll_number(o[BCOLL_OPT_LEVEL].value);
    }
    if (!bcoll_check_level(level, "level", err)) {
        return false;
    }
    c->level = (int)bcoll_iv(level);

    /* $DerivCode{$self->{UCA_Version}}: a hash lookup by the string. */
    const char *uca = "";
    if (o[BCOLL_OPT_UCA_VERSION].defined) {
        uca = o[BCOLL_OPT_UCA_VERSION].value;
    }
    if (strcmp(uca, "43") != 0) {
        static const char *const known[] = {"8", "9", "11", "14", "16", "18", "20", "22", "24", "26", "28", "30", "32",
                                            "34", "36", "38", "40", "41"};
        for (size_t i = 0; i < sizeof known / sizeof known[0]; ++i) {
            if (strcmp(known[i], uca) == 0) {
                bstr_printf(err, "Unicode::Collate's UCA_Version %s is not implemented (only 43 is)", uca);
                return false;
            }
        }
        bstr_printf(err, "Illegal UCA version (passed %s).", uca);
        return false;
    }

    /* $self->{variable} ||= $self->{alternate} || variableTable || alternateTable || 'shifted' (DUCET has neither table). */
    if (!bcoll_true(&o[BCOLL_OPT_VARIABLE])) {
        if (bcoll_true(&o[BCOLL_OPT_ALTERNATE])) {
            bcoll_set_value(&o[BCOLL_OPT_VARIABLE], o[BCOLL_OPT_ALTERNATE].value);
        } else {
            bcoll_set_value(&o[BCOLL_OPT_VARIABLE], "shifted");
        }
    }
    size_t lowered_n = 0;
    char *lowered = bu_lc(o[BCOLL_OPT_VARIABLE].value, strlen(o[BCOLL_OPT_VARIABLE].value), &lowered_n);
    bcoll_set_value(&o[BCOLL_OPT_VARIABLE], lowered);
    bcoll_set_value(&o[BCOLL_OPT_ALTERNATE], lowered);
    if (strcmp(lowered, "non-ignorable") == 0) {
        c->variable = BCOLL_VAR_NON_IGNORABLE;
    } else if (strcmp(lowered, "shifted") == 0) {
        c->variable = BCOLL_VAR_SHIFTED;
    } else if (strcmp(lowered, "shift-trimmed") == 0) {
        c->variable = BCOLL_VAR_SHIFT_TRIMMED;
    } else if (strcmp(lowered, "blanked") == 0) {
        c->variable = BCOLL_VAR_BLANKED;
    } else {
        bstr_printf(err, "Unicode::Collate unknown variable parameter name: %s", lowered);
        free(lowered);
        return false;
    }
    free(lowered);

    if (!o[BCOLL_OPT_BACKWARDS].defined) {
        c->backwards_flag = 0;
    } else {
        double backwards = bcoll_number(o[BCOLL_OPT_BACKWARDS].value);
        if (!bcoll_check_level(backwards, "backwards", err)) {
            return false;
        }
        c->backwards_flag = 1u << bcoll_iv(backwards);
    }

    /* rearrange must be an array reference; a string never is. Only undef (no rearrangement) can be given here. */
    if (o[BCOLL_OPT_REARRANGE].defined) {
        bstr_adds(err, "Unicode::Collate: list for rearrangement must be store in ARRAYREF");
        return false;
    }

    if (!o[BCOLL_OPT_NORMALIZATION].defined) {
        c->normalization = BCOLL_NORM_NONE;
    } else {
        const char *norm = o[BCOLL_OPT_NORMALIZATION].value;
        if (strcmp(norm, "D") == 0 || strcmp(norm, "NFD") == 0) {
            c->normalization = BCOLL_NORM_NFD;
        } else if (strcmp(norm, "prenormalized") == 0) {
            c->normalization = BCOLL_NORM_PRENORMALIZED;
        } else {
            /* Unicode::Normalize::normalize($form): the form without its NF prefix. */
            const char *form = norm;
            if (strncmp(form, "NF", 2) == 0) {
                form += 2;
            }
            if (strcmp(form, "C") == 0) {
                c->normalization = BCOLL_NORM_NFC;
            } else if (strcmp(form, "KD") == 0) {
                c->normalization = BCOLL_NORM_NFKD;
            } else if (strcmp(form, "KC") == 0) {
                c->normalization = BCOLL_NORM_NFKC;
            } else if (strcmp(form, "D") == 0) {
                c->normalization = BCOLL_NORM_NFD;
            } else if (strcmp(form, "FCD") == 0 || strcmp(form, "FCC") == 0) {
                bstr_printf(err, "the normalization form %s of Unicode::Collate is not implemented", norm);
                return false;
            } else {
                bstr_printf(err, "Unicode::Collate unknown normalization form name: %s", norm);
                return false;
            }
        }
    }

    /* The options whose values are Perl code (a true string would be called as code: not implemented). */
    static const BCollOpt code_options[] = {BCOLL_OPT_PREPROCESS, BCOLL_OPT_OVERRIDE_CJK, BCOLL_OPT_OVERRIDE_HANGUL,
                                            BCOLL_OPT_OVERRIDE_OUT};
    for (size_t i = 0; i < sizeof code_options / sizeof code_options[0]; ++i) {
        if (bcoll_true(&o[code_options[i]])) {
            bstr_printf(err, "the Unicode::Collate option %s (Perl code) is not implemented",
                        bcoll_option_names[code_options[i]]);
            return false;
        }
    }
    c->hangul_derived = !o[BCOLL_OPT_OVERRIDE_HANGUL].defined;

    c->upper_before_lower = bcoll_true(&o[BCOLL_OPT_UPPER_BEFORE_LOWER]);
    c->katakana_before_hiragana = bcoll_true(&o[BCOLL_OPT_KATAKANA_BEFORE_HIRAGANA]);
    c->ignore_level2 = bcoll_true(&o[BCOLL_OPT_IGNORE_LEVEL2]);
    c->identical = bcoll_true(&o[BCOLL_OPT_IDENTICAL]);
    c->highest_ffff = bcoll_true(&o[BCOLL_OPT_HIGHEST_FFFF]);
    c->minimal_fffe = bcoll_true(&o[BCOLL_OPT_MINIMAL_FFFE]);
    c->long_contraction = bcoll_true(&o[BCOLL_OPT_LONG_CONTRACTION]);
    c->hangul_terminator = bcoll_true(&o[BCOLL_OPT_HANGUL_TERMINATOR]);
    c->hangul_terminator_weight = 0;
    if (c->hangul_terminator) {
        /* pack('n', $term): the number's low 16 bits. */
        long term = bcoll_iv(bcoll_number(o[BCOLL_OPT_HANGUL_TERMINATOR].value));
        c->hangul_terminator_weight = (uint16_t)((unsigned long)term & 0xFFFFu);
    }
    return true;
}

/* ---- new ---- */

BColl *bcoll_new(const char *locale, int level, BStr *err) {
    char *accepted = bcoll_accept_locale(locale);
    const BCollTabLocale *data = NULL;
    const BCollTabLocaleName *name = bcoll_locale_file(accepted);
    if (name != NULL && name->locale >= 0) {
        data = &bcoll_tab_locales[name->locale];
    }
    if (data != NULL && data->override_cjk) {
        bstr_printf(err, "the collation tailoring of locale '%s' (Unicode::Collate::Locale '%s', with overrideCJK) is not "
                    "implemented", locale, accepted);
        free(accepted);
        return NULL;
    }
    BColl *c = xcalloc(1, sizeof(BColl));
    c->accepted_locale = accepted;
    BCollValue *o = c->options;

    /* read_table: the DUCET contractions (the XS "rest"; @version sets versionTable, which version() gives). */
    for (size_t i = 0; i < bcoll_tab_contraction_count; ++i) {
        const BCollTabContraction *t = &bcoll_tab_contractions[i];
        bool suppressed = false;
        if (data != NULL) {
            for (size_t k = 0; k < data->suppress_count; ++k) {
                if (data->suppress[k] == t->cps[0]) {
                    suppressed = true;
                }
            }
        }
        if (suppressed) {
            continue;
        }
        BCollSeq key;
        key.length = t->length;
        for (size_t k = 0; k < t->length; ++k) {
            key.cps[k] = t->cps[k];
        }
        BCollCe ces[32];
        size_t count = t->count;
        if (count > 32) {
            count = 32;
        }
        for (size_t k = 0; k < count; ++k) {
            ces[k] = bcoll_unpack_ducet(bcoll_tab_ces[t->at + k]);
        }
        bcoll_parse_entry(c, &key, ces, count, t->count == 0);
    }

    /* The locale's entry lines (parseEntry with $tailoring true), then its other parameters. */
    if (data != NULL) {
        size_t at = 0;
        while (at + 2 <= data->entries_length) {
            size_t ncps = data->entries[at];
            size_t nces = data->entries[at + 1];
            at += 2;
            if (ncps == 0 || ncps > BCOLL_MAX_KEY || nces > 32 || at + ncps + 3 * nces > data->entries_length) {
                bstr_printf(err, "the collation data of locale '%s' are damaged", accepted);
                bcoll_free(c);
                return NULL;
            }
            BCollSeq key;
            key.length = ncps;
            for (size_t k = 0; k < ncps; ++k) {
                key.cps[k] = data->entries[at + k];
            }
            at += ncps;
            BCollCe ces[32];
            for (size_t k = 0; k < nces; ++k) {
                ces[k].variable = (uint8_t)data->entries[at];
                ces[k].w[0] = (uint16_t)(data->entries[at + 1] >> 16);
                ces[k].w[1] = (uint16_t)(data->entries[at + 1] & 0xFFFFu);
                ces[k].w[2] = (uint16_t)(data->entries[at + 2] >> 16);
                ces[k].w[3] = (uint16_t)(data->entries[at + 2] & 0xFFFFu);
                at += 3;
            }
            bcoll_parse_entry(c, &key, ces, nces, nces == 0);
        }
        bcoll_set_value(&o[BCOLL_OPT_UPPER_BEFORE_LOWER], data->upper_before_lower);
        bcoll_set_value(&o[BCOLL_OPT_BACKWARDS], data->backwards);
        bcoll_set_value(&o[BCOLL_OPT_VARIABLE], data->variable);
        bcoll_set_value(&o[BCOLL_OPT_ALTERNATE], data->alternate);
    }

    /* new(): the defaults set only there. */
    if (level != 0) {
        char text[32];
        snprintf(text, sizeof text, "%d", level);
        bcoll_set_value(&o[BCOLL_OPT_LEVEL], text);
    } else {
        bcoll_set_value(&o[BCOLL_OPT_LEVEL], "4");
    }
    bcoll_set_value(&o[BCOLL_OPT_UCA_VERSION], "43");
    bcoll_set_value(&o[BCOLL_OPT_OVERRIDE_HANGUL], "");
    bcoll_set_value(&o[BCOLL_OPT_OVERRIDE_CJK], "");
    bcoll_set_value(&o[BCOLL_OPT_NORMALIZATION], "NFD");
    /* rearrange becomes [] (an array reference, which this holds as undef: no rearrangement). */
    bcoll_set_value(&o[BCOLL_OPT_REARRANGE], NULL);
    /* long_contraction = (22 <= 43 && 43 <= 24): Perl's false, "". */
    bcoll_set_value(&o[BCOLL_OPT_LONG_CONTRACTION], "");
    if (!bcoll_check(c, err)) {
        bcoll_free(c);
        return NULL;
    }
    return c;
}

void bcoll_free(BColl *c) {
    if (c == NULL) {
        return;
    }
    for (size_t i = 0; i < BCOLL_OPT_COUNT; ++i) {
        free(c->options[i].value);
    }
    free(c->accepted_locale);
    free(c->entries);
    free(c->maxes);
    free(c->ces);
    free(c);
}

/* ---- change ---- */

static int bcoll_option_index(const char *key) {
    for (int i = 0; i < BCOLL_OPT_COUNT; ++i) {
        if (strcmp(bcoll_option_names[i], key) == 0) {
            return i;
        }
    }
    return -1;
}

bool bcoll_change(BColl *c, const BCollOption *options, size_t count, BStr *err) {
    /* exists $hash{alternate}: with variable it is dropped, else it becomes variable. */
    bool has_variable = false;
    for (size_t i = 0; i < count; ++i) {
        if (strcmp(options[i].key, "variable") == 0) {
            has_variable = true;
        }
    }
    for (size_t i = 0; i < count; ++i) {
        const char *key = options[i].key;
        if (strcmp(key, "alternate") == 0) {
            if (has_variable) {
                continue;
            }
            key = "variable";
        }
        int index = bcoll_option_index(key);
        if (index >= 0) {
            bcoll_set_value(&c->options[index], options[i].value);
            continue;
        }
        for (size_t k = 0; k < sizeof bcoll_refused_names / sizeof bcoll_refused_names[0]; ++k) {
            if (strcmp(bcoll_refused_names[k], key) == 0) {
                bstr_printf(err, "change of %s via change() is not allowed!", key);
                return false;
            }
        }
        /* else: ignored, as Unicode::Collate ignores it */
    }
    return bcoll_check(c, err);
}

bool bcoll_option(const BColl *c, const char *key, BStr *value) {
    bstr_clear(value);
    int index = bcoll_option_index(key);
    if (index < 0) {
        return false;
    }
    if (!c->options[index].defined) {
        return false;
    }
    bstr_adds(value, c->options[index].value);
    return true;
}

const char *bcoll_getlocale(const BColl *c) {
    return c->accepted_locale;
}

bool bcoll_is_default_locale(const BColl *c) {
    return strcmp(c->accepted_locale, "default") == 0;
}

const char *bcoll_version(const BColl *c) {
    (void)c;
    return bcoll_tab_version;
}

/* ---- splitEnt ---- */

/* A growing list of code point sequences, or of CEs. */
typedef struct {
    BCollSeq *items;
    size_t count;
    size_t capacity;
} BCollSeqs;

typedef struct {
    BCollCe *items;
    size_t count;
    size_t capacity;
} BCollCes;

static void bcoll_ces_push(BCollCes *l, BCollCe ce) {
    l->items = xgrow(l->items, &l->capacity, l->count + 1, sizeof(BCollCe), 64);
    l->items[l->count] = ce;
    l->count += 1;
}

static bool bcoll_mapped(const BColl *c, const BCollSeq *key) {
    const BCollEntry *e = bcoll_find(c, key);
    if (e == NULL) {
        return false;
    }
    return e->mapped;
}

static bool bcoll_is_contraction(const BColl *c, const BCollSeq *key) {
    const BCollEntry *e = bcoll_find(c, key);
    if (e == NULL) {
        return false;
    }
    return e->contraction;
}

static bool bcoll_seq_append(BCollSeq *s, uint32_t cp) {
    if (s->length >= BCOLL_MAX_KEY) {
        return false;
    }
    s->cps[s->length] = cp;
    s->length += 1;
    return true;
}

/* The sequences of src (its code points; removed ones are marked by `removed`), as splitEnt($str) gives them. */
static void bcoll_split(const BColl *c, const uint32_t *src_cps, size_t n, BCollSeqs *out) {
    bool *removed = xcalloc(n + 1, sizeof(bool));
    size_t *out_positions = xmalloc((n + 1) * sizeof(size_t));
    size_t *out_uc_positions = xmalloc((n + 1) * sizeof(size_t));
    for (size_t i = 0; i < n; ++i) {
        if (removed[i]) {
            continue;
        }
        BCollSeq jcps;
        jcps.length = 1;
        jcps.cps[0] = src_cps[i];
        size_t max = bcoll_max_length(c, src_cps[i]);
        if (max > 0) {
            /* The longest contiguous contraction (removed code points skipped). */
            BCollSeq temp = jcps;
            size_t p = i + 1;
            while (temp.length < max && p < n) {
                if (removed[p]) {
                    p += 1;
                    continue;
                }
                if (!bcoll_seq_append(&temp, src_cps[p])) {
                    break;
                }
                if (bcoll_mapped(c, &temp)) {
                    jcps = temp;
                    i = p;
                }
                p += 1;
            }
            /* Discontiguous contractions with combining characters (when normalization is not undef). */
            if (c->normalization != BCOLL_NORM_NONE) {
                int pre_cc = 0;
                int pre_cc_uc = 0;
                BCollSeq jcps_uc = jcps;
                size_t out_count = 0;
                size_t out_uc_count = 0;
                for (size_t q = i + 1; q < n; ++q) {
                    if (removed[q]) {
                        continue;
                    }
                    int cur_cc = bu_ccc(src_cps[q]);
                    if (cur_cc == 0) {
                        break;
                    }
                    BCollSeq tail = jcps;
                    bool tail_ok = bcoll_seq_append(&tail, src_cps[q]);
                    if (pre_cc != cur_cc && tail_ok && bcoll_mapped(c, &tail)) {
                        jcps = tail;
                        out_positions[out_count] = q;
                        out_count += 1;
                    } else {
                        pre_cc = cur_cc;
                    }
                    if (!c->long_contraction) {
                        continue;
                    }
                    BCollSeq tail_uc = jcps_uc;
                    bool tail_uc_ok = bcoll_seq_append(&tail_uc, src_cps[q]);
                    if (pre_cc_uc != cur_cc && tail_uc_ok &&
                        (bcoll_mapped(c, &tail_uc) || bcoll_is_contraction(c, &tail_uc))) {
                        jcps_uc = tail_uc;
                        out_uc_positions[out_uc_count] = q;
                        out_uc_count += 1;
                    } else {
                        pre_cc_uc = cur_cc;
                    }
                }
                if (out_uc_count > 0 && bcoll_mapped(c, &jcps_uc)) {
                    jcps = jcps_uc;
                    for (size_t k = 0; k < out_uc_count; ++k) {
                        removed[out_uc_positions[k]] = true;
                    }
                } else {
                    for (size_t k = 0; k < out_count; ++k) {
                        removed[out_positions[k]] = true;
                    }
                }
            }
        }
        /* A completely ignorable one is skipped. */
        const BCollEntry *e = bcoll_find(c, &jcps);
        bool ignorable = false;
        if (e != NULL && e->mapped) {
            ignorable = e->count == 0;
        } else if (jcps.length == 1) {
            bool exists = false;
            uint32_t entry = bcoll_simple(jcps.cps[0], &exists);
            ignorable = exists && BCOLL_TAB_COUNT(entry) == 0;
        }
        if (ignorable) {
            continue;
        }
        out->items = xgrow(out->items, &out->capacity, out->count + 1, sizeof(BCollSeq), 64);
        out->items[out->count] = jcps;
        out->count += 1;
    }
    free(removed);
    free(out_positions);
    free(out_uc_positions);
}

/* ---- getWt ---- */

/* _derivCE_43 (ix 11): the two implicit CEs of a code point. */
static void bcoll_derived(uint32_t code, BCollCes *out) {
    bool basic_unified = false;
    bool tangut = false;
    bool nushu = false;
    bool khitan = false;
    if (code >= 0x4E00 && code <= 0xFA29) {
        if (code >= 0xFA0E) {
            static const uint8_t unified_compat[] = {1, 1, 0, 1, 0, 1, 1, 0, 0, 0, 0, 0, 0, 0,
                                                     0, 0, 0, 1, 0, 1, 0, 1, 1, 0, 0, 1, 1, 1};
            basic_unified = unified_compat[code - 0xFA0E] != 0;
        } else {
            basic_unified = code <= 0x9FFC;
        }
    } else {
        tangut = (code >= 0x17000 && code <= 0x187F7) || (code >= 0x18800 && code <= 0x18AFF) ||
                 (code >= 0x18D00 && code <= 0x18D08);
        nushu = code >= 0x1B170 && code <= 0x1B2FB;
        khitan = code >= 0x18B00 && code <= 0x18CD5;
    }
    uint32_t base = 0xFBC0;
    if (tangut) {
        base = 0xFB00;
    } else if (nushu) {
        base = 0xFB01;
    } else if (khitan) {
        base = 0xFB02;
    } else if (basic_unified) {
        base = 0xFB40;
    } else if ((code >= 0x3400 && code <= 0x4DBF) || (code >= 0x20000 && code <= 0x2A6DD) ||
               (code >= 0x2A700 && code <= 0x2B734) || (code >= 0x2B740 && code <= 0x2B81D) ||
               (code >= 0x2B820 && code <= 0x2CEA1) || (code >= 0x2CEB0 && code <= 0x2EBE0) ||
               (code >= 0x30000 && code <= 0x3134A)) {
        base = 0xFB80;
    }
    uint32_t aaaa = base + (code >> 15);
    uint32_t bbbb = (code & 0x7FFF) | 0x8000;
    if (tangut) {
        aaaa = base;
        bbbb = (code - 0x17000) | 0x8000;
    } else if (nushu) {
        aaaa = base;
        bbbb = (code - 0x1B170) | 0x8000;
    } else if (khitan) {
        aaaa = base;
        bbbb = (code - 0x18B00) | 0x8000;
    }
    BCollCe a;
    a.variable = 0;
    a.w[0] = (uint16_t)(aaaa & 0xFFFF);
    a.w[1] = 0x20;
    a.w[2] = 0x02;
    a.w[3] = (uint16_t)(code & 0xFFFF);
    BCollCe b;
    b.variable = 0;
    b.w[0] = (uint16_t)(bbbb & 0xFFFF);
    b.w[1] = 0;
    b.w[2] = 0;
    b.w[3] = (uint16_t)(code & 0xFFFF);
    bcoll_ces_push(out, a);
    bcoll_ces_push(out, b);
}

/* The CEs of one sequence before varCE: the mapping, the simple table, or derived. */
static void bcoll_lookup(const BColl *c, const BCollSeq *key, BCollCes *out) {
    const BCollEntry *e = bcoll_find(c, key);
    if (e != NULL && e->mapped) {
        for (size_t i = 0; i < e->count; ++i) {
            bcoll_ces_push(out, c->ces[e->at + i]);
        }
        return;
    }
    if (key->length != 1) {
        return; /* cannot happen: a sequence of several code points is made only when it is mapped */
    }
    bool exists = false;
    uint32_t entry = bcoll_simple(key->cps[0], &exists);
    if (exists && BCOLL_TAB_COUNT(entry) > 0) {
        for (uint32_t i = 0; i < BCOLL_TAB_COUNT(entry); ++i) {
            bcoll_ces_push(out, bcoll_unpack_ducet(bcoll_tab_ces[BCOLL_TAB_AT(entry) + i]));
        }
        return;
    }
    bcoll_derived(key->cps[0], out);
}

/* varCE. */
static BCollCe bcoll_var_ce(const BColl *c, BCollCe v) {
    BCollCe d = v;
    if (c->ignore_level2 && d.w[0] == 0 && d.w[1] != 0) {
        d.w[1] = 0;
        d.w[2] = 0;
    }
    switch (c->variable) {
    case BCOLL_VAR_NON_IGNORABLE:
        break;
    case BCOLL_VAR_BLANKED:
        if (v.variable) {
            d.w[0] = 0;
            d.w[1] = 0;
            d.w[2] = 0;
        }
        break;
    case BCOLL_VAR_SHIFTED:
    case BCOLL_VAR_SHIFT_TRIMMED:
        if (v.variable) {
            d.w[3] = d.w[0];
            d.w[0] = 0;
            d.w[1] = 0;
            d.w[2] = 0;
        } else {
            /* totwt: the sum of the six bytes of levels 1 to 3 (0 exactly when they are all 0). */
            bool total = d.w[0] != 0 || d.w[1] != 0 || d.w[2] != 0;
            if (c->variable == BCOLL_VAR_SHIFTED && total) {
                if (d.w[0] == 0x0001) {
                    d.w[3] = d.w[0]; /* XXX: CollationAuxiliary-6.2.0 */
                } else if (d.w[1] == 0 && d.w[2] == 0) {
                    d.w[3] = 0; /* UCA_Version >= 36: completely ignorable or the second derived CE */
                } else {
                    d.w[3] = 0xFFFF;
                }
            } else {
                d.w[3] = 0;
            }
        }
        break;
    }
    return d;
}

/* _decompHangul. */
static size_t bcoll_decomp_hangul(uint32_t code, uint32_t out[3]) {
    uint32_t sindex = code - 0xAC00;
    out[0] = sindex / 588 + 0x1100;
    out[1] = (sindex % 588) / 28 + 0x1161;
    if (sindex % 28 != 0) {
        out[2] = sindex % 28 + 0x11A7;
        return 3;
    }
    return 2;
}

static void bcoll_seq_from(BCollSeq *s, const uint32_t *cps, size_t n) {
    s->length = n;
    for (size_t i = 0; i < n; ++i) {
        s->cps[i] = cps[i];
    }
}

/* getWt: the CEs of one sequence, after varCE, appended to out. */
static void bcoll_get_wt(const BColl *c, const BCollSeq *u, BCollCes *out) {
    BCollCes raw = {0};
    bool single = u->length == 1;
    uint32_t cp = u->cps[0];
    const BCollEntry *e = bcoll_find(c, u);
    bool simple_exists = false;
    uint32_t simple_entry = 0;
    if (single) {
        simple_entry = bcoll_simple(cp, &simple_exists);
    }
    if (single && cp == 0xFFFF && c->highest_ffff) {
        BCollCe high = {0, {0xFFFE, 0x20, 0x5, 0xFFFF}};
        bcoll_ces_push(&raw, high);
    } else if (single && cp == 0xFFFE && c->minimal_fffe) {
        BCollCe low = {0, {1, 0x20, 0x5, 0xFFFE}};
        bcoll_ces_push(&raw, low);
    } else if (e != NULL && e->mapped) {
        bcoll_lookup(c, u, &raw);
    } else if (single && simple_exists && BCOLL_TAB_COUNT(simple_entry) > 0) {
        bcoll_lookup(c, u, &raw);
    } else if (single && cp >= 0xAC00 && cp <= 0xD7A3) {
        if (c->hangul_derived) {
            bcoll_derived(cp, &raw);
        } else {
            uint32_t dec[3];
            size_t count = bcoll_decomp_hangul(cp, dec);
            BCollSeq pieces[3];
            size_t piece_count = 0;
            if (count == 2) {
                BCollSeq both;
                bcoll_seq_from(&both, dec, 2);
                if (bcoll_mapped(c, &both)) {
                    pieces[0] = both;
                    piece_count = 1;
                } else {
                    bcoll_seq_from(&pieces[0], dec, 1);
                    bcoll_seq_from(&pieces[1], dec + 1, 1);
                    piece_count = 2;
                }
            } else {
                bcoll_seq_from(&pieces[0], dec, 1);
                bcoll_seq_from(&pieces[1], dec + 1, 1);
                bcoll_seq_from(&pieces[2], dec + 2, 1);
                piece_count = 3;
                if (bcoll_max_length(c, dec[0]) > 0) {
                    BCollSeq lvt;
                    bcoll_seq_from(&lvt, dec, 3);
                    BCollSeq lv;
                    bcoll_seq_from(&lv, dec, 2);
                    if (bcoll_mapped(c, &lvt)) {
                        pieces[0] = lvt;
                        piece_count = 1;
                    } else if (bcoll_mapped(c, &lv)) {
                        pieces[0] = lv;
                        bcoll_seq_from(&pieces[1], dec + 2, 1);
                        piece_count = 2;
                    }
                }
                if (piece_count == 3 && bcoll_max_length(c, dec[1]) > 0) {
                    BCollSeq vt;
                    bcoll_seq_from(&vt, dec + 1, 2);
                    if (bcoll_mapped(c, &vt)) {
                        pieces[1] = vt;
                        piece_count = 2;
                    }
                }
            }
            for (size_t i = 0; i < piece_count; ++i) {
                bcoll_lookup(c, &pieces[i], &raw);
            }
        }
    } else if (single) {
        bcoll_derived(cp, &raw);
    }
    for (size_t i = 0; i < raw.count; ++i) {
        bcoll_ces_push(out, bcoll_var_ce(c, raw.items[i]));
    }
    free(raw.items);
}

/* getHST(code, 43). */
static const char *bcoll_hst(uint32_t code) {
    if (code >= 0xAC00 && code <= 0xD7A3) {
        if ((code - 0xAC00) % 28 != 0) {
            return "LVT";
        }
        return "LV";
    }
    if ((code >= 0x1100 && code <= 0x115F) || (code >= 0xA960 && code <= 0xA97C)) {
        return "L";
    }
    if ((code >= 0x1160 && code <= 0x11A7) || (code >= 0xD7B0 && code <= 0xD7C6)) {
        return "V";
    }
    if ((code >= 0x11A8 && code <= 0x11FF) || (code >= 0xD7CB && code <= 0xD7FB)) {
        return "T";
    }
    return "";
}

/* ---- getSortKey ---- */

static void bcoll_key_add16(BStr *key, unsigned value) {
    char b[2];
    b[0] = (char)((value >> 8) & 0xFF);
    b[1] = (char)(value & 0xFF);
    bstr_add(key, b, 2);
}

/* mk_SortKey. */
static void bcoll_make_key(const BColl *c, BCollCes *buf, BStr *key) {
    if (buf->count == 0) {
        for (int i = 0; i < 3; ++i) {
            bcoll_key_add16(key, 0);
        }
        return;
    }
    int level = c->level;
    bool v2i = c->variable != BCOLL_VAR_NON_IGNORABLE;
    uint16_t *levels[4] = {NULL, NULL, NULL, NULL};
    size_t lengths[4] = {0, 0, 0, 0};
    for (int lv = 0; lv < level; ++lv) {
        levels[lv] = xmalloc((buf->count + 1) * sizeof(uint16_t));
    }
    bool last_is_var = false;
    for (size_t i = 0; i < buf->count; ++i) {
        BCollCe *v = &buf->items[i];
        if (v2i) {
            if (v->variable) {
                last_is_var = true;
            } else if (v->w[0] != 0) {
                last_is_var = false;
            } else if (last_is_var) {
                continue;
            }
        }
        if (v->w[2] < 0x100) {
            unsigned t = v->w[2];
            if (c->upper_before_lower) {
                if (t >= 0x8 && t <= 0xC) {
                    t -= 6;
                } else if (t >= 0x2 && t <= 0x6) {
                    t += 6;
                } else if (t == 0x1C) {
                    t += 1;
                } else if (t == 0x1D) {
                    t -= 1;
                }
            }
            if (c->katakana_before_hiragana) {
                if (t >= 0x0F && t <= 0x13) {
                    t -= 2;
                } else if (t >= 0xD && t <= 0xE) {
                    t += 5;
                }
            }
            v->w[2] = (uint16_t)t;
        }
        for (int lv = 0; lv < level; ++lv) {
            if (v->w[lv] != 0) {
                levels[lv][lengths[lv]] = v->w[lv];
                lengths[lv] += 1;
            }
        }
    }
    for (int lv = 0; lv < level; ++lv) {
        if ((c->backwards_flag & (1u << (lv + 1))) != 0) {
            for (size_t k = lengths[lv]; k > 0; --k) {
                bcoll_key_add16(key, levels[lv][k - 1]);
            }
        } else {
            for (size_t k = 0; k < lengths[lv]; ++k) {
                bcoll_key_add16(key, levels[lv][k]);
            }
        }
        if (lv + 1 < 4) {
            bcoll_key_add16(key, 0);
        }
    }
    for (int lv = level; lv < 4; ++lv) {
        if (lv + 1 < 4) {
            bcoll_key_add16(key, 0);
        }
    }
    for (int lv = 0; lv < level; ++lv) {
        free(levels[lv]);
    }
}

void bcoll_sort_key(const BColl *c, const char *text, size_t length, BStr *key) {
    bstr_clear(key);
    /* process: the normalization. */
    char *normalized = NULL;
    size_t normalized_n = 0;
    switch (c->normalization) {
    case BCOLL_NORM_NONE:
    case BCOLL_NORM_PRENORMALIZED:
        normalized = xstrndup(text, length);
        normalized_n = length;
        break;
    case BCOLL_NORM_NFD:
        normalized = bu_nfd(text, length, &normalized_n);
        break;
    case BCOLL_NORM_NFC:
        normalized = bu_nfc(text, length, &normalized_n);
        break;
    case BCOLL_NORM_NFKD:
        normalized = bu_nfkd(text, length, &normalized_n);
        break;
    case BCOLL_NORM_NFKC:
        normalized = bu_nfkc(text, length, &normalized_n);
        break;
    }
    uint32_t *cps = xmalloc((normalized_n + 1) * sizeof(uint32_t));
    size_t n = 0;
    size_t pos = 0;
    while (pos < normalized_n) {
        cps[n] = bu_decode(normalized, normalized_n, &pos);
        n += 1;
    }
    free(normalized);

    BCollSeqs entries = {0};
    bcoll_split(c, cps, n, &entries);
    BCollCes buf = {0};
    if (c->hangul_terminator) {
        BCollCe term_raw = {0, {c->hangul_terminator_weight, 0, 0, 0}};
        BCollCe term = bcoll_var_ce(c, term_raw);
        char pre[BCOLL_MAX_KEY * 3 + 1];
        pre[0] = 0;
        for (size_t i = 0; i < entries.count; ++i) {
            char cur[BCOLL_MAX_KEY * 3 + 1];
            cur[0] = 0;
            for (size_t k = 0; k < entries.items[i].length; ++k) {
                strcat(cur, bcoll_hst(entries.items[i].cps[k]));
            }
            size_t pre_n = strlen(pre);
            char pre_last = 0;
            if (pre_n > 0) {
                pre_last = pre[pre_n - 1];
            }
            char cur_first = cur[0];
            bool push = false;
            if (pre_n > 0 && cur_first == 0) {
                push = true;
            } else if (pre_last == 'L' && cur_first == 'T') {
                push = true;
            } else if (pre_last == 'V' && cur_first == 'L') {
                push = true;
            } else if (pre_last == 'T' && (cur_first == 'L' || cur_first == 'V')) {
                push = true;
            }
            if (push) {
                bcoll_ces_push(&buf, term);
            }
            memcpy(pre, cur, sizeof pre);
            bcoll_get_wt(c, &entries.items[i], &buf);
        }
        if (pre[0] != 0) {
            bcoll_ces_push(&buf, term);
        }
    } else {
        for (size_t i = 0; i < entries.count; ++i) {
            bcoll_get_wt(c, &entries.items[i], &buf);
        }
    }
    bcoll_make_key(c, &buf, key);
    if (c->identical || c->level == 4) {
        bcoll_key_add16(key, 0);
        if (c->identical) {
            for (size_t i = 0; i < n; ++i) {
                char b[4];
                b[0] = (char)((cps[i] >> 24) & 0xFF);
                b[1] = (char)((cps[i] >> 16) & 0xFF);
                b[2] = (char)((cps[i] >> 8) & 0xFF);
                b[3] = (char)(cps[i] & 0xFF);
                bstr_add(key, b, 4);
            }
        }
    }
    free(buf.items);
    free(entries.items);
    free(cps);
}

/* visualizeSortKey (UCA_Version >= 9). */
void bcoll_view_sort_key(const BColl *c, const char *text, size_t length, BStr *out) {
    static const char upperhex[] = "0123456789ABCDEF";
    BStr key = {0};
    bcoll_sort_key(c, text, length, &key);
    bstr_clear(out);
    bstr_addc(out, '[');
    const uint8_t *s = (const uint8_t *)bstr_cstr(&key);
    size_t sep = 0;
    char last = '[';
    for (size_t i = 0; i + 1 < key.length; i += 2) {
        unsigned uv = ((unsigned)s[i] << 8) | s[i + 1];
        if (uv != 0 || sep >= 4) {
            if (last != '[') {
                bstr_addc(out, ' ');
            }
            bstr_addc(out, upperhex[(s[i] >> 4) & 0xF]);
            bstr_addc(out, upperhex[s[i] & 0xF]);
            bstr_addc(out, upperhex[(s[i + 1] >> 4) & 0xF]);
            bstr_addc(out, upperhex[s[i + 1] & 0xF]);
            last = 'x';
        } else {
            if (last != '[') {
                bstr_addc(out, ' ');
            }
            bstr_addc(out, '|');
            last = '|';
            sep += 1;
        }
    }
    bstr_addc(out, ']');
    bstr_free(&key);
}

int bcoll_key_compare(const char *a, size_t a_length, const char *b, size_t b_length) {
    size_t n = a_length;
    if (b_length < n) {
        n = b_length;
    }
    int r = 0;
    if (n > 0) {
        r = memcmp(a, b, n);
    }
    if (r < 0) {
        return -1;
    }
    if (r > 0) {
        return 1;
    }
    if (a_length < b_length) {
        return -1;
    }
    if (a_length > b_length) {
        return 1;
    }
    return 0;
}

int bcoll_compare(const BColl *c, const char *a, size_t a_length, const char *b, size_t b_length) {
    BStr ka = {0};
    BStr kb = {0};
    bcoll_sort_key(c, a, a_length, &ka);
    bcoll_sort_key(c, b, b_length, &kb);
    int r = bcoll_key_compare(bstr_cstr(&ka), ka.length, bstr_cstr(&kb), kb.length);
    bstr_free(&ka);
    bstr_free(&kb);
    return r;
}
