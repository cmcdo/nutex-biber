/* nutex-biber, a C port of Biber 2.21 for NuTeX: Artistic License 2.0 (LICENSE), with the notices in NOTICE.
 * Ported from Biber 2.21's lib/Biber/LangTags.pm and lib/Biber/LangTag.pm. */
/* Biber::LangTags and Biber::LangTag (Biber/LangTags.pm, Biber/LangTag.pm) over PVs: see biber_langtag.h.
 *
 * Biber's grammar (Parse::RecDescent, with $::RD_AUTOACTION = q{ [@item] }):
 *
 *   languagetag: (grandfathered|langtag|privateuse) eostring { $return = $item[1] }
 *   langtag: language seporend (script seporend)(?) (region seporend)(?) (variant seporend)(s?)
 *            (extension seporend)(s?) privateuse(?)
 *   language: ((ALPHA)(2..3) extlang)|ALPHA(4)|ALPHA(5..8)
 *   extlang: ('-' ALPHA(3) ...seporend)(0..3)
 *   script: ALPHA(4)
 *   region: ALPHA(2)|DIGIT(3)
 *   variant: alphanum(5..8)|DIGIT alphanum(3)
 *   extension: singleton ('-' alphanum(2..8))(s)
 *   singleton: DIGIT|/[A-W]/|/[YZ]/|/[a-w]/|/[yz]/
 *   privateuse: 'x' ('-' alphanum(1..8))(s)
 *   grandfathered: irregular|regular
 *   irregular: 'en-GB-oed'|'i-ami'|... (17 literals)      regular: 'art-lojban'|... (9 literals)
 *   alphanum: ALPHA|DIGIT     ALPHA: /[a-zA-z]/     DIGIT: /[0-9]/
 *   seporend: eostring|'-'    eostring: /^\Z/
 *
 * Parse::RecDescent's rules, which this parser follows: the productions of a rule are tried in order and the first that
 * succeeds is the rule's value (there is no backtracking into a rule that succeeded, so 'zh-min' matching the start of
 * "zh-min-nan" makes the whole tag fail); a repetition takes as many as it can and never gives any back; before every
 * terminal the skip pattern \s* is matched (Perl's \s, so white space between tokens is allowed); a failed item restores
 * the text. A production's value is [rule name, item values...], a repetition's an array of the values, a parenthesised
 * group a production of an implicit rule (its name here is "_alternation", which _bcp47extract treats as Biber's
 * implicit names), a terminal's the text it matched. ALPHA's class [a-zA-z] also takes the six characters [\]^_`. */
#include "biber_core.h"
#include "biber_uni.h"

#include <stdint.h>
#include <string.h>

typedef struct {
    const char *text;
    size_t length;
    size_t pos;
} Parser;

/* ---- terminals ---- */

static void skip(Parser *p) {
    while (p->pos < p->length) {
        size_t next = p->pos;
        uint32_t c = bu_decode(p->text, p->length, &next);
        if (!bu_is_space(c)) {
            return;
        }
        p->pos = next;
    }
}

/* A one-byte class terminal: the matched character, or NULL (the text restored). */
static PV *byte_class(Parser *p, bool (*in)(unsigned char)) {
    size_t start = p->pos;
    skip(p);
    if (p->pos < p->length && in((unsigned char)p->text[p->pos])) {
        PV *v = pv_strn(p->text + p->pos, 1);
        p->pos += 1;
        return v;
    }
    p->pos = start;
    return NULL;
}

static PV *literal(Parser *p, const char *lit) {
    size_t start = p->pos;
    skip(p);
    size_t n = strlen(lit);
    if (p->length - p->pos >= n && memcmp(p->text + p->pos, lit, n) == 0) {
        p->pos += n;
        return pv_str(lit);
    }
    p->pos = start;
    return NULL;
}

static bool in_alpha(unsigned char c) {
    /* [a-zA-z]: a-z, and A (0x41) to z (0x7A) */
    return c >= 0x41 && c <= 0x7A;
}

static bool in_digit(unsigned char c) {
    return c >= '0' && c <= '9';
}

static bool in_a_w_upper(unsigned char c) {
    return c >= 'A' && c <= 'W';
}

static bool in_yz_upper(unsigned char c) {
    return c == 'Y' || c == 'Z';
}

static bool in_a_w_lower(unsigned char c) {
    return c >= 'a' && c <= 'w';
}

static bool in_yz_lower(unsigned char c) {
    return c == 'y' || c == 'z';
}

static PV *node1(const char *rule, PV *a) {
    PV *n = pv_array();
    pv_push(n, pv_str(rule));
    pv_push(n, a);
    return n;
}

static PV *node2(const char *rule, PV *a, PV *b) {
    PV *n = node1(rule, a);
    pv_push(n, b);
    return n;
}

static PV *node3(const char *rule, PV *a, PV *b, PV *c) {
    PV *n = node2(rule, a, b);
    pv_push(n, c);
    return n;
}

/* ---- rules ---- */

typedef PV *(*Rule)(Parser *p);

/* rule(min..max): an array of the values, or NULL with the text restored when fewer than min match */
static PV *repeat(Parser *p, Rule rule, size_t min, size_t max) {
    size_t start = p->pos;
    PV *values = pv_array();
    while (pv_count(values) < max) {
        PV *v = rule(p);
        if (v == NULL) {
            break;
        }
        pv_push(values, v);
    }
    if (pv_count(values) < min) {
        p->pos = start;
        return NULL;
    }
    return values;
}

static PV *r_alpha(Parser *p) {
    PV *v = byte_class(p, in_alpha);
    if (v == NULL) {
        return NULL;
    }
    return node1("ALPHA", v);
}

static PV *r_digit(Parser *p) {
    PV *v = byte_class(p, in_digit);
    if (v == NULL) {
        return NULL;
    }
    return node1("DIGIT", v);
}

static PV *r_alphanum(Parser *p) {
    PV *v = r_alpha(p);
    if (v == NULL) {
        v = r_digit(p);
    }
    if (v == NULL) {
        return NULL;
    }
    return node1("alphanum", v);
}

static PV *r_eostring(Parser *p) {
    size_t start = p->pos;
    skip(p);
    if (p->pos == p->length) {
        return node1("eostring", pv_str(""));
    }
    p->pos = start;
    return NULL;
}

static PV *r_seporend(Parser *p) {
    PV *v = r_eostring(p);
    if (v != NULL) {
        return node1("seporend", v);
    }
    v = literal(p, "-");
    if (v != NULL) {
        return node1("seporend", v);
    }
    return NULL;
}

/* (ALPHA) */
static PV *g_alpha(Parser *p) {
    PV *v = r_alpha(p);
    if (v == NULL) {
        return NULL;
    }
    return node1("_alternation", v);
}

/* '-' ALPHA(3) ...seporend */
static PV *g_extlang(Parser *p) {
    size_t start = p->pos;
    PV *dash = literal(p, "-");
    if (dash == NULL) {
        return NULL;
    }
    PV *alphas = repeat(p, r_alpha, 3, 3);
    if (alphas == NULL) {
        p->pos = start;
        return NULL;
    }
    size_t before = p->pos;
    PV *ahead = r_seporend(p);
    p->pos = before; /* a lookahead consumes nothing */
    if (ahead == NULL) {
        p->pos = start;
        return NULL;
    }
    return node3("_alternation", dash, alphas, ahead);
}

static PV *r_extlang(Parser *p) {
    return node1("extlang", repeat(p, g_extlang, 0, 3));
}

/* (ALPHA)(2..3) extlang */
static PV *g_language(Parser *p) {
    size_t start = p->pos;
    PV *alphas = repeat(p, g_alpha, 2, 3);
    if (alphas == NULL) {
        return NULL;
    }
    PV *ext = r_extlang(p); /* (0..3): always succeeds */
    (void)start;
    return node2("_alternation", alphas, ext);
}

static PV *r_language(Parser *p) {
    PV *v = g_language(p);
    if (v != NULL) {
        return node1("language", v);
    }
    v = repeat(p, r_alpha, 4, 4);
    if (v != NULL) {
        return node1("language", v);
    }
    v = repeat(p, r_alpha, 5, 8);
    if (v != NULL) {
        return node1("language", v);
    }
    return NULL;
}

static PV *r_script(Parser *p) {
    PV *v = repeat(p, r_alpha, 4, 4);
    if (v == NULL) {
        return NULL;
    }
    return node1("script", v);
}

static PV *r_region(Parser *p) {
    PV *v = repeat(p, r_alpha, 2, 2);
    if (v == NULL) {
        v = repeat(p, r_digit, 3, 3);
    }
    if (v == NULL) {
        return NULL;
    }
    return node1("region", v);
}

static PV *r_variant(Parser *p) {
    PV *v = repeat(p, r_alphanum, 5, 8);
    if (v != NULL) {
        return node1("variant", v);
    }
    size_t start = p->pos;
    PV *d = r_digit(p);
    if (d == NULL) {
        return NULL;
    }
    PV *rest = repeat(p, r_alphanum, 3, 3);
    if (rest == NULL) {
        p->pos = start;
        return NULL;
    }
    return node2("variant", d, rest);
}

static PV *r_singleton(Parser *p) {
    PV *v = r_digit(p);
    if (v != NULL) {
        return node1("singleton", v);
    }
    bool (*classes[])(unsigned char) = {in_a_w_upper, in_yz_upper, in_a_w_lower, in_yz_lower};
    for (size_t i = 0; i < 4; ++i) {
        v = byte_class(p, classes[i]);
        if (v != NULL) {
            return node1("singleton", v);
        }
    }
    return NULL;
}

/* '-' alphanum(lo..hi) */
static PV *dash_alphanums(Parser *p, size_t lo, size_t hi) {
    size_t start = p->pos;
    PV *dash = literal(p, "-");
    if (dash == NULL) {
        return NULL;
    }
    PV *alnums = repeat(p, r_alphanum, lo, hi);
    if (alnums == NULL) {
        p->pos = start;
        return NULL;
    }
    return node2("_alternation", dash, alnums);
}

static PV *g_extension_part(Parser *p) {
    return dash_alphanums(p, 2, 8);
}

static PV *g_privateuse_part(Parser *p) {
    return dash_alphanums(p, 1, 8);
}

static PV *r_extension(Parser *p) {
    size_t start = p->pos;
    PV *s = r_singleton(p);
    if (s == NULL) {
        return NULL;
    }
    PV *parts = repeat(p, g_extension_part, 1, SIZE_MAX);
    if (parts == NULL) {
        p->pos = start;
        return NULL;
    }
    return node2("extension", s, parts);
}

static PV *r_privateuse(Parser *p) {
    size_t start = p->pos;
    PV *x = literal(p, "x");
    if (x == NULL) {
        return NULL;
    }
    PV *parts = repeat(p, g_privateuse_part, 1, SIZE_MAX);
    if (parts == NULL) {
        p->pos = start;
        return NULL;
    }
    return node2("privateuse", x, parts);
}

static const char *const IRREGULAR[] = {
    "en-GB-oed", "i-ami", "i-bnn", "i-default", "i-enochian", "i-hak", "i-klingon", "i-lux", "i-mingo", "i-navajo",
    "i-pwn", "i-tao", "i-tay", "i-tsu", "sgn-BE-FR", "sgn-BE-NL", "sgn-CH-DE",
};

static const char *const REGULAR[] = {
    "art-lojban", "cel-gaulish", "no-bok", "no-nyn", "zh-guoyu", "zh-hakka", "zh-min", "zh-min-nan", "zh-xiang",
};

static PV *r_grandfathered(Parser *p) {
    for (size_t i = 0; i < sizeof IRREGULAR / sizeof IRREGULAR[0]; ++i) {
        PV *v = literal(p, IRREGULAR[i]);
        if (v != NULL) {
            return node1("grandfathered", node1("irregular", v));
        }
    }
    for (size_t i = 0; i < sizeof REGULAR / sizeof REGULAR[0]; ++i) {
        PV *v = literal(p, REGULAR[i]);
        if (v != NULL) {
            return node1("grandfathered", node1("regular", v));
        }
    }
    return NULL;
}

/* (rule seporend) */
static PV *group_with_sep(Parser *p, Rule rule) {
    size_t start = p->pos;
    PV *v = rule(p);
    if (v == NULL) {
        return NULL;
    }
    PV *s = r_seporend(p);
    if (s == NULL) {
        p->pos = start;
        return NULL;
    }
    return node2("_alternation", v, s);
}

static PV *g_script(Parser *p) {
    return group_with_sep(p, r_script);
}

static PV *g_region(Parser *p) {
    return group_with_sep(p, r_region);
}

static PV *g_variant(Parser *p) {
    return group_with_sep(p, r_variant);
}

static PV *g_extension(Parser *p) {
    return group_with_sep(p, r_extension);
}

static PV *r_langtag(Parser *p) {
    size_t start = p->pos;
    PV *lang = r_language(p);
    if (lang == NULL) {
        return NULL;
    }
    PV *sep = r_seporend(p);
    if (sep == NULL) {
        p->pos = start;
        return NULL;
    }
    PV *n = node2("langtag", lang, sep);
    /* The optional and (s?) repetitions always succeed. */
    pv_push(n, repeat(p, g_script, 0, 1));
    pv_push(n, repeat(p, g_region, 0, 1));
    pv_push(n, repeat(p, g_variant, 0, SIZE_MAX));
    pv_push(n, repeat(p, g_extension, 0, SIZE_MAX));
    pv_push(n, repeat(p, r_privateuse, 0, 1));
    return n;
}

static PV *r_languagetag(Parser *p) {
    PV *v = r_grandfathered(p);
    if (v == NULL) {
        v = r_langtag(p);
    }
    if (v == NULL) {
        v = r_privateuse(p);
    }
    if (v == NULL) {
        return NULL;
    }
    PV *group = node1("_alternation", v);
    if (r_eostring(p) == NULL) {
        return NULL;
    }
    return group; /* { $return = $item[1] } */
}

/* ---- Biber::LangTags ---- */

static const char *const PART_NAMES[] = {
    "language", "extlang", "script", "region", "variant", "extension", "privateuse", "grandfathered",
};

static bool is_part(PV *name) {
    for (size_t i = 0; i < sizeof PART_NAMES / sizeof PART_NAMES[0]; ++i) {
        if (pv_eq(name, PART_NAMES[i])) {
            return true;
        }
    }
    return false;
}

static bool is_multiple(PV *part) {
    return pv_eq(part, "extlang") || pv_eq(part, "variant") || pv_eq(part, "extension") || pv_eq(part, "privateuse");
}

PV *blt_langtags_new(void) {
    return pv_bless(pv_hash(), "Biber::LangTags");
}

PV *blt_langtags_parse(PV *self, PV *tag) {
    (void)self;
    Parser p = {pv_s(tag), pv_len(tag), 0};
    PV *tree = r_languagetag(&p);
    if (tree == NULL) {
        return pv_undef();
    }
    return blt_langtag_new(blt__bcp47extract(tree, NULL, NULL));
}

/* $tag->{$k} .= $s */
static void append(PV *tag, PV *k, PV *s) {
    PV *old = pv_getn(tag, pv_s(k), pv_len(k));
    pv_setn(tag, pv_s(k), pv_len(k), pl_concat(old, s));
}

/* The depth of the tree is fixed by the grammar (at most eight levels), so the recursion is bounded. */
PV *blt__bcp47extract(PV *tree, PV *part, PV *tag) {
    if (!pv_defined(part)) {
        part = K("");
    }
    if (tag == NULL || !pv_is_hash(tag)) {
        tag = pv_hash();
    }
    if (!pv_is_array(tree)) {
        return pv_undef();
    }
    if (pv_count(tree) == 0) {
        return pv_undef();
    }
    PV *head = pv_at(tree, 0);
    if (pv_is_str(head) && pv_eq(head, "seporend")) {
        return pv_undef(); /* ignore internal seps or end of tag */
    }
    bool multiple = pv_true(part) && is_multiple(part);
    if (pv_is_array(head)) {
        /* one level above terminal tokens - loop over them all */
        for (size_t i = 0; i < pv_count(tree); ++i) {
            blt__bcp47extract(pv_at(tree, i), part, tag);
        }
        if (multiple) {
            PV *acc = pv_get(tag, "acc");
            if (pv_true(acc)) {
                PV *list = pv_getn(tag, pv_s(part), pv_len(part));
                if (!pv_is_array(list)) {
                    list = pv_array();
                    pv_setn(tag, pv_s(part), pv_len(part), list);
                }
                pv_push(list, acc);
            }
        }
    } else if (pv_eq(head, "alphanum")) { /* shortcut */
        PV *c = pv_at(pv_at(tree, 1), 1);
        if (multiple) {
            append(tag, K("acc"), c);
        } else {
            append(tag, part, c);
        }
        return pv_undef();
    } else if (pv_eq(head, "ALPHA") || pv_eq(head, "DIGIT") || pv_eq(head, "irregular") || pv_eq(head, "regular")) {
        /* terminal tokens - bottom of recursion */
        PV *c = pv_at(tree, 1);
        if (multiple) {
            append(tag, K("acc"), c);
        } else {
            append(tag, part, c);
        }
        return pv_undef();
    } else if (is_part(head)) {
        /* Found a valid part, recurse with part name as context */
        pv_set(tag, "acc", pv_str(""));
        for (size_t i = 1; i < pv_count(tree); ++i) {
            blt__bcp47extract(pv_at(tree, i), head, tag);
        }
    } else {
        /* Found an intermediate production, ignore and recurse */
        for (size_t i = 1; i < pv_count(tree); ++i) {
            blt__bcp47extract(pv_at(tree, i), part, tag);
        }
    }
    pv_delete(tag, "acc");
    return tag;
}

/* ---- Biber::LangTag ---- */

PV *blt_langtag_new(PV *parts) {
    if (!pv_is_hash(parts)) {
        pl_die("LangTag.pm", "Can't bless non-reference value");
    }
    return pv_bless(parts, "Biber::LangTag");
}

PV *blt_langtag_dump(PV *self) {
    PV *parts = pv_hash();
    /* Perl: keys %bcp47parts in hash order; the order of a hash does not matter to its users */
    for (size_t i = 0; i < sizeof PART_NAMES / sizeof PART_NAMES[0]; ++i) {
        PV *v = pv_get(self, PART_NAMES[i]);
        if (pv_defined(v)) {
            pv_set(parts, PART_NAMES[i], v);
        }
    }
    return parts;
}
