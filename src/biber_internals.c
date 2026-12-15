/* nutex-biber, a C port of Biber 2.21 for NuTeX: Artistic License 2.0 (LICENSE), with the notices in NOTICE.
 * Ported from Biber 2.21's lib/Biber/Internals.pm. */
/* Biber::Internals (Biber 2.21, lib/Biber/Internals.pm) over PVs: name hashes, labelalpha and sorting keys. A close port:
 * the subs keep Biber's names, order of operations and quirks (each quirk says so where it is reproduced). Line numbers
 * ("Internals.pm:NNN") are those of Biber 2.21's file. */
#include "biber_core.h"
#include "biber_uni.h"

#include <limits.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/* ---------------------------------------------------------------------------------------------------------------------
 * Small Perl idioms over PVs
 * ------------------------------------------------------------------------------------------------------------------- */

/* $h->{$k} with a PV key */
static PV *hget(PV *h, PV *k) {
    return pv_getn(h, pv_s(k), pv_len(k));
}

static void hset(PV *h, PV *k, PV *v) {
    pv_setn(h, pv_s(k), pv_len(k), v);
}

/* $h->{$k} used as a hash, autovivified as Perl does on a nested access. A slot that holds something else than a hash is
 * replaced (Perl would die under strict refs on a string; Biber's data never has one there). */
static PV *vivify_hash(PV *h, PV *k) {
    PV *v = hget(h, k);
    if (pv_is_hash(v)) {
        return v;
    }
    PV *made = pv_hash();
    hset(h, k, made);
    return made;
}

static PV *vivify_hash_c(PV *h, const char *k) {
    PV *v = pv_get(h, k);
    if (pv_is_hash(v)) {
        return v;
    }
    PV *made = pv_hash();
    pv_set(h, k, made);
    return made;
}

/* $h->{$k} used as an array, autovivified. */
static PV *vivify_array_c(PV *h, const char *k) {
    PV *v = pv_get(h, k);
    if (pv_is_array(v)) {
        return v;
    }
    PV *made = pv_array();
    pv_set(h, k, made);
    return made;
}

/* $a->[$i] used as an array, autovivified. */
static PV *vivify_array_at(PV *a, size_t i) {
    PV *v = pv_at(a, i);
    if (pv_is_array(v)) {
        return v;
    }
    PV *made = pv_array();
    pv_set_at(a, i, made);
    return made;
}

/* $a->[$i] with Perl's negative indices (from the end). */
static PV *aelem(PV *a, long long i) {
    long long count = (long long)pv_count(a);
    if (i < 0) {
        i += count;
        if (i < 0) {
            return pv_undef();
        }
    }
    return pv_at(a, (size_t)i);
}

/* The index Perl uses for an array subscript that is this PV (undef and non-numbers are 0, a fraction truncates). */
static long long index_of(PV *v) {
    return pv_iv(v);
}

/* `$a // $b` */
static PV *defined_or(PV *a, PV *b) {
    if (pv_defined(a)) {
        return a;
    }
    return b;
}

/* `$a || $b` */
static PV *true_or(PV *a, PV *b) {
    if (pv_true(a)) {
        return a;
    }
    return b;
}

/* A PV for a string that is Perl's undef when v is NULL (the callees' undef) */
static PV *nz(PV *v) {
    if (v == NULL) {
        return pv_undef();
    }
    return v;
}

/* A list that a sub returns in list context: an array as is; a scalar as a one-element list; undef or nothing as (). */
static PV *as_list(PV *v) {
    if (pv_is_array(v)) {
        return v;
    }
    PV *list = pv_array();
    if (pv_defined(v)) {
        pv_push(list, v);
    }
    return list;
}

/* The array behind an array reference, or an empty array (Perl's `$x->@*` of undef in rvalue context is empty). */
static PV *array_or_empty(PV *v) {
    if (pv_is_array(v)) {
        return v;
    }
    return pv_array();
}

/* A Perl number as Perl prints it: integers exactly, other values with %.15g. */
static PV *num_pv(double n) {
    if (n == floor(n) && fabs(n) < 1e15) {
        return pv_int((long long)n);
    }
    return pl_num_str(n);
}

/* md5_hex(encode_utf8(NFC(normalise_string_hash($hashkey)))) */
static PV *hash_of_key(PV *hashkey) {
    return pl_md5_hex(pl_nfc(butil_normalise_string_hash(hashkey)));
}

/* $dm->get_constant_value('nameparts') in list context */
static PV *dm_nameparts(PV *dm) {
    return as_list(bdm_get_constant_value(dm, K("nameparts")));
}

static PV *pair(PV *a, PV *b) {
    PV *r = pv_array();
    pv_push(r, nz(a));
    pv_push(r, nz(b));
    return r;
}

/* join('', $x->@*) where $x is an arrayref (an initials array); anything else is the empty list. Biber's
 * get_namepart_initial returns '' when a part has no initials, and `''->@*` would die under strict refs: Biber never
 * reaches that with its own data, so the port takes it as no initials. */
static PV *join_initials(PV *initials) {
    if (!pv_is_array(initials)) {
        return K("");
    }
    return pl_join("", initials);
}

/* `"use$x"` */
static PV *use_option(PV *x) {
    return pl_concat(K("use"), x);
}

/* ---------------------------------------------------------------------------------------------------------------------
 * Name hashes (Internals.pm:40-277)
 * ------------------------------------------------------------------------------------------------------------------- */

static PV *namehash_template(PV *secnum, PV *nhtname) {
    PV *templates = bcfg_getblxoption(secnum, K("namehashtemplate"), NULL, NULL);
    PV *nht = hget(templates, nhtname);
    if (!pv_true(nht)) {
        biber_error(pv_fmt("No namehash template called '%s'", pv_s(nhtname)), false);
    }
    return nht;
}

PV *bb__getnamehash(PV *self, PV *citekey, PV *names, PV *dlist, PV *bib) {
    PV *secnum = bb_get_current_section(self);
    PV *section = bsecs_get_section(bb_sections(self), secnum);
    PV *be = bsec_bibentry(section, citekey);
    PV *bee = bent_get_field(be, K("entrytype"));

    BStr hashkey = {0};
    double count = pv_num(bnames_count(names));
    PV *visible = NULL;
    if (pv_true(bib)) {
        visible = bdl_get_visible_bib(dlist, pv_get(names, "id"));
    } else {
        visible = bdl_get_visible_cite(dlist, pv_get(names, "id"));
    }
    PV *dm = bcfg_get_dm();
    PV *nps = dm_nameparts(dm);

    /* refcontext or per-entry namehashtemplate */
    PV *nhtname = defined_or(bcfg_getblxoption(secnum, K("namehashtemplatename"), NULL, citekey),
                             bdl_get_namehashtemplatename(dlist));

    /* Per-namelist namehashtemplate */
    if (pv_defined(pv_get(names, "namehashtemplatename"))) {
        nhtname = pv_get(names, "namehashtemplatename");
    }

    /* namehash obeys list truncations but not uniquename */
    PV *shown = array_or_empty(bnames_first_n_names(names, visible));
    for (size_t i = 0; i < pv_count(shown); ++i) {
        PV *n = pv_at(shown, i);
        /* use user-defined hashid for hash generation if present */
        PV *hid = bename_get_hashid(n, NULL);
        if (pv_true(hid)) {
            bstr_add(&hashkey, pv_s(hid), pv_len(hid));
            continue;
        }
        /* Per-name namehashtemplate */
        if (pv_defined(pv_get(n, "namehashtemplatename"))) {
            nhtname = pv_get(n, "namehashtemplatename");
        }
        PV *nht = namehash_template(secnum, nhtname);
        for (size_t k = 0; k < pv_count(nps); ++k) {
            PV *part = bename_get_hash_namepart(n, pv_at(nps, k), nht);
            bstr_add(&hashkey, pv_s(part), pv_len(part));
        }
    }

    PV *nho = bcfg_getblxoption(secnum, K("nohashothers"), bee, citekey);
    /* Per-namelist nohashothers */
    if (pv_defined(pv_get(names, "nohashothers"))) {
        nho = pv_get(names, "nohashothers");
    }
    /* name list was truncated */
    if (!pv_true(nho)) {
        if (pv_num(visible) < count || pv_true(bnames_get_morenames(names))) {
            bstr_addc(&hashkey, '+');
        }
    }
    PV *key = pv_strn(bstr_cstr(&hashkey), hashkey.length);
    bstr_free(&hashkey);
    return hash_of_key(key);
}

PV *bb__getfullhash(PV *self, PV *citekey, PV *names, PV *dlist) {
    BStr hashkey = {0};
    PV *secnum = bb_get_current_section(self);
    PV *dm = bcfg_get_dm();
    PV *nps = dm_nameparts(dm);

    /* refcontext or per-entry namehashtemplate */
    PV *nhtname = defined_or(bcfg_getblxoption(secnum, K("namehashtemplatename"), NULL, citekey),
                             bdl_get_namehashtemplatename(dlist));
    /* Per-namelist namehashtemplate */
    if (pv_defined(pv_get(names, "namehashtemplatename"))) {
        nhtname = pv_get(names, "namehashtemplatename");
    }

    PV *all = array_or_empty(bnames_names(names));
    for (size_t i = 0; i < pv_count(all); ++i) {
        PV *n = pv_at(all, i);
        PV *hid = bename_get_hashid(n, NULL);
        if (pv_true(hid)) {
            bstr_add(&hashkey, pv_s(hid), pv_len(hid));
            continue;
        }
        if (pv_defined(pv_get(n, "namehashtemplatename"))) {
            nhtname = pv_get(n, "namehashtemplatename");
        }
        PV *nht = namehash_template(secnum, nhtname);
        for (size_t k = 0; k < pv_count(nps); ++k) {
            PV *part = butil_strip_nonamestring(bename_get_hash_namepart(n, pv_at(nps, k), nht), pv_get(names, "type"));
            bstr_add(&hashkey, pv_s(part), pv_len(part));
        }
    }

    /* If we had an "and others" */
    if (pv_true(bnames_get_morenames(names))) {
        bstr_addc(&hashkey, '+');
    }
    PV *key = pv_strn(bstr_cstr(&hashkey), hashkey.length);
    bstr_free(&hashkey);
    return hash_of_key(key);
}

PV *bb__getfullhashraw(PV *self, PV *citekey, PV *names, PV *dlist) {
    (void)citekey;
    (void)dlist;
    BStr hashkey = {0};
    PV *secnum = bb_get_current_section(self);
    (void)secnum;
    PV *dm = bcfg_get_dm();
    PV *nps = dm_nameparts(dm);

    PV *all = array_or_empty(bnames_names(names));
    for (size_t i = 0; i < pv_count(all); ++i) {
        PV *n = pv_at(all, i);
        for (size_t k = 0; k < pv_count(nps); ++k) {
            PV *np = bename_get_namepart(n, pv_at(nps, k));
            if (pv_true(np)) {
                PV *part = butil_strip_nonamestring(np, pv_get(names, "type"));
                bstr_add(&hashkey, pv_s(part), pv_len(part));
            }
        }
    }
    if (pv_true(bnames_get_morenames(names))) {
        bstr_addc(&hashkey, '+');
    }
    PV *key = pv_strn(bstr_cstr(&hashkey), hashkey.length);
    bstr_free(&hashkey);
    return hash_of_key(key);
}

PV *bb__getnamehash_u(PV *self, PV *citekey, PV *names, PV *dlist) {
    PV *secnum = bb_get_current_section(self);
    PV *section = bsecs_get_section(bb_sections(self), secnum);
    PV *be = bsec_bibentry(section, citekey);
    PV *bee = bent_get_field(be, K("entrytype"));

    BStr hashkey = {0};
    double count = pv_num(bnames_count(names));
    PV *nlid = pv_get(names, "id");
    PV *visible = bdl_get_visible_cite(dlist, nlid);

    /* refcontext or per-entry uniquenametemplate */
    PV *untname = defined_or(bcfg_getblxoption(secnum, K("uniquenametemplatename"), NULL, citekey),
                             bdl_get_uniquenametemplatename(dlist));
    /* Per-namelist uniquenametemplate */
    if (pv_defined(pv_get(names, "uniquenametemplatename"))) {
        untname = pv_get(names, "uniquenametemplatename");
    }

    /* namehash obeys list truncations */
    PV *shown = array_or_empty(bnames_first_n_names(names, visible));
    for (size_t i = 0; i < pv_count(shown); ++i) {
        PV *n = pv_at(shown, i);
        PV *nid = pv_get(n, "id");
        /* Per-name uniquenametemplate */
        if (pv_defined(pv_get(n, "uniquenametemplatename"))) {
            untname = pv_get(n, "uniquenametemplatename");
        }
        /* Use nameuniqueness template to construct hash */
        PV *templates = bcfg_getblxoption(secnum, K("uniquenametemplate"), NULL, NULL);
        PV *template = array_or_empty(hget(templates, untname));
        for (size_t k = 0; k < pv_count(template); ++k) {
            PV *nps = pv_at(template, k);
            /* Same as omitting this */
            PV *disambiguation = pv_get(nps, "disambiguation");
            if (pv_defined(disambiguation) && pv_eq(disambiguation, "none")) {
                continue;
            }
            PV *npn = pv_get(nps, "namepart");
            PV *np = bename_get_namepart(n, npn);
            if (!pv_true(np)) {
                continue;
            }
            if (pv_true(pv_get(nps, "base"))) {
                bstr_add(&hashkey, pv_s(np), pv_len(np));
            } else {
                PV *un = bdl_get_uniquename(dlist, nlid, nid);
                if (pv_defined(un) && !pv_eq(pv_at(un, 0), "base")) {
                    PV *how = pv_at(un, 1);
                    if (pv_eq(how, "full") || pv_eq(how, "fullonly")) {
                        bstr_add(&hashkey, pv_s(np), pv_len(np));
                    } else if (pv_eq(how, "init")) {
                        /* Use initials for non-base parts if uniquename indicates this will disambiguate */
                        PV *initials = join_initials(bename_get_namepart_initial(n, npn));
                        bstr_add(&hashkey, pv_s(initials), pv_len(initials));
                    }
                }
            }
        }
    }

    PV *nho = bcfg_getblxoption(secnum, K("nohashothers"), bee, citekey);
    if (pv_defined(pv_get(names, "nohashothers"))) {
        nho = pv_get(names, "nohashothers");
    }
    if (!pv_true(nho)) {
        if (pv_num(visible) < count || pv_true(bnames_get_morenames(names))) {
            bstr_addc(&hashkey, '+');
        }
    }
    PV *key = pv_strn(bstr_cstr(&hashkey), hashkey.length);
    bstr_free(&hashkey);
    return hash_of_key(key);
}

PV *bb__genpnhash(PV *self, PV *citekey, PV *names, PV *n, PV *dlist) {
    BStr hashkey = {0};
    PV *secnum = bb_get_current_section(self);
    PV *dm = bcfg_get_dm();
    PV *nps = dm_nameparts(dm);

    /* use user-defined hashid for hash generation if present */
    PV *hid = bename_get_hashid(n, NULL);
    if (pv_true(hid)) {
        return hash_of_key(hid);
    }

    PV *nhtname = defined_or(bcfg_getblxoption(secnum, K("namehashtemplatename"), NULL, citekey),
                             bdl_get_namehashtemplatename(dlist));
    if (pv_defined(pv_get(names, "namehashtemplatename"))) {
        nhtname = pv_get(names, "namehashtemplatename");
    }
    if (pv_defined(pv_get(n, "namehashtemplatename"))) {
        nhtname = pv_get(n, "namehashtemplatename");
    }
    PV *nht = namehash_template(secnum, nhtname);
    for (size_t k = 0; k < pv_count(nps); ++k) {
        PV *part = bename_get_hash_namepart(n, pv_at(nps, k), nht);
        bstr_add(&hashkey, pv_s(part), pv_len(part));
    }
    PV *key = pv_strn(bstr_cstr(&hashkey), hashkey.length);
    bstr_free(&hashkey);
    return hash_of_key(key);
}

/* ---------------------------------------------------------------------------------------------------------------------
 * Label generation (Internals.pm:280-1095)
 * ------------------------------------------------------------------------------------------------------------------- */

typedef enum {
    LABEL_BASIC,
    LABEL_CITEKEY,
    LABEL_NAME,
    LABEL_LITERAL
} LabelHandler;

typedef struct {
    LabelHandler handler;
    PV *args;
} LabelDispatch;

static PV *args_of(PV *a, PV *b) {
    PV *args = pv_array();
    if (a != NULL) {
        pv_push(args, a);
    }
    if (b != NULL) {
        pv_push(args, b);
    }
    return args;
}

/* _dispatch_table_label: false when the field is neither an internal label field nor a field of the data model. */
static bool dispatch_table_label(PV *field, PV *dm, LabelDispatch *out) {
    /* %internal_dispatch_label */
    static const char *const nostrip_fields[] = {"label", "shorthand", "sortkey"};
    for (size_t i = 0; i < sizeof nostrip_fields / sizeof nostrip_fields[0]; ++i) {
        if (pv_eq(field, nostrip_fields[i])) {
            out->handler = LABEL_BASIC;
            out->args = args_of(pv_str(nostrip_fields[i]), K("nostrip"));
            return true;
        }
    }
    if (pv_eq(field, "citekey") || pv_eq(field, "entrykey")) {
        out->handler = LABEL_CITEKEY;
        out->args = pv_array();
        return true;
    }
    if (pv_eq(field, "labelname")) {
        out->handler = LABEL_NAME;
        out->args = args_of(K("labelname"), NULL);
        return true;
    }
    static const char *const basic_fields[] = {"labeltitle", "labelmonth", "labelday", "labelyear"};
    for (size_t i = 0; i < sizeof basic_fields / sizeof basic_fields[0]; ++i) {
        if (pv_eq(field, basic_fields[i])) {
            out->handler = LABEL_BASIC;
            out->args = args_of(pv_str(basic_fields[i]), NULL);
            return true;
        }
    }
    /* Label elements which aren't fields */
    if (!pv_true(bdm_is_field(dm, field))) {
        return false;
    }
    /* Fields which are part of the datamodel */
    PV *dmf = bdm_get_dm_for_field(dm, field);
    if (pv_eq(pv_get(dmf, "fieldtype"), "list") && pv_eq(pv_get(dmf, "datatype"), "name")) {
        out->handler = LABEL_NAME;
    } else {
        out->handler = LABEL_BASIC;
    }
    out->args = args_of(field, NULL);
    return true;
}

/* sort {$a->{order} <=> $b->{order}} */
static int compare_order(const PV *a, const PV *b, void *context) {
    (void)context;
    double x = pv_num(pv_get(a, "order"));
    double y = pv_num(pv_get(b, "order"));
    if (x < y) {
        return -1;
    }
    if (x > y) {
        return 1;
    }
    return 0;
}

PV *bb__genlabel(PV *self, PV *citekey, PV *dlist) {
    PV *secnum = bb_get_current_section(self);
    PV *section = bsecs_get_section(bb_sections(self), secnum);
    PV *be = bsec_bibentry(section, citekey);
    PV *labelalphatemplate = bcfg_getblxoption(secnum, K("labelalphatemplate"), bent_get_field(be, K("entrytype")), NULL);
    PV *label = pv_undef();
    PV *slabel = pv_undef();
    bconst_LABEL_FINAL = K("0"); /* reset final shortcut */

    PV *elements = pv_array_copy(array_or_empty(pv_get(labelalphatemplate, "labelelement")));
    pv_sort(elements, compare_order, NULL);
    for (size_t i = 0; i < pv_count(elements); ++i) {
        PV *labelpart = pv_at(elements, i);
        PV *ret = bb__labelpart(self, pv_get(labelpart, "labelpart"), citekey, secnum, section, be, dlist);
        /* `$label .= $ret->[0] || ''`: a part that is "0" adds nothing, as in Biber */
        label = pl_concat(label, true_or(pv_at(ret, 0), K("")));
        slabel = pl_concat(slabel, true_or(pv_at(ret, 1), K("")));
        if (pv_true(bconst_LABEL_FINAL)) {
            break;
        }
    }
    return pair(label, slabel);
}

PV *bb__labelpart(PV *self, PV *labelpart, PV *citekey, PV *secnum, PV *section, PV *be, PV *dlist) {
    PV *bee = bent_get_field(be, K("entrytype"));
    PV *dm = bcfg_get_dm();
    double maxan = pv_num(bcfg_getblxoption(secnum, K("maxalphanames"), bee, citekey));
    double minan = pv_num(bcfg_getblxoption(secnum, K("minalphanames"), bee, citekey));
    PV *lp = pv_undef();
    PV *slp = pv_undef();

    PV *parts = array_or_empty(labelpart);
    for (size_t p = 0; p < pv_count(parts); ++p) {
        PV *part = pv_at(parts, p);
        /* Implement defaults not set by biblatex itself */
        if (!pv_exists(part, "substring_fixed_threshold")) {
            pv_set(part, "substring_fixed_threshold", K("1"));
        }

        /* ifnames only uses this label template part if the list it is applied to is a certain length */
        PV *inc = pv_get(part, "ifnames");
        if (pv_true(inc)) {
            PV *f = pv_get(part, "content");
            /* resolve labelname */
            if (pv_eq(f, "labelname")) {
                f = true_or(bent_get_labelname_info(be), K(""));
            }
            PV *namefields = array_or_empty(bdm_get_fields_of_type(dm, K("list"), K("name"), NULL));
            bool is_name_field = false;
            for (size_t k = 0; k < pv_count(namefields); ++k) {
                if (pl_eq(f, pv_at(namefields, k))) {
                    is_name_field = true;
                    break;
                }
            }
            if (is_name_field) {
                PV *name = bent_get_field(be, f);
                if (!pv_true(name)) {
                    continue; /* just in case there is no labelname etc. */
                }
                double total_names = pv_num(bnames_count(name));
                double visible_names = 0;
                if (total_names > maxan) {
                    visible_names = minan;
                } else {
                    visible_names = total_names;
                }
                /* Deal with ifnames */
                if (pl_match(inc, "^\\d+$", "")) { /* just a number */
                    if (visible_names != pv_num(inc)) {
                        continue;
                    }
                } else { /* a range */
                    PV *incr = butil_parse_range_alt(inc);
                    PV *from = pv_at(incr, 0);
                    PV *to = pv_at(incr, 1);
                    if (!pv_defined(from)) { /* range -x */
                        if (!(visible_names <= pv_num(to))) {
                            continue;
                        }
                    } else if (!pv_defined(to)) { /* range x- */
                        if (!(visible_names >= pv_num(from))) {
                            continue;
                        }
                    } else { /* range x-y */
                        if (!(visible_names >= pv_num(from) && visible_names <= pv_num(to))) {
                            continue;
                        }
                    }
                }
            }
        }
        PV *ret = bb__dispatch_label(self, part, citekey, secnum, section, be, dlist);
        lp = pl_concat(lp, pv_at(ret, 0));
        slp = pl_concat(slp, pv_at(ret, 1));

        /* We use the first one to return something */
        if (pv_true(pv_at(ret, 0))) {
            if (pv_true(pv_get(part, "final"))) {
                bconst_LABEL_FINAL = K("1");
            }
            break;
        }
    }
    return pair(lp, slp);
}

PV *bb__dispatch_label(PV *self, PV *part, PV *citekey, PV *secnum, PV *section, PV *be, PV *dlist) {
    PV *dm = bcfg_get_dm();
    LabelDispatch d;
    if (!dispatch_table_label(pv_get(part, "content"), dm, &d)) {
        /* if the field is not found in the dispatch table, assume it's a literal string */
        d.handler = LABEL_LITERAL;
        d.args = args_of(pv_get(part, "content"), NULL);
    }
    switch (d.handler) {
    case LABEL_BASIC:
        return bb__label_basic(self, citekey, secnum, section, be, d.args, part, dlist);
    case LABEL_CITEKEY:
        return bb__label_citekey(self, citekey, secnum, section, be, d.args, part, dlist);
    case LABEL_NAME:
        return bb__label_name(self, citekey, secnum, section, be, d.args, part, dlist);
    case LABEL_LITERAL:
        return bb__label_literal(self, citekey, secnum, section, be, d.args, part);
    }
    pl_die("Internals.pm:432", "unknown label handler");
}

static PV *one_fieldstring(PV *s) {
    PV *strings = pv_array();
    pv_push(strings, pair(s, NULL));
    return strings;
}

PV *bb__label_citekey(PV *self, PV *citekey, PV *secnum, PV *section, PV *be, PV *args, PV *labelattrs, PV *dlist) {
    (void)secnum;
    (void)section;
    (void)be;
    PV *k = bb__process_label_attributes(self, citekey, dlist, one_fieldstring(citekey), labelattrs, pv_at(args, 0), NULL,
                                         NULL);
    return pair(k, butil_unescape_label(k));
}

PV *bb__label_basic(PV *self, PV *citekey, PV *secnum, PV *section, PV *be, PV *args, PV *labelattrs, PV *dlist) {
    (void)secnum;
    (void)section;
    PV *e = pv_at(args, 0);
    PV *f = NULL;
    if (pv_true(pv_at(args, 1)) && pv_eq(pv_at(args, 1), "nostrip")) {
        f = bent_get_field(be, e);
    } else {
        f = butil_normalise_string_label(bent_get_field(be, e));
    }
    if (pv_true(f)) {
        PV *b = bb__process_label_attributes(self, citekey, dlist, one_fieldstring(f), labelattrs, e, NULL, NULL);
        return pair(b, butil_unescape_label(b));
    }
    return pair(K(""), K(""));
}

PV *bb__label_literal(PV *self, PV *citekey, PV *secnum, PV *section, PV *be, PV *args, PV *labelattrs) {
    (void)self;
    (void)citekey;
    (void)secnum;
    (void)section;
    (void)be;
    (void)labelattrs;
    PV *string = pv_at(args, 0);
    return pair(butil_escape_label(butil_unescape_label(string)), butil_unescape_label(string));
}

/* Unicode::GCString->new($s)->substr($offset, $length)->as_string with numbers as Perl gives them */
static PV *gc_substr(PV *s, double offset, double length) {
    return pl_gc_substr(s, (long)offset, (long)length);
}

static double gc_length(PV *s) {
    return (double)pl_gc_length(s);
}

PV *bb__label_name(PV *self, PV *citekey, PV *secnum, PV *section, PV *be, PV *args, PV *labelattrs, PV *dlist) {
    (void)section;
    PV *bee = bent_get_field(be, K("entrytype"));
    PV *useprefix = bcfg_getblxoption(secnum, K("useprefix"), bee, citekey);
    PV *alphaothers = bcfg_getblxoption(NULL, K("alphaothers"), bee, NULL);
    PV *sortalphaothers = bcfg_getblxoption(NULL, K("sortalphaothers"), bee, NULL);

    /* Get the labelalphanametemplate name or this list context */
    PV *lantname = bdl_get_labelalphanametemplatename(dlist);
    /* Override with any entry-specific information */
    lantname = defined_or(bcfg_getblxoption(secnum, K("labelalphanametemplatename"), NULL, citekey), lantname);

    /* Shortcut - if there is no labelname, don't do anything */
    if (!pv_defined(bent_get_labelname_info(be))) {
        return pair(K(""), K(""));
    }

    PV *namename = pv_at(args, 0);
    PV *acc = K("");
    PV *sortacc = NULL;

    /* Careful to extract the information we need about the real name behind labelname as we need this to set the use*
     * options below. */
    PV *realname = NULL;
    if (pv_eq(namename, "labelname")) {
        realname = bent_get_labelname_info(be);
    } else {
        realname = namename;
    }
    PV *names = bent_get_field(be, realname);

    /* Account for labelname set to short* when testing use* options */
    PV *lnameopt = realname;
    PV *caps = pl_match_captures(realname, "\\Ashort(\\X+)\\z", "xms");
    if (caps != NULL) {
        lnameopt = pv_at(caps, 1);
    }

    if (!(pv_true(bcfg_getblxoption(secnum, use_option(lnameopt), bee, citekey)) && pv_true(names))) {
        return pair(K(""), K(""));
    }

    /* namelist scope labelalphanametemplate */
    if (pv_defined(pv_get(names, "labelalphanametemplatename"))) {
        lantname = pv_get(names, "labelalphanametemplatename");
    }
    /* namelist scope useprefix */
    if (pv_defined(pv_get(names, "useprefix"))) {
        useprefix = pv_get(names, "useprefix");
    }

    double numnames = pv_num(bnames_count(names));
    PV *visibility = bdl_get_visible_alpha(dlist, pv_get(names, "id"));

    /* Use name range override, if any */
    PV *nr_start = NULL;
    PV *nr_end = NULL;
    if (pv_exists(labelattrs, "names")) {
        PV *nr = butil_parse_range(pv_get(labelattrs, "names"));
        nr_start = pv_at(nr, 0);
        nr_end = pv_at(nr, 1);
        if (pv_defined(nr_end) && pv_eq(nr_end, "+")) { /* minalphanames cap marker */
            nr_end = visibility;
        } else if (!pv_defined(nr_end) || pv_num(nr_end) > numnames) { /* cap at numnames, of course */
            nr_end = num_pv(numnames);
        }
    } else {
        nr_start = K("1");
        nr_end = visibility; /* Else use bib visibility */
    }

    /* $parts->{pre}{strings}, $parts->{main}{strings}, $parts->{main}{partnames}: one element per name */
    PV *pre_strings = pv_array();
    PV *main_strings = pv_array();
    PV *main_partnames = pv_array();
    PV *opts = pv_hash();

    PV *all = array_or_empty(bnames_names(names));
    for (size_t i = 0; i < pv_count(all); ++i) {
        PV *name = pv_at(all, i);
        /* name scope labelalphanametemplate */
        if (pv_defined(pv_get(name, "labelalphanametemplatename"))) {
            lantname = pv_get(name, "labelalphanametemplatename");
        }
        /* name scope useprefix */
        if (pv_defined(pv_get(name, "useprefix"))) {
            useprefix = pv_get(name, "useprefix");
        }
        pv_set(opts, "useprefix", nz(useprefix));

        /* Now extract the template to use from the global hash of templates */
        PV *lnat = array_or_empty(hget(bcfg_getblxoption(NULL, K("labelalphanametemplate"), NULL, NULL), lantname));

        PV *preacc = pv_undef();
        PV *mainacc = pv_undef();
        PV *mpns = pv_undef();
        for (size_t k = 0; k < pv_count(lnat); ++k) {
            PV *lnp = pv_at(lnat, k);
            PV *npn = pv_get(lnp, "namepart");
            PV *np = bename_get_namepart(name, npn);
            if (!pv_true(np)) {
                continue;
            }
            if (pv_true(pv_get(lnp, "use"))) { /* only ever defined as 1 */
                if (!pv_true(hget(opts, use_option(npn)))) {
                    continue;
                }
            }
            PV *npo = pv_hash();
            pv_set(npo, "substring_width", pv_get(lnp, "substring_width"));
            pv_set(npo, "substring_side", pv_get(lnp, "substring_side"));
            pv_set(npo, "substring_compound", pv_get(lnp, "substring_compound"));
            PV *entry = pair(butil_normalise_string_label(np), npo);
            if (pv_true(pv_get(lnp, "pre"))) {
                if (!pv_is_array(preacc)) {
                    preacc = pv_array();
                }
                pv_push(preacc, entry);
            } else {
                if (!pv_is_array(mpns)) {
                    mpns = pv_array();
                }
                pv_push(mpns, npn);
                if (!pv_is_array(mainacc)) {
                    mainacc = pv_array();
                }
                pv_push(mainacc, entry);
            }
        }
        pv_push(pre_strings, preacc);
        pv_push(main_strings, mainacc);
        pv_push(main_partnames, mpns);
    }

    /* Loop over names in range. Perl's loop variable is a number: a range start that is not an integer is carried as one,
     * and indexes arrays truncated (a negative index counts from the end), as in Biber. */
    double end = pv_num(nr_end);
    for (double i = pv_num(nr_start) - 1; i < end; i += 1) {
        long long at = (long long)i;
        /* Deal with pre options */
        PV *pre = array_or_empty(aelem(pre_strings, at));
        for (size_t k = 0; k < pv_count(pre); ++k) {
            PV *fieldinfo = pv_at(pre, k);
            PV *np = pv_at(fieldinfo, 0);
            PV *npo = pv_at(fieldinfo, 1);
            double w = 1;
            if (pv_defined(pv_get(npo, "substring_width"))) {
                w = pv_num(pv_get(npo, "substring_width"));
            }
            if (pv_true(pv_get(npo, "substring_compound"))) {
                PV *tmpstring = pv_undef();
                /* Splitting on tilde too as libbtparse inserts these into compound prefices */
                PV *pieces = pl_split("[\\s\\p{Dash}~]+", "", np, 0);
                for (size_t q = 0; q < pv_count(pieces); ++q) {
                    tmpstring = pl_concat(tmpstring, gc_substr(pv_at(pieces, q), 0, w));
                }
                acc = pl_concat(acc, tmpstring);
            } else {
                acc = pl_concat(acc, gc_substr(np, 0, w));
            }
        }

        acc = pl_concat(acc, bb__process_label_attributes(self, citekey, dlist, aelem(main_strings, at), labelattrs,
                                                          realname, aelem(main_partnames, at), num_pv(i)));

        /* put in names sep, if any */
        PV *nsep = pv_get(labelattrs, "namessep");
        if (pv_true(nsep)) {
            if (!(i == end - 1)) {
                acc = pl_concat(acc, nsep);
            }
        }
    }

    sortacc = acc;

    /* Add alphaothers if name list is truncated unless noalphaothers is specified */
    if (!pv_true(pv_get(labelattrs, "noalphaothers"))) {
        if (numnames > end || pv_true(bnames_get_morenames(names))) {
            acc = pl_concat(acc, defined_or(alphaothers, K("")));             /* alphaothers can be undef */
            sortacc = pl_concat(sortacc, defined_or(sortalphaothers, K(""))); /* sortalphaothers can be undef */
        }
    }
    return pair(acc, butil_unescape_label(sortacc));
}

/* ---- _process_label_attributes ---- */

/* `${$lcache->{$fs}{data}}[$lcache->{globalindices}{$fs} || $lcache->{$fs}{index}]`, with Perl's autovivification of the
 * slots it reads (Internals.pm:665 and 731). */
static PV *labelcache_v_lookup(PV *lcache, PV *field_string) {
    PV *slot = vivify_hash(lcache, field_string);
    PV *data = vivify_array_c(slot, "data");
    PV *globalindices = vivify_hash_c(lcache, "globalindices");
    PV *index = true_or(hget(globalindices, field_string), pv_get(slot, "index"));
    return aelem(data, index_of(index));
}

/* List::Util::max over strings of numbers: the element with the greatest numeric value (the first of equal ones), undef for
 * an empty list. */
static PV *max_numeric(PV *list) {
    PV *best = pv_undef();
    for (size_t i = 0; i < pv_count(list); ++i) {
        PV *v = pv_at(list, i);
        if (!pv_defined(best) || pv_num(v) > pv_num(best)) {
            best = v;
        }
    }
    return best;
}

static PV *labelcache_v_build(PV *self, PV *citekey, PV *dlist, PV *labelattrs, PV *field, PV *nameparts, PV *section,
                              PV *citekeys) {
    (void)self;
    (void)citekey;
    /* This contains a mapping of strings to substrings of increasing lengths */
    PV *substr_cache = pv_hash();
    PV *lcache = pv_hash();

    /* Get the indices of each field (or namepart) we are dealing with */
    PV *indices = pv_hash();
    for (size_t k = 0; k < pv_count(citekeys); ++k) {
        PV *f = bent_get_field(bsec_bibentry(section, pv_at(citekeys, k)), field);
        if (!pv_true(f)) {
            continue;
        }
        if (pv_true(nameparts)) { /* name field */
            PV *nlid = pv_get(f, "id");
            PV *shown = array_or_empty(bnames_first_n_names(f, bdl_get_visible_alpha(dlist, nlid)));
            for (size_t q = 0; q < pv_count(shown); ++q) {
                PV *n = pv_at(shown, q);
                PV *joined = pv_array();
                for (size_t r = 0; r < pv_count(nameparts); ++r) {
                    pv_push(joined, bename_get_namepart(n, pv_at(nameparts, r)));
                }
                /* Do strip/nosort here as that's what we also do to the field contents we will use to look up in this
                 * hash later */
                hset(indices, butil_normalise_string_label(pl_join("", joined)), nz(pv_get(n, "index")));
            }
        } else {
            hset(indices, f, K("0"));
        }
    }

    /* Perl: hash order (`uniq keys %indices`). The cache built below does not depend on the order of the strings. */
    PV *strings = pv_keys(indices);
    /* Look to the index of the longest string or the explicit max width if set */
    double maxlen = 0;
    PV *max_width = pv_get(labelattrs, "substring_width_max");
    if (pv_true(max_width)) {
        maxlen = pv_num(max_width);
    } else {
        for (size_t k = 0; k < pv_count(strings); ++k) {
            double l = gc_length(pv_at(strings, k));
            if (k == 0 || l > maxlen) {
                maxlen = l;
            }
        }
    }
    for (double i = 1; i <= maxlen; i += 1) {
        /* The map runs over every string first (counting the substrings), then the loop reads the counts. */
        PV *maps = pv_array();
        for (size_t k = 0; k < pv_count(strings); ++k) {
            PV *s = gc_substr(pv_at(strings, k), 0, i);
            hset(substr_cache, s, pv_int(pv_iv(hget(substr_cache, s)) + 1));
            pv_push(maps, pair(pv_at(strings, k), s));
        }
        for (size_t k = 0; k < pv_count(maps); ++k) {
            PV *map = pv_at(maps, k);
            PV *whole = pv_at(map, 0);
            PV *sub = pv_at(map, 1);
            /* We construct a list of all substrings, up to the length of the longest string or substring_width_max.
             * Then we save the index of the list element which is the minimal disambiguation if it's not yet defined */
            PV *slot = vivify_hash(lcache, whole);
            pv_push(vivify_array_c(slot, "data"), sub);
            pv_set(slot, "nameindex", nz(hget(indices, whole)));
            if (!pv_exists(slot, "index") && (pv_iv(hget(substr_cache, sub)) == 1 || i == maxlen)) {
                /* -1 to make it into a clean array index */
                pv_set(slot, "index", num_pv(gc_length(sub) - 1));
            }
        }
    }

    /* We want to use a string width for all strings equal to the longest one needed to disambiguate this list. We do this
     * by saving an override for the minimal disambiguation length per index */
    if (pl_match(pv_get(labelattrs, "substring_width"), "f", "")) {
        /* Get the uniqueness indices of all of the strings and strip out those which don't occur at least
         * substring_fixed_threshold times */
        PV *is = pv_hash();
        for (size_t k = 0; k < pv_keys_count(lcache); ++k) {
            PV *v = pv_value_at(lcache, k);
            PV *per_index = vivify_hash(is, pv_get(v, "nameindex"));
            PV *index = pv_get(v, "index");
            hset(per_index, index, pv_int(pv_iv(hget(per_index, index)) + 1));
        }
        /* Now set a new global index for the name part index which is the maximum of those occurring above a certain
         * threshold */
        PV *lkeys = pv_keys(lcache);
        double threshold = pv_num(pv_get(labelattrs, "substring_fixed_threshold"));
        for (size_t k = 0; k < pv_count(lkeys); ++k) {
            PV *s = pv_at(lkeys, k);
            for (size_t q = 0; q < pv_keys_count(is); ++q) {
                PV *ind = pv_str(pv_key_at(is, q));
                if (!(pv_num(hget(indices, s)) == pv_num(ind))) {
                    continue;
                }
                PV *counts = pv_value_at(is, q);
                PV *candidates = pv_array();
                for (size_t r = 0; r < pv_keys_count(counts); ++r) {
                    if (pv_num(pv_value_at(counts, r)) >= threshold) {
                        pv_push(candidates, pv_str(pv_key_at(counts, r)));
                    }
                }
                hset(vivify_hash_c(lcache, "globalindices"), s, max_numeric(candidates));
            }
        }
    }
    return lcache;
}

/* The "l" scheme's strings: one array per cited key (Internals.pm:810-812). */
static PV *labelcache_l_strings(PV *dlist, PV *field, PV *nameparts, PV *section, PV *citekeys) {
    PV *strings = pv_array();
    for (size_t k = 0; k < pv_count(citekeys); ++k) {
        PV *f = bent_get_field(bsec_bibentry(section, pv_at(citekeys, k)), field);
        PV *row = pv_array();
        if (pv_true(f)) {
            if (pv_true(nameparts)) {
                PV *shown = array_or_empty(bnames_first_n_names(f, bdl_get_visible_alpha(dlist, pv_get(f, "id"))));
                for (size_t q = 0; q < pv_count(shown); ++q) {
                    PV *n = pv_at(shown, q);
                    PV *joined = pv_array();
                    for (size_t r = 0; r < pv_count(nameparts); ++r) {
                        pv_push(joined, bename_get_namepart(n, pv_at(nameparts, r)));
                    }
                    pv_push(row, pl_join("", joined));
                }
            } else {
                pv_push(row, f);
            }
        } else {
            pv_push(row, K(""));
        }
        pv_push(strings, row);
    }
    return strings;
}

/* A Unicode::GCString object that is changed in place by substr($offset, 0, $insert): its clusters, each a string. The
 * inserted text is segmented on its own, as sombok does, and the object is not segmented again afterwards. */
static PV *gcs_clusters(PV *s) {
    PV *clusters = pv_array();
    const char *bytes = pv_s(s);
    size_t n = pv_len(s);
    size_t count = bu_gcs_length(bytes, n);
    for (size_t i = 0; i < count; ++i) {
        size_t from = bu_gcs_offset(bytes, n, i);
        size_t to = bu_gcs_offset(bytes, n, i + 1);
        pv_push(clusters, pv_strn(bytes + from, to - from));
    }
    return clusters;
}

static void gcs_insert(PV *clusters, size_t at, PV *text) {
    PV *inserted = gcs_clusters(text);
    PV *result = pv_array();
    for (size_t i = 0; i < at && i < pv_count(clusters); ++i) {
        pv_push(result, pv_at(clusters, i));
    }
    for (size_t i = 0; i < pv_count(inserted); ++i) {
        pv_push(result, pv_at(inserted, i));
    }
    for (size_t i = at; i < pv_count(clusters); ++i) {
        pv_push(result, pv_at(clusters, i));
    }
    while (pv_count(clusters) > 0) {
        pv_pop(clusters);
    }
    for (size_t i = 0; i < pv_count(result); ++i) {
        pv_push(clusters, pv_at(result, i));
    }
}

/* The static substring width branch (Internals.pm:834-901). */
static PV *label_static_substring(PV *field_string, PV *namepartopts, PV *labelattrs, PV *nameparts) {
    double subs_offset = 0;
    PV *padchar = pv_get(labelattrs, "pad_char");
    PV *subs_side = true_or(pv_get(labelattrs, "substring_side"), K("left"));
    PV *subs_width_pv = true_or(pv_get(labelattrs, "substring_width"), K("1"));
    double subs_width = pv_num(subs_width_pv);

    /* Override subs width with namepart specific setting, if it exists */
    if (pv_true(nameparts)) {
        PV *w = pv_get(namepartopts, "substring_width");
        if (pv_true(w)) {
            subs_width = pv_num(w);
        }
        PV *s = pv_get(namepartopts, "substring_side");
        if (pv_true(s)) {
            subs_side = s;
        }
    }

    /* Set offset depending on subs side */
    if (pv_eq(subs_side, "right")) {
        subs_offset = 0 - subs_width;
    }

    /* Get map of regexps to not count against string width and record their place in the string */
    PV *nolabelwcs = bcfg_getoption(K("nolabelwidthcount"));
    PV *nolabelwcis = pv_undef();
    if (pv_true(nolabelwcs)) {
        PV *values = pv_array();
        for (size_t k = 0; k < pv_count(nolabelwcs); ++k) {
            pv_push(values, nz(pv_get(pv_at(nolabelwcs, k), "value")));
        }
        nolabelwcis = butil_match_indices(values, field_string);
        /* Then remove the nolabelwidthcount chars for now. Biber writes s/$re//gxms with $re = qr/$nlwcopt/: the qr's
         * own (empty) flags govern its pattern, so only /g applies. */
        for (size_t k = 0; k < pv_count(nolabelwcs); ++k) {
            PV *nlwcopt = pv_get(pv_at(nolabelwcs, k), "value");
            field_string = pl_subst_pv(field_string, nlwcopt, K(""), "g", NULL);
        }
    }

    /* If desired, do the substring on all parts of compound names (with internal spaces or hyphens) */
    if (pv_true(nameparts) && pv_true(pv_get(namepartopts, "substring_compound"))) {
        PV *tmpstring = pv_undef();
        PV *pieces = pl_split("[\\s\\p{Dash}]+", "", field_string, 0);
        for (size_t k = 0; k < pv_count(pieces); ++k) {
            tmpstring = pl_concat(tmpstring, gc_substr(pv_at(pieces, k), subs_offset, subs_width));
        }
        field_string = tmpstring;
    } else {
        field_string = gc_substr(field_string, subs_offset, subs_width);
    }

    /* Padding */
    if (pv_true(padchar)) {
        padchar = butil_unescape_label(padchar);
        PV *pad_side = true_or(pv_get(labelattrs, "pad_side"), K("right"));
        double paddiff = subs_width - gc_length(field_string);
        if (paddiff > 0) {
            if (pv_eq(pad_side, "right")) {
                field_string = pl_concat(field_string, pl_repeat(padchar, (size_t)paddiff));
            } else if (pv_eq(pad_side, "left")) {
                field_string = pl_concat(pl_repeat(padchar, (size_t)paddiff), field_string);
            }
        }
        field_string = butil_escape_label(field_string);
    }

    /* Now reinstate any nolabelwidthcount regexps */
    if (pv_true(nolabelwcis)) {
        PV *gc_string = gcs_clusters(field_string);
        for (size_t k = 0; k < pv_count(nolabelwcis); ++k) {
            PV *nolabelwci = pv_at(nolabelwcis, k);
            double at = pv_num(pv_at(nolabelwci, 1));
            /* Don't put back anything at positions which are no longer in the string */
            if (at + 1 <= (double)pv_count(gc_string)) {
                if (at < 0) {
                    /* A negative offset counts from the end in sombok's substr. */
                    at += (double)pv_count(gc_string);
                    if (at < 0) {
                        at = 0;
                    }
                }
                gcs_insert(gc_string, (size_t)at, pv_at(nolabelwci, 0));
            }
        }
        field_string = pl_join("", gc_string);
    }
    return field_string;
}

PV *bb__process_label_attributes(PV *self, PV *citekey, PV *dlist, PV *fieldstrings, PV *labelattrs, PV *field,
                                 PV *nameparts, PV *index) {
    PV *strings_in = array_or_empty(fieldstrings);
    if (!pv_true(labelattrs)) {
        PV *firsts = pv_array();
        for (size_t k = 0; k < pv_count(strings_in); ++k) {
            pv_push(firsts, pv_at(pv_at(strings_in, k), 0));
        }
        return pl_join("", firsts);
    }
    PV *rfield_string = pv_undef();
    PV *secnum = bb_get_current_section(self);
    PV *section = bsecs_get_section(bb_sections(self), secnum);
    PV *citekeys = as_list(bsec_get_citekeys(section));
    long long nindex = -1;
    for (size_t k = 0; k < pv_count(citekeys); ++k) {
        if (pl_eq(pv_at(citekeys, k), citekey)) {
            nindex = (long long)k;
            break;
        }
    }

    for (size_t k = 0; k < pv_count(strings_in); ++k) {
        PV *fieldinfo = pv_at(strings_in, k);
        PV *field_string = pv_at(fieldinfo, 0);
        PV *namepartopts = pv_at(fieldinfo, 1);
        PV *width = pv_get(labelattrs, "substring_width");

        if (pv_defined(width)) {
            if (pl_match(width, "v", "") && pv_true(field)) {
                /* dynamically disambiguated width (individual name disambiguation) */
                PV *lcache = bsec_get_labelcache_v(section, field);
                if (pv_true(lcache)) {
                    /* Use the global index override if set (substring_width =~ /f/) */
                    field_string = labelcache_v_lookup(lcache, field_string);
                } else {
                    lcache = labelcache_v_build(self, citekey, dlist, labelattrs, field, nameparts, section, citekeys);
                    field_string = labelcache_v_lookup(lcache, field_string);
                    bsec_set_labelcache_v(section, field, lcache);
                }
            } else if (pl_match(width, "l", "") && pv_true(field)) {
                /* dynamically disambiguated width (list disambiguation) */
                PV *lcache = bsec_get_labelcache_l(section, field);
                if (!pv_true(lcache)) {
                    PV *strings = labelcache_l_strings(dlist, field, nameparts, section, citekeys);
                    lcache = bb__label_listdisambiguation(strings);
                    bsec_set_labelcache_l(section, field, lcache);
                }
                /* $lcache->{data}[$nindex][$index] (autovivifying the row) */
                PV *data = vivify_array_c(lcache, "data");
                long long row_at = nindex;
                if (row_at < 0) {
                    row_at += (long long)pv_count(data);
                }
                PV *row = pv_undef();
                if (row_at >= 0) {
                    row = vivify_array_at(data, (size_t)row_at);
                }
                field_string = aelem(row, index_of(index));
            } else {
                field_string = label_static_substring(field_string, namepartopts, labelattrs, nameparts);
            }
        }
        /* without substring_width the string is used whole (Biber's static substring is inside the `defined` test) */
        rfield_string = pl_concat(rfield_string, field_string);
    }

    /* Case changes */
    if (pv_true(pv_get(labelattrs, "uppercase")) && pv_true(pv_get(labelattrs, "lowercase"))) {
        /* do nothing if both are set, for sanity */
    } else if (pv_true(pv_get(labelattrs, "uppercase"))) {
        rfield_string = pl_uc(rfield_string);
    } else if (pv_true(pv_get(labelattrs, "lowercase"))) {
        rfield_string = pl_lc(rfield_string);
    }
    return rfield_string;
}

/* Data::Compare::Compare of two arrays of strings */
static bool compare_rows(PV *a, PV *b) {
    if (pv_count(a) != pv_count(b)) {
        return false;
    }
    for (size_t i = 0; i < pv_count(a); ++i) {
        PV *x = pv_at(a, i);
        PV *y = pv_at(b, i);
        if (pv_defined(x) != pv_defined(y)) {
            return false;
        }
        if (!pl_eq(x, y)) {
            return false;
        }
    }
    return true;
}

static bool any_undefined(PV *array) {
    for (size_t i = 0; i < pv_count(array); ++i) {
        if (!pv_defined(pv_at(array, i))) {
            return true;
        }
    }
    return false;
}

PV *bb__label_listdisambiguation(PV *strings) {
    /* Cache map says which index are we substr'ing to for each name. Starting default is first char from each */
    PV *cache = pv_hash();
    PV *substr_map = pv_array();
    PV *lcache = pv_hash();
    PV *data = pv_array();
    /* Biber stops only when every row is disambiguated; on some inputs it never does (two rows whose deciding name is
     * already whole in the first row, such as [A, B] and [A, Bx]), and Biber loops for ever. A run that ends makes each
     * substring length grow at most to its string's length plus one, so more rounds than that is the endless loop. */
    double round_limit = 2;
    for (size_t i = 0; i < pv_count(strings); ++i) {
        PV *row = array_or_empty(pv_at(strings, i));
        PV *ones = pv_array();
        for (size_t j = 0; j < pv_count(row); ++j) {
            pv_push(ones, K("1"));
            round_limit += gc_length(pv_at(row, j)) + 2;
        }
        pv_push(substr_map, ones);
        pv_push(data, pv_undef());
        round_limit += 1;
    }
    pv_set(cache, "substr_map", substr_map);
    pv_set(lcache, "data", data);

    bb__do_substr(lcache, cache, strings);

    double rounds = 0;
    /* loop until the entire disambiguation cache is filled. */
    while (any_undefined(pv_get(lcache, "data"))) {
        rounds += 1;
        if (rounds > round_limit) {
            pl_die("Internals.pm:972", "labelalpha list disambiguation does not terminate (Biber 2.21 loops for ever on "
                                       "these names)");
        }
        bb__check_counts(lcache, cache);
        PV *ambiguity = array_or_empty(pv_get(cache, "ambiguity"));
        for (size_t a = 0; a < pv_count(ambiguity); ++a) {
            PV *ambiguous_indices = pv_at(ambiguity, a);
            PV *ambiguous_strings = pv_array();
            for (size_t k = 0; k < pv_count(ambiguous_indices); ++k) {
                pv_push(ambiguous_strings, aelem(strings, index_of(pv_at(ambiguous_indices, k))));
            }
            /* Special case: If all lists in an ambiguity set are identical, we can shortcut and take a 1-char substring
             * only */
            bool all_same = true;
            PV *first = pv_at(ambiguous_strings, 0);
            for (size_t k = 0; k < pv_count(ambiguous_strings); ++k) {
                if (!compare_rows(first, pv_at(ambiguous_strings, k))) {
                    all_same = false;
                    break;
                }
            }
            long long first_index = index_of(pv_at(ambiguous_indices, 0));
            if (all_same) {
                PV *firsts = pv_array();
                PV *row = array_or_empty(first);
                for (size_t k = 0; k < pv_count(row); ++k) {
                    pv_push(firsts, gc_substr(pv_at(row, k), 0, 1));
                }
                pv_set_at(pv_get(lcache, "data"), (size_t)first_index, firsts);
            } else {
                /* Get disambiguating list position information */
                bb__gen_first_disambiguating_name_map(cache, ambiguous_strings, ambiguous_indices);
                /* Then increment appropriate substr map */
                PV *name_map = pv_get(cache, "name_map");
                long long j = index_of(aelem(name_map, first_index));
                PV *map_row = vivify_array_at(pv_get(cache, "substr_map"), (size_t)first_index);
                long long slot = j;
                if (slot < 0) {
                    slot += (long long)pv_count(map_row);
                }
                if (slot >= 0) {
                    pv_set_at(map_row, (size_t)slot, pv_int(pv_iv(pv_at(map_row, (size_t)slot)) + 1));
                }
            }
            /* Rebuild the cache and loop */
            bb__do_substr(lcache, cache, strings);
        }
    }
    return lcache;
}

void bb__do_substr(PV *lcache, PV *cache, PV *strings) {
    pv_delete(cache, "keys");
    PV *data = pv_get(lcache, "data");
    PV *substr_map = pv_get(cache, "substr_map");
    for (size_t i = 0; i < pv_count(strings); ++i) {
        if (pv_defined(pv_at(data, i))) {
            continue; /* ignore names already disambiguated */
        }
        PV *row = array_or_empty(pv_at(strings, i));
        PV *map_row = pv_at(substr_map, i);
        PV *s = pv_array();
        for (size_t j = 0; j < pv_count(row); ++j) {
            pv_push(s, gc_substr(pv_at(row, j), 0, pv_num(pv_at(map_row, j))));
        }
        PV *js = pl_join("", s);
        PV *keys = vivify_hash_c(cache, "keys");
        PV *slot = vivify_hash(keys, js);
        pv_set(slot, "index", pv_int((long long)i)); /* index of the last seen $js key - useless for count >1 */
        pv_push(vivify_array_c(slot, "indices"), pv_int((long long)i));
        pv_set(slot, "count", pv_int(pv_iv(pv_get(slot, "count")) + 1));
        pv_set(slot, "strings", s);
    }
}

void bb__check_counts(PV *lcache, PV *cache) {
    pv_delete(cache, "ambiguity");
    /* Perl: hash order. The ambiguous sets are disjoint and each is worked on alone, so their order does not change the
     * result. */
    PV *keys = pv_get(cache, "keys");
    for (size_t k = 0; k < pv_keys_count(keys); ++k) {
        PV *slot = pv_value_at(keys, k);
        if (pv_num(pv_get(slot, "count")) > 1) {
            pv_push(vivify_array_c(cache, "ambiguity"), pv_get(slot, "indices"));
        } else {
            long long at = index_of(pv_get(slot, "index"));
            pv_set_at(pv_get(lcache, "data"), (size_t)at, pv_get(slot, "strings"));
        }
    }
}

void bb__gen_first_disambiguating_name_map(PV *cache, PV *array, PV *indices) {
    for (size_t i = 0; i < pv_count(array); ++i) {
        PV *mine = pv_at(array, i);
        /* Remove duplicates from the check array otherwise the duplicate makes generating the name disambiguation index
         * fail because there is a same name in every position */
        PV *check_array = pv_array();
        for (size_t k = 0; k < pv_count(array); ++k) {
            if (k == i) {
                continue;
            }
            if (!compare_rows(mine, pv_at(array, k))) {
                pv_push(check_array, pv_at(array, k));
            }
        }
        /* all ambiguous must be same length (otherwise they wouldn't be ambiguous) */
        size_t len = pv_count(pv_at(array, 0));
        for (size_t j = 0; j < len; ++j) {
            /* if no other name equal to this one in same place, this is the index of the name to use for
             * disambiguation */
            bool seen = false;
            for (size_t k = 0; k < pv_count(check_array); ++k) {
                if (pl_eq(pv_at(mine, j), pv_at(pv_at(check_array, k), j))) {
                    seen = true;
                    break;
                }
            }
            if (!seen) {
                PV *name_map = vivify_array_c(cache, "name_map");
                pv_set_at(name_map, (size_t)index_of(pv_at(indices, i)), pv_int((long long)j));
                break;
            }
        }
    }
}

/* ---------------------------------------------------------------------------------------------------------------------
 * Sorting (Internals.pm:1097-1790)
 * ------------------------------------------------------------------------------------------------------------------- */

typedef enum {
    SORT_EDITORT,
    SORT_CITEORDER,
    SORT_CITECOUNT,
    SORT_INTCITEORDER,
    SORT_LABELALPHA,
    SORT_LABELNAME,
    SORT_LABELTITLE,
    SORT_LABELDATE,
    SORT_PRESORT,
    SORT_SORTNAME,
    SORT_ENTRYTYPE,
    SORT_ENTRYKEY,
    SORT_NAME,
    SORT_VERBATIM,
    SORT_LITERAL,
    SORT_INTEGER,
    SORT_LIST,
    SORT_LIST_VERBATIM,
    SORT_STRING
} SortHandler;

typedef struct {
    SortHandler handler;
    PV *args;
} SortDispatch;

typedef struct {
    const char *field;
    SortHandler handler;
    const char *arg;
} InternalSort;

/* %internal_dispatch_sorting */
static const InternalSort internal_dispatch_sorting[] = {
    {"editoratype", SORT_EDITORT, "editoratype"},
    {"editorbtype", SORT_EDITORT, "editorbtype"},
    {"editorctype", SORT_EDITORT, "editorctype"},
    {"citeorder", SORT_CITEORDER, NULL},
    {"citecount", SORT_CITECOUNT, NULL},
    {"intciteorder", SORT_INTCITEORDER, NULL},
    {"labelalpha", SORT_LABELALPHA, NULL},
    {"labelname", SORT_LABELNAME, NULL},
    {"labeltitle", SORT_LABELTITLE, NULL},
    {"labelyear", SORT_LABELDATE, "year"},
    {"labelmonth", SORT_LABELDATE, "month"},
    {"labelday", SORT_LABELDATE, "day"},
    {"presort", SORT_PRESORT, NULL},
    {"sortname", SORT_SORTNAME, NULL},
    {"entrytype", SORT_ENTRYTYPE, NULL},
    {"entrykey", SORT_ENTRYKEY, NULL},
};

/* _dispatch_table_sorting: false when Biber's returns nothing true. */
static bool dispatch_table_sorting(PV *field, PV *dm, SortDispatch *out) {
    for (size_t i = 0; i < sizeof internal_dispatch_sorting / sizeof internal_dispatch_sorting[0]; ++i) {
        if (pv_eq(field, internal_dispatch_sorting[i].field)) {
            out->handler = internal_dispatch_sorting[i].handler;
            out->args = pv_array();
            if (internal_dispatch_sorting[i].arg != NULL) {
                pv_push(out->args, pv_str(internal_dispatch_sorting[i].arg));
            }
            return true;
        }
    }
    /* Sorting elements which aren't fields */
    if (!pv_true(bdm_is_field(dm, field))) {
        return false;
    }
    /* Fields which are part of the datamodel */
    PV *dmf = bdm_get_dm_for_field(dm, field);
    PV *fieldtype = pv_get(dmf, "fieldtype");
    PV *datatype = pv_get(dmf, "datatype");
    out->args = args_of(field, NULL);
    if (pv_eq(fieldtype, "list") && pv_eq(datatype, "name")) {
        out->handler = SORT_NAME;
        return true;
    }
    if (pv_eq(datatype, "verbatim") || pv_eq(datatype, "uri")) {
        out->handler = SORT_VERBATIM;
        return true;
    }
    if (pv_eq(fieldtype, "field") && pv_eq(datatype, "literal")) {
        out->handler = SORT_LITERAL;
        return true;
    }
    if (pv_eq(fieldtype, "field") && (pv_eq(datatype, "integer") || pv_eq(datatype, "datepart"))) {
        out->handler = SORT_INTEGER;
        return true;
    }
    if (pv_eq(fieldtype, "list") && (pv_eq(datatype, "literal") || pv_eq(datatype, "key"))) {
        out->handler = SORT_LIST;
        return true;
    }
    if (pv_eq(fieldtype, "list") && (pv_eq(datatype, "verbatim") || pv_eq(datatype, "uri"))) {
        out->handler = SORT_LIST_VERBATIM;
        return true;
    }
    if (pv_eq(fieldtype, "field") && pv_eq(datatype, "key")) {
        out->handler = SORT_LITERAL;
        return true;
    }
    return false;
}

PV *bb__dispatch_sorting(PV *self, PV *sortfield, PV *citekey, PV *secnum, PV *section, PV *be, PV *dlist,
                         PV *sortelementattributes) {
    PV *dm = bcfg_get_dm();
    PV *entrytype = bent_get_field(be, K("entrytype"));

    /* If this field is excluded from sorting for this entrytype, then skip it and return */
    PV *se = bcfg_getblxoption(NULL, K("sortexclusion"), entrytype, NULL);
    if (pv_true(se)) {
        if (pv_true(hget(se, sortfield))) {
            return K("");
        }
    }
    /* If this field is excluded from sorting for all entrytypes, then include it if it's explicitly included */
    se = bcfg_getblxoption(NULL, K("sortexclusion"), K("*"), NULL);
    if (pv_true(se)) {
        if (pv_true(hget(se, sortfield))) {
            PV *si = bcfg_getblxoption(NULL, K("sortinclusion"), entrytype, NULL);
            if (pv_true(si)) {
                if (!pv_true(hget(si, sortfield))) {
                    return K("");
                }
            } else {
                return K("");
            }
        }
    }

    SortDispatch d;
    if (pv_true(pv_get(sortelementattributes, "literal"))) {
        /* if the field is a literal string, use it */
        d.handler = SORT_STRING;
        d.args = args_of(sortfield, NULL);
    } else if (!dispatch_table_sorting(sortfield, dm, &d)) {
        /* Unknown field */
        biber_warn(pv_fmt("Field '%s' in sorting template is not a sortable field", pv_s(sortfield)), NULL);
        return pv_undef();
    }

    PV *a = sortelementattributes;
    switch (d.handler) {
    case SORT_EDITORT:
        return bb__sort_editort(self, citekey, secnum, section, be, dlist, a, d.args);
    case SORT_CITEORDER:
        return bb__sort_citeorder(self, citekey, secnum, section, be, dlist, a);
    case SORT_CITECOUNT:
        return bb__sort_citecount(self, citekey, secnum, section, be, dlist, a);
    case SORT_INTCITEORDER:
        return bb__sort_intciteorder(self, citekey, secnum, section, be, dlist, a);
    case SORT_LABELALPHA:
        return bb__sort_labelalpha(self, citekey, secnum, section, be, dlist, a, d.args);
    case SORT_LABELNAME:
        return bb__sort_labelname(self, citekey, secnum, section, be, dlist, a, d.args);
    case SORT_LABELTITLE:
        return bb__sort_labeltitle(self, citekey, secnum, section, be, dlist, a, d.args);
    case SORT_LABELDATE:
        return bb__sort_labeldate(self, citekey, secnum, section, be, dlist, a, d.args);
    case SORT_PRESORT:
        return bb__sort_presort(self, citekey, secnum, section, be, dlist, a);
    case SORT_SORTNAME:
        return bb__sort_sortname(self, citekey, secnum, section, be, dlist, a);
    case SORT_ENTRYTYPE:
        return bb__sort_entrytype(self, citekey, secnum, section, be, dlist, a);
    case SORT_ENTRYKEY:
        return bb__sort_entrykey(self, citekey, secnum, section, be, dlist, a);
    case SORT_NAME:
        return bb__sort_name(self, citekey, secnum, section, be, dlist, a, d.args);
    case SORT_VERBATIM:
        return bb__sort_verbatim(self, citekey, secnum, section, be, dlist, a, d.args);
    case SORT_LITERAL:
        return bb__sort_literal(self, citekey, secnum, section, be, dlist, a, d.args);
    case SORT_INTEGER:
        return bb__sort_integer(self, citekey, secnum, section, be, dlist, a, d.args);
    case SORT_LIST:
        return bb__sort_list(self, citekey, secnum, section, be, dlist, a, d.args);
    case SORT_LIST_VERBATIM:
        return bb__sort_list_verbatim(self, citekey, secnum, section, be, dlist, a, d.args);
    case SORT_STRING:
        return bb__sort_string(self, citekey, secnum, section, be, dlist, a, d.args);
    }
    pl_die("Internals.pm:1190", "unknown sort handler");
}

void bb__generatesortinfo(PV *self, PV *citekey, PV *dlist) {
    PV *sortingtemplate = bdl_get_sortingtemplate(dlist);
    PV *secnum = bb_get_current_section(self);
    PV *section = bsecs_get_section(bb_sections(self), secnum);
    PV *be = bsec_bibentry(section, citekey);
    PV *sortobj = pv_undef();
    bool szero = false;

    bconst_BIBER_SORT_NULL = K("0");
    bconst_BIBER_SORT_FINAL = K("");
    bconst_BIBER_SUPPRESS_FINAL = K("1");

    PV *spec = array_or_empty(pv_get(sortingtemplate, "spec"));
    for (size_t k = 0; k < pv_count(spec); ++k) {
        PV *sortset = pv_at(spec, k);
        PV *s = bb__sortset(self, sortset, citekey, secnum, section, be, dlist);

        /* Did we get a real zero? This messes up tests below unless we are careful */
        if (pv_eq(s, "BIBERZERO")) {
            szero = true;
            s = K("0");
        }

        /* We have already found a "final" item so if this item returns null, copy in the "final" item string as it's the
         * master key for this entry now (but suppress this when the final item is found so that entries without the final
         * item don't always sort before entries with the final item) */
        if (!pv_is_array(sortobj)) {
            sortobj = pv_array();
        }
        PV *f = bconst_BIBER_SORT_FINAL;
        if (pv_true(f)) {
            if (pv_true(bconst_BIBER_SUPPRESS_FINAL)) {
                pv_push(sortobj, K(""));
            } else {
                pv_push(sortobj, f);
            }
            bconst_BIBER_SUPPRESS_FINAL = K("0");
        } else {
            pv_push(sortobj, nz(s));
        }
    }

    /* Record the information needed for sorting later. sortstring isn't actually used to sort, it's used to generate
     * sortinit and for debugging purposes */
    PV *ss = pl_join(",", array_or_empty(sortobj));
    bdl_set_sortdata(dlist, citekey, pair(ss, sortobj));

    /* Generate sortinit. Skip if there is no sortstring, which is possible in tests */
    if (pv_true(ss) || szero) {
        /* This must ignore the presort characters, naturally */
        PV *pre = bcfg_getblxoption(secnum, K("presort"), bent_get_field(be, K("entrytype")), citekey);
        /* Strip off the prefix: `$ss =~ s/\A$pre$sorting_sep+//` interpolates the presort string as a pattern */
        PV *pattern = pl_concat3(K("\\A"), pre, K(",+"));
        ss = pl_subst_pv(ss, pattern, K(""), "", NULL);
        PV *init = pl_gc_substr(butil_normalise_string(ss), 0, 1);
        bdl_set_sortinitdata_for_key(dlist, citekey, init);
    }
}

PV *bb__sortset(PV *self, PV *sortset, PV *citekey, PV *secnum, PV *section, PV *be, PV *dlist) {
    for (size_t k = 1; k < pv_count(sortset); ++k) {
        PV *sortelement = pv_at(sortset, k);
        PV *sortelementname = pv_undef();
        PV *sortelementattributes = pv_undef();
        if (pv_keys_count(sortelement) > 0) {
            sortelementname = pv_str(pv_key_at(sortelement, 0));
            sortelementattributes = pv_value_at(sortelement, 0);
        }
        bconst_BIBER_SORT_NULL = K("0"); /* reset this per sortset */
        PV *out = bb__dispatch_sorting(self, sortelementname, citekey, secnum, section, be, dlist,
                                       sortelementattributes);
        if (pv_true(out)) { /* sort returns something for this key */
            if (pv_true(pv_get(pv_at(sortset, 0), "final"))) {
                /* If we encounter a "final" element, we return an empty sort string and save the string so it can be
                 * copied into all further fields as this is now the master sort key. */
                bconst_BIBER_SORT_FINAL = out;
                break;
            }
            return out;
        }
    }
    bconst_BIBER_SORT_NULL = K("1"); /* set null flag - need this to deal with some cases */
    return K("");
}

/* ---- sort dispatch routines ---- */

PV *bb__sort_citeorder(PV *self, PV *citekey, PV *secnum, PV *section, PV *be, PV *dlist, PV *sortelementattributes) {
    (void)self;
    (void)be;
    (void)dlist;
    (void)sortelementattributes;
    /* Allkeys and sorting=none means use bib order which is in orig_order_citekeys. However, someone might do
     * \cite{b}\cite{a}\nocite{*} in the same section which means we need to use the order attribute for those keys which
     * have one (the \cited keys) and then an orig_order_citekey index based index for the nocite ones. */
    PV *ko = bcfg_get_keyorder(secnum, citekey); /* only for \cited keys */
    if (pv_true(bsec_is_allkeys(section))) {
        PV *orig = as_list(bsec_get_orig_order_citekeys(section));
        long long first = -1;
        for (size_t k = 0; k < pv_count(orig); ++k) {
            if (pl_eq(pv_at(orig, k), citekey)) {
                first = (long long)k;
                break;
            }
        }
        PV *biborder = num_pv(pv_num(bcfg_get_keyorder_max(secnum)) + (double)first + 1);
        PV *allkeysorder = bcfg_get_keyorder(secnum, K("*"));
        if (pv_defined(ko) && pv_defined(allkeysorder) && pv_num(allkeysorder) < pv_num(ko)) {
            return biborder;
        }
        return true_or(ko, biborder);
    }
    /* otherwise, we need to take account of citations with simultaneous order like \cite{key1, key2} so this tied sorting
     * order can be further sorted with other fields. Note the fallback of '' - this is for auto-generated entries which
     * are not cited and so never have a keyorder entry */
    return true_or(ko, K(""));
}

PV *bb__sort_citecount(PV *self, PV *citekey, PV *secnum, PV *section, PV *be, PV *dlist, PV *sortelementattributes) {
    (void)self;
    (void)secnum;
    (void)be;
    (void)dlist;
    (void)sortelementattributes;
    return defined_or(bsec_get_citecount(section, citekey), K(""));
}

PV *bb__sort_integer(PV *self, PV *citekey, PV *secnum, PV *section, PV *be, PV *dlist, PV *sortelementattributes,
                     PV *args) {
    (void)self;
    (void)section;
    (void)dlist;
    PV *dmtype = pv_at(args, 0); /* get int field type */
    PV *field = bent_get_field(be, dmtype);
    if (!pv_true(field)) {
        return K("");
    }
    /* Make an attempt to map roman numerals to integers for sorting unless suppressed */
    if (pv_true(bb_text_roman_isroman(pl_nfkd(field))) &&
        !pv_true(bcfg_getblxoption(secnum, K("noroman"), bent_get_field(be, K("entrytype")), citekey))) {
        field = bb_text_roman_roman2int(pl_nfkd(field));
    }
    /* Use Unicode::UCD::num() to map Unicode numbers to integers if possible */
    field = defined_or(bconst_ucd_num(field), field);
    return bb__process_sort_attributes(field, sortelementattributes);
}

PV *bb__sort_editort(PV *self, PV *citekey, PV *secnum, PV *section, PV *be, PV *dlist, PV *sortelementattributes,
                     PV *args) {
    (void)self;
    (void)section;
    (void)dlist;
    PV *edtypeclass = pv_at(args, 0); /* get editor type/class field */
    if (pv_true(bcfg_getblxoption(secnum, K("useeditor"), bent_get_field(be, K("entrytype")), citekey)) &&
        pv_true(bent_get_field(be, edtypeclass))) {
        PV *string = bent_get_field(be, edtypeclass);
        return bb__translit(edtypeclass, be, bb__process_sort_attributes(string, sortelementattributes));
    }
    return K("");
}

PV *bb__sort_entrykey(PV *self, PV *citekey, PV *secnum, PV *section, PV *be, PV *dlist, PV *sortelementattributes) {
    (void)self;
    (void)secnum;
    (void)section;
    (void)be;
    (void)dlist;
    return bb__process_sort_attributes(citekey, sortelementattributes);
}

PV *bb__sort_entrytype(PV *self, PV *citekey, PV *secnum, PV *section, PV *be, PV *dlist, PV *sortelementattributes) {
    (void)self;
    (void)citekey;
    (void)secnum;
    (void)section;
    (void)dlist;
    return bb__process_sort_attributes(bent_get_field(be, K("entrytype")), sortelementattributes);
}

PV *bb__sort_intciteorder(PV *self, PV *citekey, PV *secnum, PV *section, PV *be, PV *dlist, PV *sortelementattributes) {
    (void)self;
    (void)section;
    (void)be;
    (void)dlist;
    (void)sortelementattributes;
    return bcfg_get_internal_keyorder(secnum, citekey);
}

PV *bb__sort_labelalpha(PV *self, PV *citekey, PV *secnum, PV *section, PV *be, PV *dlist, PV *sortelementattributes,
                        PV *args) {
    (void)self;
    (void)secnum;
    (void)section;
    (void)be;
    (void)args;
    PV *string = defined_or(bdl_get_entryfield(dlist, citekey, K("sortlabelalpha")), K(""));
    return bb__process_sort_attributes(string, sortelementattributes);
}

PV *bb__sort_labelname(PV *self, PV *citekey, PV *secnum, PV *section, PV *be, PV *dlist, PV *sortelementattributes,
                       PV *args) {
    (void)args;
    /* re-direct to the right sorting routine for the labelname */
    PV *lni = bent_get_labelname_info(be);
    if (pv_true(lni)) {
        /* Don't process attributes as they will be processed in the real sub */
        return bb__dispatch_sorting(self, lni, citekey, secnum, section, be, dlist, sortelementattributes);
    }
    return K("");
}

PV *bb__sort_labeltitle(PV *self, PV *citekey, PV *secnum, PV *section, PV *be, PV *dlist, PV *sortelementattributes,
                        PV *args) {
    (void)args;
    /* re-direct to the right sorting routine for the labeltitle */
    PV *lti = bent_get_labeltitle_info(be);
    if (pv_true(lti)) {
        return bb__dispatch_sorting(self, lti, citekey, secnum, section, be, dlist, sortelementattributes);
    }
    return K("");
}

PV *bb__sort_labeldate(PV *self, PV *citekey, PV *secnum, PV *section, PV *be, PV *dlist, PV *sortelementattributes,
                       PV *args) {
    PV *ldc = pv_at(args, 0); /* labeldate component */
    /* re-direct to the right sorting routine for the labeldate component (`no autovivification` here) */
    PV *ldi = bent_get_labeldate_info(be);
    if (pv_true(ldi)) {
        PV *ldf = hget(pv_get(ldi, "field"), ldc);
        if (pv_true(ldf)) {
            /* Don't process attributes as they will be processed in the real sub */
            return bb__dispatch_sorting(self, ldf, citekey, secnum, section, be, dlist, sortelementattributes);
        }
        /* With a labelyear fallback string Biber returns ''; without one its sub ends on the false test, which is false
         * too. */
        return K("");
    }
    return K("");
}

PV *bb__sort_list(PV *self, PV *citekey, PV *secnum, PV *section, PV *be, PV *dlist, PV *sortelementattributes,
                  PV *args) {
    (void)secnum;
    (void)section;
    (void)dlist;
    PV *list = pv_at(args, 0); /* get list field */
    if (pv_true(bent_get_field(be, list))) {
        PV *string = bb__liststring(self, citekey, list, NULL);
        return bb__translit(list, be, bb__process_sort_attributes(string, sortelementattributes));
    }
    return K("");
}

PV *bb__sort_list_verbatim(PV *self, PV *citekey, PV *secnum, PV *section, PV *be, PV *dlist, PV *sortelementattributes,
                           PV *args) {
    (void)secnum;
    (void)section;
    (void)dlist;
    PV *list = pv_at(args, 0);
    if (pv_true(bent_get_field(be, list))) {
        PV *string = bb__liststring(self, citekey, list, K("1"));
        return bb__process_sort_attributes(string, sortelementattributes);
    }
    return K("");
}

PV *bb__sort_literal(PV *self, PV *citekey, PV *secnum, PV *section, PV *be, PV *dlist, PV *sortelementattributes,
                     PV *args) {
    (void)self;
    (void)citekey;
    (void)secnum;
    (void)section;
    (void)dlist;
    PV *literal = pv_at(args, 0); /* get actual field */
    PV *field = bent_get_field(be, literal);
    if (pv_true(field)) {
        PV *string = butil_normalise_string_sort(field, literal);
        return bb__translit(literal, be, bb__process_sort_attributes(string, sortelementattributes));
    }
    return K("");
}

PV *bb__sort_verbatim(PV *self, PV *citekey, PV *secnum, PV *section, PV *be, PV *dlist, PV *sortelementattributes,
                      PV *args) {
    (void)self;
    (void)citekey;
    (void)secnum;
    (void)section;
    (void)dlist;
    PV *literal = pv_at(args, 0);
    PV *field = bent_get_field(be, literal);
    if (pv_true(field)) {
        /* Biber computes strip_nosort($field) and then sorts on the unstripped field: kept as it is */
        (void)butil_strip_nosort(field, literal);
        return bb__process_sort_attributes(field, sortelementattributes);
    }
    return K("");
}

PV *bb__sort_name(PV *self, PV *citekey, PV *secnum, PV *section, PV *be, PV *dlist, PV *sortelementattributes,
                  PV *args) {
    (void)section;
    PV *name = pv_at(args, 0); /* get name field name */
    /* If there is a biblatex option which controls the use of this name, check it */
    PV *useopt = use_option(name);
    if (pv_true(hget(bconst_CONFIG_OPTSCOPE_BIBLATEX, useopt)) &&
        !pv_true(bcfg_getblxoption(secnum, useopt, bent_get_field(be, K("entrytype")), citekey))) {
        return K("");
    }
    if (pv_true(bent_get_field(be, name))) {
        PV *string = bb__namestring(self, citekey, name, dlist);
        return bb__translit(name, be, bb__process_sort_attributes(string, sortelementattributes));
    }
    return K("");
}

PV *bb__sort_presort(PV *self, PV *citekey, PV *secnum, PV *section, PV *be, PV *dlist, PV *sortelementattributes) {
    (void)self;
    (void)section;
    (void)dlist;
    PV *string = bcfg_getblxoption(secnum, K("presort"), bent_get_field(be, K("entrytype")), citekey);
    return bb__process_sort_attributes(string, sortelementattributes);
}

PV *bb__sort_sortname(PV *self, PV *citekey, PV *secnum, PV *section, PV *be, PV *dlist, PV *sortelementattributes) {
    (void)section;
    PV *dm = bcfg_get_dm();
    /* sortname is ignored if no use<name> option is defined - see biblatex manual */
    if (pv_true(bent_get_field(be, K("sortname")))) {
        PV *namefields = array_or_empty(bdm_get_fields_of_type(dm, K("list"), K("name"), NULL));
        bool any = false;
        for (size_t k = 0; k < pv_count(namefields); ++k) {
            if (pv_true(bcfg_getblxoption(secnum, use_option(pv_at(namefields, k)), bent_get_field(be, K("entrytype")),
                                          citekey))) {
                any = true;
            }
        }
        if (any) {
            PV *string = bb__namestring(self, citekey, K("sortname"), dlist);
            return bb__translit(K("sortname"), be, bb__process_sort_attributes(string, sortelementattributes));
        }
    }
    return K("");
}

PV *bb__sort_string(PV *self, PV *citekey, PV *secnum, PV *section, PV *be, PV *dlist, PV *sortelementattributes,
                    PV *args) {
    (void)self;
    (void)citekey;
    (void)secnum;
    (void)section;
    (void)be;
    (void)dlist;
    PV *string = pv_at(args, 0); /* get literal string */
    return bb__process_sort_attributes(string, sortelementattributes);
}

/* ---- utility subs used elsewhere but relying on sorting code ---- */

PV *bb__process_sort_attributes(PV *field_string, PV *sortelementattributes) {
    if (pv_defined(field_string) && pv_eq(field_string, "0")) {
        return K("BIBERZERO"); /* preserve real zeros */
    }
    if (!pv_true(sortelementattributes)) {
        return nz(field_string);
    }
    if (!pv_true(field_string)) {
        return nz(field_string);
    }
    PV *a = sortelementattributes;
    /* process substring */
    if (pv_true(pv_get(a, "substring_width")) || pv_true(pv_get(a, "substring_side"))) {
        double subs_offset = 0;
        double subs_width = pv_num(true_or(pv_get(a, "substring_width"), K("4")));
        PV *subs_side = true_or(pv_get(a, "substring_side"), K("left"));
        if (pv_eq(subs_side, "right")) {
            subs_offset = 0 - subs_width;
        }
        field_string = gc_substr(field_string, subs_offset, subs_width);
    }
    /* Process padding */
    if (pv_true(pv_get(a, "pad_side")) || pv_true(pv_get(a, "pad_width")) || pv_true(pv_get(a, "pad_char"))) {
        double pad_width = pv_num(true_or(pv_get(a, "pad_width"), K("4")));
        PV *pad_side = true_or(pv_get(a, "pad_side"), K("left"));
        PV *pad_char = true_or(pv_get(a, "pad_char"), K("0"));
        double pad_length = pad_width - gc_length(field_string);
        if (pad_length > 0) {
            if (pv_eq(pad_side, "left")) {
                field_string = pl_concat(pl_repeat(pad_char, (size_t)pad_length), field_string);
            } else if (pv_eq(pad_side, "right")) {
                field_string = pl_concat(field_string, pl_repeat(pad_char, (size_t)pad_length));
            }
        }
    }
    return field_string;
}

/* NFD(sprintf("%-*s", $width, NFC($s))): Perl's sprintf pads to a width in characters */
static PV *pad_namepart(PV *s, double width) {
    PV *nfc = pl_nfc(s);
    double length = (double)pl_length(nfc);
    if (width < 0) {
        width = -width;
    }
    if (length < width) {
        nfc = pl_concat(nfc, pl_repeat(K(" "), (size_t)(width - length)));
    }
    return pl_nfd(nfc);
}

PV *bb__namestring(PV *self, PV *citekey, PV *field, PV *dlist) {
    PV *secnum = bb_get_current_section(self);
    PV *section = bsecs_get_section(bb_sections(self), secnum);
    PV *be = bsec_bibentry(section, citekey);
    PV *bee = bent_get_field(be, K("entrytype"));
    PV *names = bent_get_field(be, field);
    BStr str = {0};
    double count = pv_num(bnames_count(names));
    PV *useprefix = bcfg_getblxoption(secnum, K("useprefix"), bee, citekey);

    /* Get the sorting name key template for this list context */
    PV *snkname = bdl_get_sortingnamekeytemplatename(dlist);
    /* Override with any entry-specific sorting name key template option */
    snkname = defined_or(bcfg_getblxoption(secnum, K("sortingnamekeytemplatename"), NULL, citekey), snkname);
    /* Override with any namelist scope sorting name key template option */
    snkname = defined_or(pv_get(names, "sortingnamekeytemplatename"), snkname);

    /* Now set visibility of the correct type. By default this is the standard sorting visibility but can be citation
     * visibility as the biblatex "sortcites" option can require a different visibility for citations */
    PV *templates = bcfg_getblxoption(NULL, K("sortingnamekeytemplate"), NULL, NULL);
    PV *tmpsnk = hget(templates, snkname);
    PV *visible = bdl_get_visible_sort(dlist, pv_get(names, "id"));
    if (pv_defined(tmpsnk) && pv_eq(pv_get(tmpsnk, "visibility"), "cite")) {
        visible = bdl_get_visible_cite(dlist, pv_get(names, "id"));
    }

    /* Name list scope useprefix option */
    if (pv_defined(pv_get(names, "useprefix"))) {
        useprefix = pv_get(names, "useprefix");
    }

    PV *shown = array_or_empty(bnames_first_n_names(names, visible));
    for (size_t i = 0; i < pv_count(shown); ++i) {
        PV *n = pv_at(shown, i);
        /* Name scope useprefix option */
        if (pv_defined(pv_get(n, "useprefix"))) {
            useprefix = pv_get(n, "useprefix");
        }
        /* Override with any name scope sorting name key template option */
        snkname = defined_or(pv_get(n, "sortingnamekeytemplatename"), snkname);

        /* Now get the actual sorting name key template */
        PV *snk = hget(bcfg_getblxoption(NULL, K("sortingnamekeytemplate"), NULL, NULL), snkname);

        /* Get the sorting name key specification and use it to construct a sorting key for each name */
        PV *template = array_or_empty(pv_get(snk, "template"));
        for (size_t k = 0; k < pv_count(template); ++k) {
            PV *kp = array_or_empty(pv_at(template, k));
            BStr kps = {0};
            for (size_t q = 0; q < pv_count(kp); ++q) {
                PV *np = pv_at(kp, q);
                if (pv_eq(pv_get(np, "type"), "namepart")) {
                    PV *namepart = pv_get(np, "value");
                    PV *useopt = NULL;
                    PV *useoptval = pv_undef();
                    if (pv_exists(np, "use")) {
                        useopt = use_option(namepart);
                        /* Biber also asks getblxoption for an undef option name; the answer is not used then */
                        useoptval = bcfg_getblxoption(secnum, useopt, bee, citekey);
                    }
                    /* useprefix can be name list or name local */
                    if (useopt != NULL && pv_eq(useopt, "useprefix")) {
                        useoptval = butil_map_boolean(K("useprefix"), useprefix, K("tonum"));
                    }
                    PV *npstring = bename_get_namepart(n, namepart);
                    if (!pv_true(npstring)) {
                        continue;
                    }
                    /* No use attribute conditionals or the attribute is specified and matches the option */
                    if (!(useopt == NULL || !pv_true(useopt) || pv_num(useoptval) == pv_num(pv_get(np, "use")))) {
                        continue;
                    }
                    PV *nps = NULL;
                    if (pv_true(pv_get(np, "inits"))) {
                        /* Do we only want initials for sorting? The namepart is padded to the longest namepart in the
                         * ref section as this is the only way to make sorting work properly. */
                        PV *npistring = bename_get_namepart_initial(n, namepart);
                        nps = butil_normalise_string_sort(join_initials(npistring), field);
                        nps = pad_namepart(nps, pv_num(bsec_get_np_length(section, pl_concat(namepart, K("-i")))));
                    } else {
                        nps = butil_normalise_string_sort(npstring, field);
                        nps = pad_namepart(nps, pv_num(bsec_get_np_length(section, namepart)));
                    }
                    bstr_add(&kps, pv_s(nps), pv_len(nps));
                } else if (pv_eq(pv_get(np, "type"), "literal")) {
                    PV *value = pv_get(np, "value");
                    bstr_add(&kps, pv_s(value), pv_len(value));
                }
            }
            /* Now append the key part string if the string is not empty (Perl truth: "0" is not appended) */
            PV *kps_pv = pv_strn(bstr_cstr(&kps), kps.length);
            bstr_free(&kps);
            if (pv_true(kps_pv)) {
                bstr_add(&str, pv_s(kps_pv), pv_len(kps_pv));
            }
        }
    }

    PV *nso = bcfg_getblxoption(secnum, K("nosortothers"), bee, citekey);
    /* Per-namelist nosortothers */
    if (pv_defined(pv_get(names, "nosortothers"))) {
        nso = pv_get(names, "nosortothers");
    }
    if (!pv_true(nso)) {
        if (pv_num(visible) < count) { /* name list was truncated */
            bstr_add_cp(&str, 0x10FFFD); /* sort string for "et al" truncated name */
        }
    }
    PV *result = pv_strn(bstr_cstr(&str), str.length);
    bstr_free(&str);
    return result;
}

PV *bb__liststring(PV *self, PV *citekey, PV *field, PV *verbatim) {
    PV *secnum = bb_get_current_section(self);
    PV *section = bsecs_get_section(bb_sections(self), secnum);
    PV *be = bsec_bibentry(section, citekey);
    PV *bee = bent_get_field(be, K("entrytype"));
    PV *f = bent_get_field(be, field);
    if (!pv_defined(f)) {
        return K("");
    }
    PV *items = pv_array_copy(array_or_empty(f));
    bool truncated = false;

    /* perform truncation according to options minitems, maxitems */
    if ((double)pv_count(items) > pv_num(bcfg_getblxoption(secnum, K("maxitems"), bee, citekey))) {
        truncated = true;
        double minitems = pv_num(bcfg_getblxoption(secnum, K("minitems"), bee, citekey));
        /* splice(@items, 0, $minitems): a negative length leaves that many at the end */
        if (minitems < 0) {
            minitems += (double)pv_count(items);
        }
        PV *kept = pv_array();
        for (size_t k = 0; k < pv_count(items) && (double)k < minitems; ++k) {
            pv_push(kept, pv_at(items, k));
        }
        items = kept;
    }

    /* separate the items by a string to give some structure ('!', which sorts before all alphanumerics) */
    PV *parts = pv_array();
    for (size_t k = 0; k < pv_count(items); ++k) {
        if (pv_true(verbatim)) { /* no normalisation for verbatim/uri fields */
            pv_push(parts, butil_strip_nosort(pv_at(items, k), field));
        } else {
            pv_push(parts, butil_normalise_string_sort(pv_at(items, k), field));
        }
    }
    PV *str = pl_join("!", parts);
    str = pl_subst(str, "\\s+\\z", "", "xms", NULL);
    if (truncated) {
        BStr b = {0};
        bstr_add(&b, pv_s(str), pv_len(str));
        bstr_add_cp(&b, 0x10FFFD); /* sort string for truncated list */
        str = pv_strn(bstr_cstr(&b), b.length);
        bstr_free(&b);
    }
    return str;
}

PV *bb__translit(PV *target, PV *entry, PV *string) {
    PV *entrytype = bent_get_field(entry, K("entrytype"));
    PV *translits = bcfg_getblxoption(NULL, K("translit"), entrytype, NULL);
    if (!pv_true(translits)) {
        return string;
    }
    for (size_t k = 0; k < pv_count(translits); ++k) {
        PV *tr = pv_at(translits, k);
        /* Translit is specific to particular langids */
        if (pv_defined(pv_get(tr, "langids"))) {
            PV *langid = bent_get_field(entry, K("langid"));
            if (!pv_true(langid)) {
                continue;
            }
            PV *wanted = pl_split("\\s*,\\s*", "", pv_get(tr, "langids"), 0);
            bool found = false;
            PV *folded = pl_fc(langid);
            for (size_t q = 0; q < pv_count(wanted); ++q) {
                if (pl_eq(folded, pl_fc(pv_at(wanted, q)))) {
                    found = true;
                    break;
                }
            }
            if (!found) {
                continue;
            }
        }
        PV *trtarget = pv_get(tr, "target");
        bool applies = false;
        if (pv_eq(pl_lc(trtarget), "*") || pl_eq(trtarget, target)) {
            applies = true;
        } else {
            PV *set = array_or_empty(hget(bconst_DATAFIELD_SETS, trtarget));
            for (size_t q = 0; q < pv_count(set); ++q) {
                if (pl_eq(target, pv_at(set, q))) {
                    applies = true;
                    break;
                }
            }
        }
        if (applies) {
            return butil_call_transliterator(target, pv_get(tr, "from"), pv_get(tr, "to"), string);
        }
    }
    return string;
}

/* ---------------------------------------------------------------------------------------------------------------------
 * Text::Roman 3.5
 * ------------------------------------------------------------------------------------------------------------------- */

/* isroman on the uppercased string (Text/Roman.pm:28-40). `/^[@RSN]+$/x` interpolates the array with spaces between its
 * elements, and /x does not reach inside a bracketed class (only /xx would), so a space is accepted as a numeral; `$`
 * also matches before a final newline. */
static bool roman_check(const char *s, size_t n) {
    static const char *const triples[] = {"IXI", "XCX", "CMC", "IVI", "VIV", "VXV", "XVX", "XLX",
                                          "LXL", "LCL", "CLC", "CDC", "DCD", "DMD", "MDM"};
    size_t body = n;
    if (body > 0 && s[body - 1] == '\n') {
        body -= 1;
    }
    if (body == 0) {
        return false;
    }
    for (size_t i = 0; i < body; ++i) {
        if (strchr("IVXLCDM ", s[i]) == NULL || s[i] == 0) {
            return false;
        }
    }
    /* /([IXCM])\1{3,}|([VLD])\2+/x: four of I, X, C or M in a row, or two of V, L or D */
    for (size_t i = 0; i < n; ++i) {
        char c = s[i];
        if (strchr("IXCM", c) != NULL && c != 0 && i + 3 < n && s[i + 1] == c && s[i + 2] == c && s[i + 3] == c) {
            return false;
        }
        if (strchr("VLD", c) != NULL && c != 0 && i + 1 < n && s[i + 1] == c) {
            return false;
        }
    }
    for (size_t t = 0; t < sizeof triples / sizeof triples[0]; ++t) {
        for (size_t i = 0; i + 3 <= n; ++i) {
            if (memcmp(s + i, triples[t], 3) == 0) {
                return false;
            }
        }
    }
    return true;
}

PV *bb_text_roman_isroman(PV *s) {
    PV *upper = pl_uc(nz(s));
    if (roman_check(pv_s(upper), pv_len(upper))) {
        return K("1");
    }
    return K("");
}

PV *bb_text_roman_roman2int(PV *s) {
    PV *upper = pl_uc(nz(s));
    const char *r = pv_s(upper);
    size_t n = pv_len(upper);
    if (!roman_check(r, n)) {
        return pv_undef();
    }
    /* `$r =~ s/^$_//x and ($ret += $R2A{$_}, last) for @RCN, @RSN`: the two-letter numerals first */
    static const char *const numerals[] = {"IV", "IX", "XL", "XC", "CD", "CM", "I", "V", "X", "L", "C", "D", "M"};
    static const long long values[] = {4, 9, 40, 90, 400, 900, 1, 5, 10, 50, 100, 500, 1000};
    long long ret = 0;
    long long previous = 0;
    size_t at = 0;
    while (at < n) {
        for (size_t k = 0; k < sizeof numerals / sizeof numerals[0]; ++k) {
            size_t l = strlen(numerals[k]);
            if (at + l <= n && memcmp(r + at, numerals[k], l) == 0) {
                at += l;
                ret += values[k];
                break;
            }
        }
        /* nothing matched (a space or the final newline): Biber's roman2int returns undef */
        if (ret <= previous) {
            return pv_undef();
        }
        previous = ret;
    }
    return pv_int(ret);
}
