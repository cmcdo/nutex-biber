/* nutex-biber, a C port of Biber 2.21 for NuTeX: Artistic License 2.0 (LICENSE), with the notices in NOTICE.
 * Ported from Biber 2.21's lib/Biber/Utils.pm. */
/* Biber::Utils (Biber/Utils.pm) over PVs: see biber_utils.h.
 *
 * Perl patterns are passed verbatim to the pl_ regex functions. Where Biber interpolates a variable into the replacement
 * part of s///, the value is literal text in Perl, so it is escaped (repl_literal) before it becomes a pl_subst template. */
#include "biber_core.h"
#include "biber_uni.h"

#include <stdint.h>
#include <string.h>

/* ---- package state ---- */

/* $MAPUNIQVAL (a package variable: `no strict 'vars'` in maploopreplace) */
static PV *mapuniqval;
/* The count of $MAPUNIQ ids made in this run (see maploopreplace). */
static unsigned long long mapuniq_count;

void butil_init_globals(void) {
    mapuniqval = pv_undef();
    mapuniq_count = 0;
}

/* ---- helpers ---- */

static PV *hget(PV *h, PV *k) {
    return pv_getn(h, pv_s(k), pv_len(k));
}

static void hset(PV *h, PV *k, PV *v) {
    pv_setn(h, pv_s(k), pv_len(k), v);
}

static PV *hviv(PV *h, PV *k) {
    PV *v = hget(h, k);
    if (!pv_is_hash(v)) {
        v = pv_hash();
        hset(h, k, v);
    }
    return v;
}

static PV *empty(void) {
    return K("");
}

/* A value interpolated into the replacement part of s///: literal text, so the template's \ and $ are escaped. */
static PV *repl_literal(PV *s) {
    const char *p = pv_s(s);
    size_t n = pv_len(s);
    BStr b = {0};
    for (size_t i = 0; i < n; ++i) {
        if (p[i] == '\\' || p[i] == '$') {
            bstr_addc(&b, '\\');
        }
        bstr_addc(&b, p[i]);
    }
    PV *v = pv_strn(bstr_cstr(&b), b.length);
    bstr_free(&b);
    return v;
}

static bool ascii_ieq(const char *a, size_t an, const char *b) {
    size_t bn = strlen(b);
    if (an != bn) {
        return false;
    }
    for (size_t i = 0; i < an; ++i) {
        char x = a[i];
        char y = b[i];
        if (x >= 'A' && x <= 'Z') {
            x = (char)(x - 'A' + 'a');
        }
        if (x != y) {
            return false;
        }
    }
    return true;
}

/* Scalar::Util::looks_like_number: Perl's numbers, and also Inf, Infinity and NaN in any case with a sign and the
 * surrounding white space grok_number allows. */
static bool looks_like_number(PV *v) {
    if (pv_looks_like_number(v)) {
        return true;
    }
    if (!pv_is_str(v)) {
        return false;
    }
    const char *p = pv_s(v);
    size_t n = pv_len(v);
    size_t i = 0;
    while (i < n && (p[i] == ' ' || p[i] == '\t' || p[i] == '\n' || p[i] == '\r' || p[i] == '\f' || p[i] == '\v')) {
        i += 1;
    }
    if (i < n && (p[i] == '+' || p[i] == '-')) {
        i += 1;
    }
    size_t j = n;
    while (j > i && (p[j - 1] == ' ' || p[j - 1] == '\t' || p[j - 1] == '\n' || p[j - 1] == '\r' || p[j - 1] == '\f' ||
                     p[j - 1] == '\v')) {
        j -= 1;
    }
    return ascii_ieq(p + i, j - i, "inf") || ascii_ieq(p + i, j - i, "infinity") || ascii_ieq(p + i, j - i, "nan");
}

/* List::Util::first { fc($_) eq fc($x) } @$set, as a truth value (first returns the element, so a false element is
 * false). Elements that are not strings (datafield set members given by type) stringify to "HASH(0x...)" and never match a
 * field name. */
static bool first_fc_eq(PV *set, PV *x) {
    PV *fx = pl_fc(x);
    for (size_t i = 0; i < pv_count(set); ++i) {
        PV *e = pv_at(set, i);
        if (!pv_is_str(e)) {
            continue;
        }
        if (pl_eq(pl_fc(e), fx)) {
            return pv_true(e);
        }
    }
    return false;
}

/* ---- names ---- */

static PV *die_no_namestring(void) {
    pl_die("Utils.pm", "Can't locate object method \"get_namestring\" via package \"Biber::Entry::Name\"");
}

PV *butil_makenamesid(PV *names) {
    PV *list = pv_get(names, "namelist");
    if (pv_count(list) > 0) {
        die_no_namestring();
    }
    /* join ' ', () */
    return butil_normalise_string_underscore(empty());
}

PV *butil_makenameid(PV *name) {
    (void)name;
    return die_no_namestring();
}

PV *butil_latex_recode_output(PV *string) {
    return pl_latex_encode(string);
}

/* ---- stripping and normalising ---- */

PV *butil_strip_noinit(PV *string) {
    if (!pv_true(string)) {
        return empty(); /* Sanitise missing data */
    }
    PV *noinit = bcfg_getoption(K("noinit"));
    if (!pv_true(noinit)) {
        return string;
    }
    for (size_t i = 0; i < pv_count(noinit); ++i) {
        PV *re = pv_get(pv_at(noinit, i), "value");
        string = pl_subst_pv(string, re, empty(), "gxms", NULL);
    }
    /* remove latex macros (assuming they have only ASCII letters): {defined($2)?$2:q{}} is the template $2, an unset group
     * giving "" */
    string = pl_subst(string, "\\\\[A-Za-z]+\\s*(\\{([^\\}]*)?\\})?", "$2", "g", NULL);
    string = pl_subst(string, "^\\{\\}$", "", "", NULL); /* Special case if only braces are left */
    return string;
}

/* strip_nosort and strip_nonamestring: the option's regexes that apply to the field (by name or by datafield set). */
static PV *strip_by_option(PV *string, PV *fieldname, const char *option) {
    if (!pv_true(string)) {
        return empty(); /* Sanitise missing data */
    }
    PV *opts = bcfg_getoption(pv_str(option));
    if (!pv_true(opts)) {
        return string;
    }
    PV *restrings = NULL;
    PV *ffield = pl_fc(fieldname);
    for (size_t i = 0; i < pv_count(opts); ++i) {
        PV *opt = pv_at(opts, i);
        PV *name = pv_get(opt, "name");
        /* Specific fieldnames override sets */
        if (pl_eq(pl_fc(name), ffield)) {
            if (restrings == NULL) {
                restrings = pv_array();
            }
            pv_push(restrings, pv_get(opt, "value"));
        } else {
            PV *set = hget(bconst_DATAFIELD_SETS, pl_lc(name));
            if (pv_true(set)) {
                if (first_fc_eq(set, fieldname)) {
                    if (restrings == NULL) {
                        restrings = pv_array();
                    }
                    pv_push(restrings, pv_get(opt, "value"));
                }
            }
        }
    }
    if (restrings == NULL) {
        return string;
    }
    for (size_t i = 0; i < pv_count(restrings); ++i) {
        string = pl_subst_pv(string, pv_at(restrings, i), empty(), "gxms", NULL);
    }
    return string;
}

PV *butil_strip_nosort(PV *string, PV *fieldname) {
    return strip_by_option(string, fieldname, "nosort");
}

PV *butil_strip_nonamestring(PV *string, PV *fieldname) {
    return strip_by_option(string, fieldname, "nonamestring");
}

PV *butil_normalise_string_label(PV *str) {
    if (!pv_true(str)) {
        return empty();
    }
    PV *nolabels = bcfg_getoption(K("nolabel"));
    str = pl_subst(str, "\\\\[A-Za-z]+", "", "g", NULL);
    str = pl_subst(str, "([^\\\\])~", "$1 ", "g", NULL);
    for (size_t i = 0; i < pv_count(nolabels); ++i) {
        PV *re = pv_get(pv_at(nolabels, i), "value");
        str = pl_subst_pv(str, re, empty(), "gxms", NULL);
    }
    str = pl_subst(str, "(?:^\\s+|\\s+$)", "", "g", NULL);
    str = pl_subst(str, "\\s+", " ", "g", NULL);
    return str;
}

PV *butil_normalise_string_sort(PV *str, PV *fieldname) {
    if (!pv_true(str)) {
        return empty();
    }
    str = butil_strip_nosort(str, fieldname);
    str = pl_subst(str, "([^\\\\])~", "$1 ", "g", NULL);
    str = pl_subst(str, "\\\\[A-Za-z]+", "", "g", NULL);
    str = pl_subst(str, "[{}]+", "", "g", NULL);
    str = pl_subst(str, "^\\s+|\\s+$", "", "g", NULL);
    str = pl_subst(str, "\\s+", " ", "g", NULL);
    return str;
}

PV *butil_normalise_string_bblxml(PV *str) {
    if (!pv_true(str)) {
        return empty();
    }
    str = pl_subst(str, "\\\\[A-Za-z]+", "", "g", NULL);
    str = pl_subst(str, "\\{([^\\{\\}]+)\\}", "$1", "g", NULL);
    str = pl_subst(str, "~", " ", "g", NULL);
    return str;
}

PV *butil_normalise_string(PV *str) {
    if (!pv_true(str)) {
        return empty();
    }
    str = pl_subst(str, "([^\\\\])~", "$1 ", "g", NULL);
    return butil_normalise_string_common(str);
}

PV *butil_normalise_string_common(PV *str) {
    str = pl_subst(str, "\\\\[A-Za-z]+", "", "g", NULL);
    str = pl_subst(str, "[\\p{P}\\p{S}\\p{C}]+", "", "g", NULL);
    str = pl_subst(str, "^\\s+|\\s+$", "", "g", NULL);
    str = pl_subst(str, "\\s+", " ", "g", NULL);
    return str;
}

PV *butil_normalise_string_hash(PV *str) {
    if (!pv_true(str)) {
        return empty();
    }
    str = pl_subst(str, "\\\\(\\p{L}+)\\s*", "$1:", "g", NULL); /* remove tex macros */
    /* s/\\([^\p{L}])\s*\/ord($1).':'/ge: remove accent macros like \"a, keeping the character's code */
    const char *p = pv_s(str);
    size_t n = pv_len(str);
    BStr b = {0};
    size_t i = 0;
    while (i < n) {
        if (p[i] == '\\' && i + 1 < n) {
            size_t j = i + 1;
            uint32_t c = bu_decode(p, n, &j);
            if (!bu_is_letter(c)) {
                bstr_printf(&b, "%lu:", (unsigned long)c);
                size_t k = j;
                while (k < n) {
                    size_t next = k;
                    uint32_t s = bu_decode(p, n, &next);
                    if (!bu_is_space(s)) {
                        break;
                    }
                    k = next;
                }
                i = k;
                continue;
            }
        }
        bstr_addc(&b, p[i]);
        i += 1;
    }
    str = pv_strn(bstr_cstr(&b), b.length);
    bstr_free(&b);
    str = pl_subst(str, "[\\{\\}~\\.\\s]+", "", "g", NULL); /* Remove braces, ties, dots, spaces */
    return str;
}

PV *butil_normalise_string_underscore(PV *str) {
    if (!pv_true(str)) {
        return empty();
    }
    str = pl_subst(str, "([^\\\\])~", "$1 ", "g", NULL);
    str = butil_normalise_string(str);
    str = pl_subst(str, "\\s+", "_", "g", NULL);
    return str;
}

PV *butil_escape_label(PV *str) {
    if (!pv_true(str)) {
        return empty();
    }
    str = pl_subst(str, "([_\\^\\$\\#\\%\\&])", "\\\\$1", "g", NULL);
    str = pl_subst(str, "~", "{\\\\textasciitilde}", "g", NULL);
    str = pl_subst(str, ">", "{\\\\textgreater}", "g", NULL);
    str = pl_subst(str, "<", "{\\\\textless}", "g", NULL);
    return str;
}

PV *butil_unescape_label(PV *str) {
    if (!pv_true(str)) {
        return empty();
    }
    str = pl_subst(str, "\\\\([_\\^\\$\\~\\#\\%\\&])", "$1", "g", NULL);
    str = pl_subst(str, "\\{\\\\textasciitilde\\}", "~", "g", NULL);
    str = pl_subst(str, "\\{\\\\textgreater\\}", ">", "g", NULL);
    str = pl_subst(str, "\\{\\\\textless\\}", "<", "g", NULL);
    return str;
}

PV *butil_reduce_array(PV *a, PV *b) {
    PV *countb = pv_hash();
    for (size_t i = 0; i < pv_count(b); ++i) {
        PV *e = pv_at(b, i);
        hset(countb, e, pv_int(pv_iv(hget(countb, e)) + 1));
    }
    PV *result = pv_array();
    for (size_t i = 0; i < pv_count(a); ++i) {
        PV *e = pv_at(a, i);
        if (!pv_true(hget(countb, e))) {
            pv_push(result, e);
        }
    }
    return result;
}

/* Text::Balanced::extract_bracketed($str, '{}') in list context: whether its extracted text is all of $str. It skips the
 * prefix /\s* /, needs a '{', then steps over "\\." pairs, counts '{' and '}' and stops at the matching '}'. */
static bool balanced_whole(PV *str) {
    const char *p = pv_s(str);
    size_t n = pv_len(str);
    size_t i = 0;
    while (i < n) {
        size_t next = i;
        uint32_t c = bu_decode(p, n, &next);
        if (!bu_is_space(c)) {
            break;
        }
        i = next;
    }
    size_t ldelpos = i;
    if (i >= n || p[i] != '{') {
        return false;
    }
    i += 1;
    size_t depth = 1;
    while (i < n) {
        if (p[i] == '\\' && i + 1 < n) {
            /* m/\G\\./gcs: the backslash and the character after it */
            size_t next = i + 1;
            bu_decode(p, n, &next);
            i = next;
            continue;
        }
        if (p[i] == '{') {
            depth += 1;
            i += 1;
            continue;
        }
        if (p[i] == '}') {
            depth -= 1;
            i += 1;
            if (depth == 0) {
                break;
            }
            continue;
        }
        size_t next = i;
        bu_decode(p, n, &next);
        i = next;
    }
    if (depth > 0) {
        return false;
    }
    return ldelpos == 0 && i == n;
}

/* m/^\{(\X+)\}$/, by hand (the regex engine has no \X): a '{' first, then a '}' that ends the string or comes just before
 * a final "\n", with at least one character between. Every character sequence matches \X+, which gives back whole clusters
 * until "\}$" matches; a '}' always starts a cluster except after a Prepend character (Indic and Arabic signs), a case this
 * does not look at. *inner_length is the length of $1 in bytes. */
static bool braced_clusters(PV *str, size_t *inner_length) {
    const char *p = pv_s(str);
    size_t end = pv_len(str);
    if (end > 0 && p[end - 1] == '\n') {
        end -= 1;
    }
    if (end < 3 || p[0] != '{' || p[end - 1] != '}') {
        return false;
    }
    *inner_length = end - 2;
    return true;
}

PV *butil_remove_outer(PV *str) {
    PV *result = pv_array();
    if (!balanced_whole(str)) { /* Not balanced outer braces, ignore */
        pv_push(result, K("0"));
        pv_push(result, str);
        return result;
    }
    /* s/^\{(\X+)\}$/$1/ (balanced_whole leaves no final newline) */
    size_t inner = 0;
    if (!braced_clusters(str, &inner)) {
        pv_push(result, K("0"));
        pv_push(result, str);
        return result;
    }
    pv_push(result, K("1"));
    pv_push(result, pv_strn(pv_s(str) + 1, inner));
    return result;
}

PV *butil_has_outer(PV *str) {
    if (pl_match(str, "\\}\\s*\\{", "")) {
        return K("0");
    }
    size_t inner = 0;
    if (braced_clusters(str, &inner)) { /* m/^\{\X+\}$/ */
        return K("1");
    }
    return empty();
}

PV *butil_add_outer(PV *str) {
    return pl_concat3(K("{"), str, K("}"));
}

PV *butil_ucinit(PV *str) {
    str = pl_lc(str);
    /* s/\b(\p{Ll})/\u$1/g: a lowercase letter after a non-word character (or at the start) gets its titlecase */
    const char *p = pv_s(str);
    size_t n = pv_len(str);
    BStr b = {0};
    size_t i = 0;
    bool prev_word = false;
    while (i < n) {
        size_t next = i;
        uint32_t c = bu_decode(p, n, &next);
        if (!prev_word && bu_is_lower(c)) {
            PV *t = pl_ucfirst(pv_strn(p + i, next - i));
            bstr_add(&b, pv_s(t), pv_len(t));
        } else {
            bstr_add(&b, p + i, next - i);
        }
        prev_word = bu_is_word(c);
        i = next;
    }
    PV *v = pv_strn(bstr_cstr(&b), b.length);
    bstr_free(&b);
    return v;
}

/* ---- definedness and nullness ---- */

PV *butil_is_undef(PV *val) {
    if (pv_defined(val)) {
        return K("0");
    }
    return K("1");
}

PV *butil_is_def(PV *val) {
    if (pv_defined(val)) {
        return K("1");
    }
    return K("0");
}

PV *butil_is_undef_or_null(PV *val) {
    if (!pv_defined(val)) {
        return K("1");
    }
    if (pv_true(val)) {
        return K("0");
    }
    return K("1");
}

PV *butil_is_def_and_notnull(PV *arg) {
    if (pv_defined(arg) && pv_true(butil_is_notnull(arg))) {
        return K("1");
    }
    return K("0");
}

PV *butil_is_def_and_null(PV *arg) {
    if (pv_defined(arg) && pv_true(butil_is_null(arg))) {
        return K("1");
    }
    return K("0");
}

PV *butil_is_null(PV *arg) {
    if (pv_true(butil_is_notnull(arg))) {
        return K("0");
    }
    return K("1");
}

PV *butil_is_notnull(PV *arg) {
    if (!pv_defined(arg)) {
        return pv_undef();
    }
    if (pv_true(butil_is_notnull_scalar(arg))) {
        return K("1");
    }
    if (pv_true(butil_is_notnull_array(arg))) {
        return K("1");
    }
    if (pv_true(butil_is_notnull_hash(arg))) {
        return K("1");
    }
    if (pv_true(butil_is_notnull_object(arg))) {
        return K("1");
    }
    return K("0");
}

PV *butil_is_notnull_scalar(PV *arg) {
    /* `ref \$arg eq 'SCALAR'`: a plain value, not a reference */
    if (pv_ref(arg)[0] != '\0') {
        return pv_undef();
    }
    if (pv_len(arg) > 0) {
        return K("1");
    }
    return K("0");
}

PV *butil_is_notnull_array(PV *arg) {
    if (!pv_is_array(arg)) {
        return pv_undef();
    }
    if (pv_count(arg) > 0) {
        return K("1");
    }
    return K("0");
}

PV *butil_is_notnull_hash(PV *arg) {
    if (strcmp(pv_ref(arg), "HASH") != 0) {
        return pv_undef();
    }
    if (pv_keys_count(arg) > 0) {
        return K("1");
    }
    return K("0");
}

PV *butil_is_notnull_object(PV *arg) {
    const char *class_name = pv_ref(arg);
    if (strncmp(class_name, "Biber::", 7) != 0) {
        return pv_undef();
    }
    /* $arg->notnull: Biber::Entry::Names tests its name list; Biber::Entry::Name, Biber::Entry and Biber::Entries test
     * that the object has keys. No other Biber class has the method. */
    bool notnull = false;
    if (strcmp(class_name, "Biber::Entry::Names") == 0) {
        notnull = pv_count(pv_get(arg, "namelist")) > 0;
    } else if (strcmp(class_name, "Biber::Entry::Name") == 0 || strcmp(class_name, "Biber::Entry") == 0 ||
               strcmp(class_name, "Biber::Entries") == 0) {
        notnull = pv_keys_count(arg) > 0;
    } else {
        pl_die("Utils.pm", "Can't locate object method \"notnull\" via package \"%s\"", class_name);
    }
    if (notnull) {
        return K("1");
    }
    return K("0");
}

PV *butil_stringify_hash(PV *hashref) {
    BStr b = {0};
    for (size_t i = 0; i < pv_keys_count(hashref); ++i) {
        bstr_adds(&b, pv_key_at(hashref, i));
        bstr_adds(&b, " => ");
        PV *v = pv_value_at(hashref, i);
        bstr_add(&b, pv_s(v), pv_len(v));
        bstr_adds(&b, ", ");
    }
    /* Take off the trailing comma and space (chop twice; chop of an empty string removes nothing) */
    size_t n = b.length;
    if (n > 0) {
        n -= 1;
    }
    if (n > 0) {
        n -= 1;
    }
    PV *v = pv_strn(bstr_cstr(&b), n);
    bstr_free(&b);
    return v;
}

void butil_normalise_utf8(void) {
    PV *in = bcfg_getoption(K("input_encoding"));
    if (pv_defined(in) && pl_match(in, "\\Autf-?8\\z", "xmsi")) {
        bcfg_setoption(K("input_encoding"), K("UTF-8"));
    }
    PV *out = bcfg_getoption(K("output_encoding"));
    if (pv_defined(out) && pl_match(out, "\\Autf-?8\\z", "xmsi")) {
        bcfg_setoption(K("output_encoding"), K("UTF-8"));
    }
}

PV *butil_inits(PV *istring) {
    istring = pl_subst(istring, "[{}]", "", "", NULL); /* the first brace only, as Biber's s/// has no /g */
    PV *parts = pl_split("(?<!\\\\)~", "", istring, 0);
    PV *result = pv_array();
    for (size_t i = 0; i < pv_count(parts); ++i) {
        pv_push(result, pl_subst(pv_at(parts, i), "\\p{Pd}$", "", "", NULL));
    }
    return result;
}

PV *butil_join_name(PV *nstring) {
    nstring = pl_subst(nstring, "(?<!\\\\\\S)\\s+", "\\\\bibnamedelimb ", "gxms", NULL);
    nstring = pl_subst(nstring, "(?<!\\\\)~", "\\\\bibnamedelima ", "gxms", NULL);
    nstring = pl_subst(nstring, "(?<=\\.)\\\\bibnamedelim[ab]", "\\\\bibnamedelimi", "gxms", NULL);
    return nstring;
}

PV *butil_filter_entry_options(PV *secnum, PV *be) {
    PV *citekey = bent_get_field(be, K("citekey"));
    PV *roptions = pv_array();
    PV *opts = bcfg_getblxentryoptions(secnum, citekey);
    pv_sort(opts, pv_cmp_str, NULL);
    PV *entryopts = pv_vivify(bconst_CONFIG_BIBLATEX_OPTIONS, "ENTRY", NULL);
    for (size_t i = 0; i < pv_count(opts); ++i) {
        PV *opt = pv_at(opts, i);
        PV *val = bcfg_getblxoption(secnum, opt, NULL, citekey);
        PV *cfopt = pv_get(hviv(entryopts, opt), "OUTPUT"); /* the read autovivifies {ENTRY}{$opt} */
        val = butil_map_boolean(opt, val, K("tostring"));
        /* By this point, all entry meta-options have been expanded by expand_option_input */
        if (pv_true(cfopt)) { /* suppress only explicitly ignored output options */
            if (pv_true(val)) {
                pv_push(roptions, pl_concat3(opt, K("="), val));
            } else {
                pv_push(roptions, opt);
            }
        }
    }
    return roptions;
}

/* The flags of `qr/$val_match/` or `qr/$val_match/i` interpolated into m//xmsg or s///eegxms: an interpolated qr keeps
 * its own flags, so the outer x, m and s do not apply to the pattern; only g does. */
PV *butil_imatch(PV *value, PV *val_match, PV *negmatch, PV *ci) {
    PV *result = pv_array();
    if (!pv_true(val_match)) {
        pv_push(result, K("0")); /* `return 0`: the list (0) */
        return result;
    }
    const char *flags = "g";
    const char *flags1 = "";
    if (pv_true(ci)) {
        flags = "gi";
        flags1 = "i";
    }
    if (pv_true(negmatch)) {
        if (pl_match_pv(value, val_match, flags1)) {
            return result;
        }
        pv_push(result, K("1"));
        return result;
    }
    PV *captures = pl_match_captures_pv(value, val_match, flags);
    if (captures == NULL) {
        return result;
    }
    return captures;
}

PV *butil_ireplace(PV *value, PV *val_match, PV *val_replace, PV *ci) {
    if (!pv_true(val_match)) {
        return value;
    }
    const char *flags = "g";
    if (pv_true(ci)) {
        flags = "gi";
    }
    /* Biber wraps the replacement in double quotes and evaluates it twice (/ee): pl_subst_ee does exactly that with the
     * replacement as Biber's source has it. */
    return pl_subst_ee(value, val_match, val_replace, flags, NULL);
}

PV *butil_map_boolean(PV *bn, PV *bv, PV *dir) {
    /* Ignore non-booleans */
    if (!pv_exists(bconst_CONFIG_OPTTYPE_BIBLATEX, pv_s(bn))) {
        return bv;
    }
    if (!pv_eq(hget(bconst_CONFIG_OPTTYPE_BIBLATEX, bn), "boolean")) {
        return bv;
    }
    PV *b = pl_lc(bv);
    if (pv_eq(dir, "tonum")) {
        if (looks_like_number(b)) {
            return b;
        }
        if (pv_eq(b, "true")) {
            return K("1");
        }
        if (pv_eq(b, "false")) {
            return K("0");
        }
        return pv_undef();
    }
    if (pv_eq(dir, "tostring")) {
        if (!looks_like_number(b)) {
            return b;
        }
        /* %map = reverse %map: the keys are the strings "1" and "0" */
        if (pv_eq(b, "1")) {
            return K("true");
        }
        if (pv_eq(b, "0")) {
            return K("false");
        }
        return pv_undef();
    }
    return pv_undef();
}

void butil_process_entry_options(PV *citekey, PV *options, PV *secnum) {
    if (!pv_true(options)) {
        return; /* Just in case it's null */
    }
    /* $1 and $2 after a failed match are those of the last successful match in this sub (a successful s/// without groups
     * sets them to undef). Before any success Perl would show the caller's last match; here they are undef. */
    PV *last1 = pv_undef();
    PV *last2 = pv_undef();
    PV *entryopts = pv_vivify(bconst_CONFIG_BIBLATEX_OPTIONS, "ENTRY", NULL);
    for (size_t i = 0; i < pv_count(options); ++i) {
        size_t count = 0;
        PV *o = pl_subst(pv_at(options, i), "\\s+=\\s+", "=", "g", &count); /* get rid of spaces around any "=" */
        pv_set_at(options, i, o); /* foreach aliases the element */
        if (count > 0) {
            last1 = pv_undef();
            last2 = pv_undef();
        }
        PV *m = pl_match_captures(o, "^([^=]+)=?(.+)?$", "");
        if (m != NULL) {
            last1 = pv_at(m, 1);
            last2 = pv_at(m, 2);
        }
        PV *val = last2;
        if (!pv_defined(val)) {
            val = K("1"); /* bare options are just boolean numerals */
        }
        PV *input = pv_get(hviv(entryopts, pl_lc(last1)), "INPUT"); /* autovivifies {ENTRY}{lc($1)} */
        PV *oo = butil_expand_option_input(last1, val, input);
        for (size_t j = 0; j < pv_count(oo); ++j) {
            PV *pair = pv_at(oo, j);
            bcfg_setblxoption(secnum, pv_at(pair, 0), pv_at(pair, 1), K("ENTRY"), citekey);
        }
    }
}

/* m/^([^=]+)(=?)(.*)$/ in list context: the three captures, or three undefs */
static void split_option(PV *s, PV **o, PV **e, PV **v) {
    PV *m = pl_match_captures(s, "^([^=]+)(=?)(.*)$", "");
    if (m == NULL) {
        *o = pv_undef();
        *e = pv_undef();
        *v = pv_undef();
        return;
    }
    *o = pv_at(m, 1);
    *e = pv_at(m, 2);
    *v = pv_at(m, 3);
}

PV *butil_merge_entry_options(PV *opts, PV *overrideopts) {
    if (!pv_defined(overrideopts)) {
        return opts;
    }
    if (!pv_defined(opts)) {
        return overrideopts;
    }
    PV *merged = pv_array();
    PV *used_overrides = pv_array();
    for (size_t i = 0; i < pv_count(opts); ++i) {
        bool overridden = false;
        PV *o = NULL;
        PV *e = NULL;
        PV *v = NULL;
        split_option(pv_at(opts, i), &o, &e, &v);
        for (size_t j = 0; j < pv_count(overrideopts); ++j) {
            PV *oo = NULL;
            PV *eo = NULL;
            PV *vo = NULL;
            split_option(pv_at(overrideopts, j), &oo, &eo, &vo);
            if (pl_eq(o, oo)) {
                overridden = true;
                PV *oropt = pl_concat3(oo, eo, vo);
                pv_push(merged, oropt);
                pv_push(used_overrides, oropt);
                break;
            }
        }
        if (!overridden) {
            pv_push(merged, pl_concat3(o, e, v));
        }
    }
    /* Now push anything in the overrides array which had no conflicts (`first` returns the element: a false one counts as
     * not found) */
    for (size_t j = 0; j < pv_count(overrideopts); ++j) {
        PV *oov = pv_at(overrideopts, j);
        bool found = false;
        for (size_t k = 0; k < pv_count(used_overrides); ++k) {
            if (pl_eq(pv_at(used_overrides, k), oov)) {
                found = pv_true(pv_at(used_overrides, k));
                break;
            }
        }
        if (!found) {
            pv_push(merged, oov);
        }
    }
    return merged;
}

static PV *pair_of(PV *a, PV *b) {
    PV *p = pv_array();
    pv_push(p, a);
    pv_push(p, b);
    return p;
}

PV *butil_expand_option_input(PV *opt, PV *val, PV *cfopt) {
    PV *outopts = NULL;
    /* Coerce $val to integer so we know what to test with later */
    val = butil_map_boolean(opt, val, K("tonum"));
    if (!pv_defined(cfopt)) { /* no special input meta-option handling */
        outopts = pv_array();
        pv_push(outopts, pair_of(opt, val));
    } else if (pv_is_array(cfopt)) { /* Set all split options */
        for (size_t i = 0; i < pv_count(cfopt); ++i) {
            if (outopts == NULL) {
                outopts = pv_array();
            }
            pv_push(outopts, pair_of(pv_at(cfopt, i), val));
        }
    } else if (strcmp(pv_ref(cfopt), "HASH") == 0) {
        /* Perl: hash order; each pushes a different option */
        for (size_t i = 0; i < pv_keys_count(cfopt); ++i) {
            PV *k = pv_str(pv_key_at(cfopt, i));
            PV *subval = butil_map_boolean(k, pv_value_at(cfopt, i), K("tonum"));
            if (!pv_true(val)) {
                /* meta-opt $val is 0/false - invert any boolean sub-options and ignore others */
                if (pv_exists(bconst_CONFIG_OPTTYPE_BIBLATEX, pv_s(k)) &&
                    pv_eq(hget(bconst_CONFIG_OPTTYPE_BIBLATEX, k), "boolean")) {
                    if (outopts == NULL) {
                        outopts = pv_array();
                    }
                    if (pv_true(subval)) {
                        pv_push(outopts, pair_of(k, K("0")));
                    } else {
                        pv_push(outopts, pair_of(k, K("1")));
                    }
                }
            } else {
                if (outopts == NULL) {
                    outopts = pv_array();
                }
                pv_push(outopts, pair_of(k, subval));
            }
        }
    }
    if (outopts == NULL) {
        return pv_undef();
    }
    return outopts;
}

PV *butil_date_monthday(PV *md) {
    if (!pv_true(md)) {
        return pv_undef();
    }
    return pv_fmt("%.2lld", pv_iv(md));
}

PV *butil_biber_decode_utf8(PV *s) {
    /* decode_utf8 of a character string returns it unchanged */
    return pl_nfd(s);
}

void butil_out(BStr *fh, PV *string) {
    PV *nfc = pl_nfc(string); /* Unicode NFC boundary */
    bstr_add(fh, pv_s(nfc), pv_len(nfc));
}

PV *butil_process_comment(PV *comment) {
    /* Fix up structured Jabref comments by re-instating line breaks. Hack. */
    if (pl_match(comment, "jabref-meta:", "")) {
        comment = pl_subst(comment, "([:;])\\s(\\d)", "$1\\n$2", "xmsg", NULL);
        comment = pl_concat(comment, K("\n")); /* s/\z/\n/xms */
    }
    return comment;
}

PV *butil_locale2bcp47(PV *localestr) {
    if (!pv_true(localestr)) {
        return localestr;
    }
    PV *v = hget(bconst_LOCALE_MAP, localestr);
    if (pv_true(v)) {
        return v;
    }
    return localestr;
}

PV *butil_bcp472locale(PV *localestr) {
    if (!pv_true(localestr)) {
        return localestr;
    }
    PV *v = hget(bconst_LOCALE_MAP_R, localestr);
    if (pv_true(v)) {
        return v;
    }
    return localestr;
}

/* ---- Text::Roman 3.5 ---- */

/* isroman: uc; /^[@RSN]+$/x (the interpolated array is joined with spaces, and /x leaves a bracketed class alone, so a
 * space is allowed; $ allows one final newline); no /([IXCM])\1{3,}|([VLD])\2+/; none of IXI|XCX|CMC and the IVI/VIV
 * patterns. */
static bool isroman(PV *s) {
    PV *u = pl_uc(s);
    const char *p = pv_s(u);
    size_t n = pv_len(u);
    size_t body = n;
    if (body > 0 && p[body - 1] == '\n') {
        body -= 1;
    }
    if (body == 0) {
        return false;
    }
    for (size_t i = 0; i < body; ++i) {
        if (strchr("IVXLCDM ", p[i]) == NULL || p[i] == '\0') {
            return false;
        }
    }
    for (size_t i = 0; i < n; ++i) {
        char c = p[i];
        if (c == 'I' || c == 'X' || c == 'C' || c == 'M') {
            if (i + 3 < n && p[i + 1] == c && p[i + 2] == c && p[i + 3] == c) {
                return false;
            }
        }
        if (c == 'V' || c == 'L' || c == 'D') {
            if (i + 1 < n && p[i + 1] == c) {
                return false;
            }
        }
    }
    static const char *const bad[] = {"IXI", "XCX", "CMC", "IVI", "VIV", "VXV", "XVX", "XLX", "LXL", "LCL", "CLC",
                                      "CDC", "DCD", "DMD", "MDM"};
    for (size_t k = 0; k < sizeof bad / sizeof bad[0]; ++k) {
        if (strstr(p, bad[k]) != NULL) {
            return false;
        }
    }
    return true;
}

/* roman2int: undef unless isroman; then take the first of IV IX XL XC CD CM I V X L C D M that starts what is left, adding
 * its value, until nothing is left; undef when nothing matches (a space or newline). */
static PV *roman2int(PV *s) {
    if (!isroman(s)) {
        return pv_undef();
    }
    PV *u = pl_uc(s);
    const char *p = pv_s(u);
    size_t n = pv_len(u);
    static const char *const numerals[] = {"IV", "IX", "XL", "XC", "CD", "CM", "I", "V", "X", "L", "C", "D", "M"};
    static const long long values[] = {4, 9, 40, 90, 400, 900, 1, 5, 10, 50, 100, 500, 1000};
    long long ret = 0;
    long long previous = 0;
    size_t i = 0;
    while (i < n) { /* the rest is never "0" */
        for (size_t k = 0; k < 13; ++k) {
            size_t len = strlen(numerals[k]);
            if (n - i >= len && memcmp(p + i, numerals[k], len) == 0) {
                ret += values[k];
                i += len;
                break;
            }
        }
        if (ret <= previous) {
            return pv_undef();
        }
        previous = ret;
    }
    return pv_int(ret);
}

/* A number from rangelen's operands: an integer when it is one that fits, else a double. */
typedef struct {
    bool integer;
    long long i;
    double d;
} Num;

static Num num_of(PV *v) {
    Num r = {false, 0, pv_num(v)};
    const char *p = pv_s(v);
    size_t n = pv_len(v);
    if (n > 0 && n <= 18 && pl_is_ascii_digit_string(v)) {
        long long x = 0;
        for (size_t i = 0; i < n; ++i) {
            x = x * 10 + (p[i] - '0');
        }
        r.integer = true;
        r.i = x;
        r.d = (double)x;
    }
    return r;
}

PV *butil_rangelen(PV *rf) {
    Num rl = {true, 0, 0};
    for (size_t k = 0; k < pv_count(rf); ++k) {
        PV *f = pv_at(rf, k);
        PV *m = pv_at(f, 0);
        PV *n = pv_at(f, 1);
        const char *numerals = "^[\\p{Nd}\\p{Nl}iIvVxXlLcCdDmM]+$";
        /* m is something that's just numerals (decimal Unicode roman or ASCII roman) */
        if (!(pv_true(m) && pl_match(m, numerals, ""))) {
            return pv_int(-1);
        }
        m = pl_nfkd(m); /* This magically decomposes Unicode roman chars into ASCII compat */
        if (pv_true(n) && pl_match(n, numerals, "")) {
            n = pl_nfkd(n);
            if (isroman(m)) {
                m = roman2int(m);
            }
            if (isroman(n)) {
                n = roman2int(n);
            }
            if (!(looks_like_number(n) && looks_like_number(m))) {
                return pv_int(-1);
            }
            /* Deal with not so explicit ranges like 22-4 or 135-38 */
            if (pv_num(n) < pv_num(m)) {
                const char *mp = pv_s(m);
                size_t mn = pv_len(m);
                const char *np = pv_s(n);
                size_t nn = pv_len(n);
                /* reversed digit arrays (split // on characters: these are ASCII here) */
                size_t len = mn;
                if (nn > len) {
                    len = nn;
                }
                char *digits = xmalloc(len + 1);
                size_t count = nn;
                for (size_t i = 0; i < nn; ++i) {
                    digits[i] = np[nn - 1 - i];
                }
                for (size_t i = 0; i < mn; ++i) {
                    /* next if $n[$i]: a "0" digit is false and is replaced too */
                    if (i < count && digits[i] != '0') {
                        continue;
                    }
                    digits[i] = mp[mn - 1 - i];
                    if (i >= count) {
                        count = i + 1;
                    }
                }
                BStr b = {0};
                for (size_t i = count; i > 0; --i) {
                    bstr_addc(&b, digits[i - 1]);
                }
                free(digits);
                n = pv_strn(bstr_cstr(&b), b.length);
                bstr_free(&b);
            }
            Num nv = num_of(n);
            Num mv = num_of(m);
            if (rl.integer && nv.integer && mv.integer) {
                rl.i += (nv.i - mv.i) + 1;
                rl.d = (double)rl.i;
            } else {
                if (rl.integer) {
                    rl.d = (double)rl.i;
                }
                rl.integer = false;
                rl.d += (nv.d - mv.d) + 1;
            }
        } else if (pv_defined(n)) {
            /* open-ended range can't be calculated, just return -1 */
            return pv_int(-1);
        } else {
            /* n is undef, single item */
            if (rl.integer) {
                rl.i += 1;
            } else {
                rl.d += 1;
            }
        }
    }
    if (rl.integer) {
        return pv_int(rl.i);
    }
    return pl_num_str(rl.d);
}

PV *butil_match_indices(PV *regexes, PV *string) {
    PV *ret = pv_array();
    long long relen = 0;
    for (size_t r = 0; r < pv_count(regexes); ++r) {
        long long len = 0;
        PV *offsets = pl_match_offsets_pv(string, pv_at(regexes, r), "g");
        for (size_t i = 0; i < pv_count(offsets); ++i) {
            PV *o = pv_at(offsets, i);
            long long start = pv_iv(pv_at(o, 0));
            long long end = pv_iv(pv_at(o, 1));
            /* Biber takes the character offsets $-[0] and $+[0] as grapheme cluster offsets of Unicode::GCString */
            PV *gcs = pl_gc_substr(string, (long)start, (long)(end - start));
            PV *item = pv_array();
            pv_push(item, gcs);
            pv_push(item, pv_int(start - relen));
            pv_push(ret, item);
            len = (long long)pl_gc_length(gcs);
        }
        relen += len; /* only the last match's length counts, as in Biber */
    }
    if (pv_count(ret) == 0) {
        return pv_undef();
    }
    /* Return last index first so replacements can be done without recalculating indices */
    PV *reversed = pv_array();
    for (size_t i = pv_count(ret); i > 0; --i) {
        pv_push(reversed, pv_at(ret, i - 1));
    }
    return reversed;
}

/* The match of parse_range and parse_range_alt. When it fails Perl's $1..$3 are those of an earlier match of the caller;
 * here they are undef. */
static PV *range_captures(PV *rs) {
    PV *m = pl_match_captures(rs, "\\A\\s*(\\P{Pd}+)?\\s*(\\p{Pd})*\\s*(\\P{Pd}+)?\\s*\\z", "xms");
    if (m == NULL) {
        m = pv_array();
    }
    return m;
}

PV *butil_parse_range(PV *rs) {
    PV *m = range_captures(rs);
    PV *result = pv_array();
    if (pv_true(pv_at(m, 2))) {
        PV *start = pv_at(m, 1);
        if (!pv_defined(start)) {
            start = K("1");
        }
        pv_push(result, start);
        pv_push(result, pv_at(m, 3));
    } else {
        pv_push(result, K("1"));
        pv_push(result, pv_at(m, 1));
    }
    return result;
}

PV *butil_strip_annotation(PV *string) {
    PV *ann = pv_get(bconst_CONFIG_META_MARKERS, "annotation");
    PV *nam = pv_get(bconst_CONFIG_META_MARKERS, "namedannotation");
    /* s/$ann$nam?.*$//r: the ? applies to the last atom of $nam */
    PV *pattern = pl_concat3(ann, nam, K("?.*$"));
    return pl_subst_pv(string, pattern, empty(), "", NULL);
}

PV *butil_parse_range_alt(PV *rs) {
    PV *m = range_captures(rs);
    if (!pv_true(pv_at(m, 2))) {
        return pv_undef();
    }
    PV *result = pv_array();
    pv_push(result, pv_at(m, 1));
    pv_push(result, pv_at(m, 3));
    return result;
}

/* Data::Uniqid::suniqid reads the clock and the process id, so Biber's $MAPUNIQ differs on every run. NuTeX's warm and
 * cold builds must be equal, so the id here is the base-62 form of 10^16 plus a count of the ids made in the run: of the
 * shape suniqid gives, and the same on every run of the same sources. */
static PV *suniqid(void) {
    static const char symbols[] = "0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ";
    mapuniq_count += 1;
    unsigned long long v = 10000000000000000ULL + mapuniq_count;
    char digits[32];
    size_t n = 0;
    while (v > 0 && n < sizeof digits) {
        digits[n] = symbols[v % 62];
        n += 1;
        v /= 62;
    }
    BStr b = {0};
    for (size_t i = n; i > 0; --i) {
        bstr_addc(&b, digits[i - 1]);
    }
    PV *id = pv_strn(bstr_cstr(&b), b.length);
    bstr_free(&b);
    return id;
}

PV *butil_maploopreplace(PV *string, PV *maploop) {
    if (!pv_defined(string)) {
        return pv_undef();
    }
    if (!pv_true(maploop)) {
        return string;
    }
    string = pl_subst_pv(string, K("\\$MAPLOOP"), repl_literal(maploop), "g", NULL);
    string = pl_subst_pv(string, K("\\$MAPUNIQVAL"), repl_literal(mapuniqval), "g", NULL);
    if (pl_match(string, "\\$MAPUNIQ", "")) {
        PV *mapuniq = suniqid();
        string = pl_subst_pv(string, K("\\$MAPUNIQ"), repl_literal(mapuniq), "g", NULL);
        mapuniqval = mapuniq;
    }
    return string;
}

PV *butil_get_transliterator(PV *target, PV *from, PV *to) {
    (void)target;
    from = pl_lc(from);
    to = pl_lc(to);
    bool valid_from = pv_eq(from, "iast") || pv_eq(from, "russian");
    bool valid_to = pv_eq(to, "devanagari") || pv_eq(to, "ala-lc") || pv_eq(to, "bgn/pcgn-standard");
    if (!(valid_from && valid_to)) {
        biber_warn(pv_fmt("Invalid transliteration from/to pair (%s/%s)", pv_s(from), pv_s(to)), NULL);
    }
    if ((pv_eq(from, "iast") && pv_eq(to, "devanagari")) || (pv_eq(from, "russian") && pv_eq(to, "ala-lc")) ||
        (pv_eq(from, "russian") && pv_eq(to, "bgn/pcgn-standard"))) {
        /* Lingua::Translit's tables ('IAST Devanagari', 'ALA-LC RUS', 'BGN/PCGN RUS Standard') */
        pl_not_implemented("sorting transliteration (translit)");
    }
    return pv_undef();
}

PV *butil_call_transliterator(PV *target, PV *from, PV *to, PV *text) {
    PV *tr = butil_get_transliterator(target, from, to);
    if (pv_true(tr)) {
        pl_not_implemented("sorting transliteration (translit)");
    }
    return text;
}

PV *butil_gen_initials(PV *strings) {
    PV *out = pv_array();
    for (size_t i = 0; i < pv_count(strings); ++i) {
        PV *str = pv_at(strings, i);
        /* Hyphenated name parts, unless brace-wrapped or with a protected hyphen ({-}) */
        if (!pl_match(str, "^\\{.+\\}$", "") && pl_match(str, "[^{]\\p{Dash}[^}]", "")) {
            /* The parts of a split on dashes have no dash: the recursion is one level deep. */
            PV *parts = butil_gen_initials(pl_split("\\p{Dash}", "", str, 0));
            pv_push(out, pl_join("-", parts));
        } else {
            /* remove any leading braces and backslash from latex decoding or protection */
            str = pl_subst(str, "^\\{+", "", "", NULL);
            PV *chr = pl_gc_substr(str, 0, 1);
            /* Keep diacritics with their following characters */
            if (pl_match(chr, "^\\p{Dia}", "")) {
                pv_push(out, pl_gc_substr(str, 0, 2));
            } else {
                pv_push(out, chr);
            }
        }
    }
    return out;
}

PV *butil_join_name_parts(PV *parts) {
    size_t n = pv_count(parts);
    if (n == 1) { /* special case - 1 part */
        return pv_at(parts, 0);
    }
    if (n == 2) { /* special case - 2 parts */
        return pl_concat3(pv_at(parts, 0), K("~"), pv_at(parts, 1));
    }
    BStr b = {0};
    PV *first = pv_at(parts, 0);
    bstr_add(&b, pv_s(first), pv_len(first));
    if (pl_gc_length(first) < 3) {
        bstr_addc(&b, '~');
    } else {
        bstr_addc(&b, ' ');
    }
    /* join(' ', @parts[1 .. $#parts - 1]) (empty for no parts) */
    for (size_t i = 1; i + 1 < n; ++i) {
        if (i > 1) {
            bstr_addc(&b, ' ');
        }
        bstr_add(&b, pv_s(pv_at(parts, i)), pv_len(pv_at(parts, i)));
    }
    bstr_addc(&b, '~');
    if (n > 0) {
        PV *last = pv_at(parts, n - 1);
        bstr_add(&b, pv_s(last), pv_len(last));
    }
    PV *v = pv_strn(bstr_cstr(&b), b.length);
    bstr_free(&b);
    return v;
}

/* ---- split_xsv: Text::CSV_XS 1.53's Parse (CSV_XS.xs cx_Parse) for a string with Biber's settings: binary => 1,
 * allow_whitespace => 1, quote and escape '"', one separator byte; no eol, no IO, no loose quotes or escapes, no
 * blank_is_undef, empty_is_undef, skip_empty_rows, comments or verbatim. The branches those settings never reach are left
 * out. ---- */

#define CSV_EOF (-1)
#define CSV_FLAGS_QUO 0x0001
#define CSV_FLAGS_BIN 0x0002

typedef struct {
    const unsigned char *bptr;
    size_t size;
    size_t used;
    int sep;
    PV *fields;
    BStr sv;
    bool have_sv;
    int f;
    bool waiting;
} Csv;

static int csv_get(Csv *c) {
    if (c->used < c->size) {
        int ch = c->bptr[c->used];
        c->used += 1;
        return ch;
    }
    return CSV_EOF;
}

static bool csv_is_whitespace(const Csv *c, int ch) {
    return ch != c->sep && ch != '"' && (ch == ' ' || ch == '\t');
}

static bool csv_is_binary(int ch) {
    return (ch < 0x20 || ch >= 0x7f) && ch != '\t';
}

static void csv_put(Csv *c, int ch) {
    bstr_addc(&c->sv, (char)(unsigned char)ch);
}

static void csv_new_field(Csv *c) {
    if (!c->have_sv) {
        bstr_clear(&c->sv);
        c->have_sv = true;
        c->f = 0;
    }
}

/* AV_PUSH */
static void csv_push(Csv *c) {
    size_t n = c->sv.length;
    if (!(c->f & CSV_FLAGS_QUO)) { /* allow_whitespace: strip_trail_whitespace */
        while (n > 0 && (c->sv.data[n - 1] == ' ' || c->sv.data[n - 1] == '\t')) {
            n -= 1;
        }
    }
    pv_push(c->fields, pv_strn(bstr_cstr(&c->sv), n));
    c->have_sv = false;
    c->waiting = true;
}

/* A field pushed while waiting for one: "" */
static void csv_push_empty(Csv *c) {
    pv_push(c->fields, pv_str(""));
    c->have_sv = false;
}

static bool csv_parse(Csv *c) {
    int ch = 0;
    while ((ch = csv_get(c)) != CSV_EOF) {
        csv_new_field(c);
    restart:
        if (ch == c->sep) {
            if (c->waiting) {
                csv_push_empty(c);
            } else if (c->f & CSV_FLAGS_QUO) {
                csv_put(c, ch);
            } else {
                csv_push(c);
            }
        } else if (ch == '"') {
            if (c->waiting) {
                c->f |= CSV_FLAGS_QUO;
                c->waiting = false;
                continue;
            }
            if (c->f & CSV_FLAGS_QUO) {
                int c2 = csv_get(c);
                while (csv_is_whitespace(c, c2)) {
                    c2 = csv_get(c);
                }
                if (c2 == c->sep) {
                    csv_push(c);
                    continue;
                }
                if (c2 == '\n') {
                    csv_push(c);
                    return true;
                }
                /* the quote is the escape character */
                if (c2 == '0') {
                    csv_put(c, 0);
                    continue;
                }
                if (c2 == '"') {
                    csv_put(c, c2);
                    continue;
                }
                if (c2 == '\r') {
                    int c3 = csv_get(c);
                    if (c3 == '\n') {
                        csv_push(c);
                        return true;
                    }
                    return false; /* 2023 */
                }
                if (c2 == CSV_EOF) {
                    csv_push(c);
                    return true;
                }
                return false; /* 2023 */
            }
            return false; /* 2034: a quote inside an unquoted field */
        } else if (ch == '\n') {
        eolx:
            if (c->waiting) {
                csv_push_empty(c);
                return true;
            }
            if (c->f & CSV_FLAGS_QUO) {
                c->f |= CSV_FLAGS_BIN;
                csv_put(c, ch);
            } else {
                csv_push(c);
                return true;
            }
        } else if (ch == '\r') {
            if (c->waiting) {
                int c2 = csv_get(c);
                if (c2 == CSV_EOF) {
                    ch = CSV_EOF;
                    goto restart;
                }
                if (c2 == '\n') {
                    ch = c2;
                    goto eolx;
                }
                return false; /* 2031 */
            }
            if (c->f & CSV_FLAGS_QUO) {
                c->f |= CSV_FLAGS_BIN;
                csv_put(c, ch);
            } else {
                int c2 = csv_get(c);
                if (c2 == '\n') {
                    ch = c2;
                    goto eolx;
                }
                return false; /* 2032 */
            }
        } else {
            if (c->waiting) {
                if (csv_is_whitespace(c, ch)) {
                    do {
                        ch = csv_get(c);
                    } while (csv_is_whitespace(c, ch));
                    if (ch == CSV_EOF) {
                        break;
                    }
                    goto restart;
                }
                c->waiting = false;
                goto restart;
            }
            /* In XS an EOF reaching here (a lone \r at the end of a field) is put as the byte 0xFF, as here. */
            if (csv_is_binary(ch)) {
                c->f |= CSV_FLAGS_BIN;
            }
            csv_put(c, ch);
        }
    }
    if (c->waiting) {
        csv_new_field(c);
        csv_push_empty(c);
        return true;
    }
    if (c->f & CSV_FLAGS_QUO) {
        return false; /* 2027 */
    }
    if (c->have_sv) {
        csv_push(c);
    }
    return true;
}

PV *butil_split_xsv(PV *string, PV *sep) {
    PV *parser = bconst_CONFIG_CSV_PARSER;
    if (pv_true(sep)) {
        if (pv_len(sep) != 1 || pv_s(sep)[0] == '"' || pv_s(sep)[0] == '\r' || pv_s(sep)[0] == '\n' ||
            (unsigned char)pv_s(sep)[0] >= 0x80) {
            pl_not_implemented("split_xsv with a separator that is not one ASCII character");
        }
        pv_set(parser, "sep_char", sep);
    }
    PV *fields = pv_array();
    if (!pv_defined(string)) {
        pv_push(fields, pv_undef());
        return fields;
    }
    Csv c;
    memset(&c, 0, sizeof c);
    c.bptr = (const unsigned char *)pv_s(string);
    c.size = pv_len(string);
    c.sep = (unsigned char)pv_s(pv_get(parser, "sep_char"))[0];
    c.fields = fields;
    c.waiting = true;
    bool ok = csv_parse(&c);
    bstr_free(&c.sv);
    if (!ok) {
        /* fields() after a failed parse: (undef) */
        PV *failed = pv_array();
        pv_push(failed, pv_undef());
        return failed;
    }
    return fields;
}

PV *butil_tzformat(PV *tz) {
    PV *m = pl_match_captures(tz, "^([+-])(\\d{2}):?(\\d{2})?", "");
    if (m != NULL) {
        PV *s = pl_concat(pv_at(m, 1), pv_at(m, 2));
        if (pv_true(pv_at(m, 3))) {
            s = pl_concat3(s, K("\\bibtzminsep "), pv_at(m, 3));
        }
        return s;
    }
    if (pv_eq(tz, "UTC")) {
        return K("Z");
    }
    return tz;
}

PV *butil_appendstrict_check(PV *step, PV *orig, PV *val) {
    if (pv_true(pv_get(step, "map_appendstrict"))) {
        if (pv_true(orig)) {
            return pl_concat(orig, val);
        }
        return empty(); /* orig is empty, don't append */
    }
    return pl_concat(orig, val);
}

PV *butil_process_backendin(PV *bin) {
    if (!pv_true(bin)) {
        return pv_undef();
    }
    PV *opts = pl_split("\\s*,\\s*", "", bin, 0);
    bool any_eq = false;
    for (size_t i = 0; i < pv_count(opts); ++i) {
        if (memchr(pv_s(pv_at(opts, i)), '=', pv_len(pv_at(opts, i))) != NULL) {
            any_eq = true;
        }
    }
    if (!any_eq) {
        return opts;
    }
    PV *hopts = pv_hash();
    for (size_t i = 0; i < pv_count(opts); ++i) {
        PV *m = pl_match_captures(pv_at(opts, i), "\\s*([^=]+)=(.+)\\s*", "");
        PV *k = pv_undef();
        PV *v = pv_undef();
        if (m != NULL) {
            k = pv_at(m, 1);
            v = pv_at(m, 2);
        }
        hset(hopts, k, v);
    }
    return hopts;
}

PV *butil_xdatarefout(PV *xdataref, PV *implicitmarker) {
    PV *xdmi = bcfg_getoption(K("xdatamarker"));
    PV *xdmo = bcfg_getoption(K("output_xdatamarker"));
    PV *xnsi = bcfg_getoption(K("xnamesep"));
    PV *xnso = bcfg_getoption(K("output_xnamesep"));
    PV *xdsi = bcfg_getoption(K("xdatasep"));
    PV *xdso = bcfg_getoption(K("output_xdatasep"));
    if (pv_true(implicitmarker)) { /* Don't want output marker at all */
        xdataref = pl_subst_pv(xdataref, pl_concat3(K("^"), xdmi, xnsi), empty(), "x", NULL);
    } else {
        PV *pattern = pl_concat(pl_concat3(K("^"), xdmi, K("(?=")), pl_concat(xnsi, K(")")));
        xdataref = pl_subst_pv(xdataref, pattern, repl_literal(xdmo), "x", NULL); /* Should be only one */
        xdataref = pl_subst_pv(xdataref, xnsi, repl_literal(xnso), "xg", NULL);
    }
    xdataref = pl_subst_pv(xdataref, xdsi, repl_literal(xdso), "xg", NULL);
    return xdataref;
}

PV *butil_xdatarefcheck(PV *val, PV *implicitmarker) {
    if (!pv_true(val)) {
        return pv_undef();
    }
    PV *xdmi = bcfg_getoption(K("xdatamarker"));
    PV *xnsi = bcfg_getoption(K("xnamesep"));
    PV *pattern = pl_concat(pl_concat3(K("^\\s*"), xdmi, K("(?=")), pl_concat(xnsi, K(")")));
    if (pl_match_pv(val, pattern, "")) {
        return butil_xdatarefout(val, implicitmarker);
    }
    return pv_undef();
}

PV *butil__bool_norm(PV *b) {
    if (!pv_true(b)) {
        return K("0");
    }
    if (pl_match(b, "(?:true|1)", "i")) {
        return K("1");
    }
    return K("0");
}
