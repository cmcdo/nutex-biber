/* nutex-biber, a C port of Biber 2.21 for NuTeX: Artistic License 2.0 (LICENSE), with the notices in NOTICE.
 * Ported from Biber 2.21's lib/Biber.pm. */
/* Biber.pm of Biber 2.21: process_lists .. sort_list (lines 3085-4421), preprocess_options, fetch_data, get_dependents,
 * remove_undef_dependent and _parse_sort, ported over PVs. See biber_lists.h. */
#include "biber_core.h"
#include "biber_log.h"

#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

/* uniqueness() repeats until uniquename and uniquelist settle; Biber has no limit (it would loop for ever). */
#define BB_UNIQUENESS_PASS_LIMIT 10000
/* get_dependents() recurses once per level of dependents (crossref chains and the like); Biber has no limit. */
#define BB_DEPENDENTS_LEVEL_LIMIT 100000

/* qr// strings made by preprocess_options in this run (so that a second section does not wrap them again, as qr/$qr/ does
 * not). */
static PV *bb_compiled_patterns;

void bb_lists_init_globals(void) {
    bb_compiled_patterns = pv_array();
}

/* ---- small Perl idioms ---- */

static PV *current_section(PV *self, PV **secnum_out) {
    PV *secnum = bb_get_current_section(self);
    if (secnum_out != NULL) {
        *secnum_out = secnum;
    }
    return bsecs_get_section(bb_sections(self), secnum);
}

static bool tool_mode(void) {
    return pv_true(bcfg_getoption(K("tool")));
}

/* List::Util::first {$x eq $_} @$list: the element found (undef when none). Callers test its truth, as Biber does, so a
 * key "0" counts as not found. */
static PV *first_eq(PV *list, PV *x) {
    size_t n = pv_count(list);
    for (size_t i = 0; i < n; ++i) {
        PV *item = pv_at(list, i);
        if (pl_eq(x, item)) {
            return item;
        }
    }
    return pv_undef();
}

/* push @$list, $x unless first {$x eq $_} @$list */
static void push_unless_first(PV *list, PV *x) {
    if (!pv_true(first_eq(list, x))) {
        pv_push(list, x);
    }
}

/* [ grep {$_ ne $x} @$list ] */
static PV *grep_ne(PV *list, PV *x) {
    PV *out = pv_array();
    size_t n = pv_count(list);
    for (size_t i = 0; i < n; ++i) {
        PV *item = pv_at(list, i);
        if (!pl_eq(item, x)) {
            pv_push(out, item);
        }
    }
    return out;
}

/* List::Util::uniq: first occurrences in order, compared as strings, undef apart from "". */
static PV *uniq(PV *list) {
    PV *out = pv_array();
    PV *seen = pv_hash();
    bool seen_undef = false;
    size_t n = pv_count(list);
    for (size_t i = 0; i < n; ++i) {
        PV *item = pv_at(list, i);
        if (!pv_defined(item)) {
            if (!seen_undef) {
                seen_undef = true;
                pv_push(out, item);
            }
            continue;
        }
        if (pv_existsn(seen, pv_s(item), pv_len(item))) {
            continue;
        }
        pv_setn(seen, pv_s(item), pv_len(item), K("1"));
        pv_push(out, item);
    }
    return out;
}

/* A list as an array: a NULL or undef value (Perl's empty list from a sub, or undef) is an empty array. */
static PV *as_array(PV *v) {
    if (pv_is_array(v)) {
        return v;
    }
    return pv_array();
}

/* $v->@* where Perl would die on undef (a sub's return value or a lexical, dereferenced in rvalue context). */
static PV *deref_array(PV *v, const char *where) {
    if (pv_is_array(v)) {
        return v;
    }
    if (!pv_defined(v)) {
        pl_die(where, "Can't use an undefined value as an ARRAY reference");
    }
    pl_die(where, "Not an ARRAY reference");
}

static bool num_le(PV *a, PV *b) {
    return pv_num(a) <= pv_num(b);
}

/* The Biber::Entry::Names and ::Name accessors (Class::Accessor reads of the object's hash, and the small subs). */
static PV *nl_id(PV *nl) {
    return pv_get(nl, "id");
}

static PV *nl_names(PV *nl) {
    return as_array(pv_get(nl, "namelist"));
}

static long long nl_count(PV *nl) {
    return (long long)pv_count(pv_get(nl, "namelist"));
}

static bool nl_morenames(PV *nl) {
    return pv_true(pv_get(nl, "morenames"));
}

/* $n->get_nameparts: keys of the nameparts hash (Perl: hash order; each part is handled on its own, so it does not matter). */
static PV *n_nameparts(PV *n) {
    PV *parts = pv_get(n, "nameparts");
    if (!pv_is_hash(parts)) {
        return pv_array();
    }
    return pv_keys(parts);
}

/* ---- process_lists ---- */

void bb_process_lists(PV *self) {
    PV *secnum = NULL;
    PV *section = current_section(self, &secnum);

    if (tool_mode()) {
        pl_not_implemented("Biber's tool mode (--tool)");
    }

    PV *lists = as_array(bdls_get_lists_for_section(bb_datalists(self), secnum));
    for (size_t li = 0; li < pv_count(lists); ++li) {
        PV *list = pv_at(lists, li);

        /* sanitise state - essential in tests which call Biber::prepare() multiple times */
        blog_phase("lists_other");
        bdl_reset_state(list);

        /* Last-ditch fallback in case we still don't have a sorting spec */
        if (!pv_true(bdl_get_sortingnamekeytemplatename(list))) {
            bdl_set_sortingnamekeytemplatename(list, K("global"));
        }
        if (!pv_true(bdl_get_uniquenametemplatename(list))) {
            bdl_set_uniquenametemplatename(list, K("global"));
        }
        if (!pv_true(bdl_get_labelalphanametemplatename(list))) {
            bdl_set_labelalphanametemplatename(list, K("global"));
        }
        if (!pv_true(bdl_get_namehashtemplatename(list))) {
            bdl_set_namehashtemplatename(list, K("global"));
        }
        bdl_set_keys(list, pv_array_copy(as_array(bsec_get_citekeys(section))));

        /* Set this so that uniqueness processing starts */
        bdl_set_unul_changed(list, K("1"));

        /* Main processing loop, part 1 */
        blog_phase("lists_pre");
        bb_process_entries_pre(self, list);
        blog_phase("uniqueness");

        /* Generate uniqueness information */
        bb_uniqueness(self, list);

        /* Generate visible names information for all entries */
        bb_process_visible_names(self, list);

        /* Main processing loop, part 2 */
        blog_phase("lists_post");
        bb_process_entries_post(self, list);

        /* Final processing loop */
        bb_process_entries_final(self, list);

        /* Filtering - must come before sorting/labelling so that there are no gaps in e.g. extradate */
        PV *filters = bdl_get_filters(list);
        if (pv_true(filters)) {
            PV *flist = pv_array();
            PV *keys = as_array(bdl_get_keys(list));
            for (size_t ki = 0; ki < pv_count(keys); ++ki) {
                PV *k = pv_at(keys, ki);
                PV *be = bsec_bibentry(section, k);
                bool pass = true;
                PV *farray = as_array(filters);
                for (size_t fi = 0; fi < pv_count(farray) && pass; ++fi) {
                    PV *f = pv_at(farray, fi);
                    /* Filter disjunction is ok if any of the checks are ok */
                    if (strcmp(pv_ref(f), "ARRAY") == 0) {
                        bool any = false;
                        for (size_t gi = 0; gi < pv_count(f); ++gi) {
                            PV *g = pv_at(f, gi);
                            if (pv_true(bb_check_list_filter(k, pv_get(g, "type"), pv_get(g, "value"), be))) {
                                any = true;
                            }
                        }
                        if (!any) {
                            pass = false;
                        }
                    } else {
                        if (!pv_true(bb_check_list_filter(k, pv_get(f, "type"), pv_get(f, "value"), be))) {
                            pass = false;
                        }
                    }
                }
                if (pass) {
                    pv_push(flist, k);
                }
            }

            /* Now add set members of sets which have not been filtered out */
            PV *sets = pv_array();
            for (size_t i = 0; i < pv_count(flist); ++i) {
                PV *k = pv_at(flist, i);
                if (pv_eq(bent_get_field(bsec_bibentry(section, k), K("entrytype")), "set")) {
                    pv_push(sets, k);
                }
            }
            for (size_t ki = 0; ki < pv_count(keys); ++ki) {
                PV *k = pv_at(keys, ki);
                PV *be = bsec_bibentry(section, k);
                /* Biber's test is `first {$be->get_field('entryset')} @sets`: the block does not look at $_, so this is
                 * "the entry has an entryset and there is a set", and `first` returns $sets[0], whose own truth decides. */
                if (pv_count(sets) > 0 && pv_true(bent_get_field(be, K("entryset"))) && pv_true(pv_at(sets, 0))) {
                    pv_push(flist, k);
                }
            }

            /* $flist now has the filtered list keys, possibly with duplicates due to sets so uniqify */
            flist = uniq(flist);
            bdl_set_keys(list, flist);
        }

        /* Sorting */
        blog_phase("sortkeys");
        bb_generate_sortdataschema(self, list);
        bb_generate_sortinfo(self, list);
        blog_phase("sort");
        bb_sort_list(self, list);
        blog_phase("contextdata");
        bb_generate_contextdata(self, list);
        blog_phase("lists_other");
    }
}

PV *bb_check_list_filter(PV *k, PV *t, PV *fs, PV *be) {
    (void)k;
    if (pv_eq(t, "type")) {
        if (!pl_eq(bent_get_field(be, K("entrytype")), pl_lc(fs))) {
            return K("0");
        }
    } else if (pv_eq(t, "nottype")) {
        if (pl_eq(bent_get_field(be, K("entrytype")), pl_lc(fs))) {
            return K("0");
        }
    } else if (pv_eq(t, "subtype")) {
        if (!(pv_true(bent_field_exists(be, K("entrysubtype"))) &&
              pl_eq(bent_get_field(be, K("entrysubtype")), pl_lc(fs)))) {
            return K("0");
        }
    } else if (pv_eq(t, "notsubtype")) {
        if (pv_true(bent_field_exists(be, K("entrysubtype"))) &&
            pl_eq(bent_get_field(be, K("entrysubtype")), pl_lc(fs))) {
            return K("0");
        }
    } else if (pv_eq(t, "keyword")) {
        if (!pv_true(bent_has_keyword(be, fs))) {
            return K("0");
        }
    } else if (pv_eq(t, "notkeyword")) {
        if (pv_true(bent_has_keyword(be, fs))) {
            return K("0");
        }
    } else if (pv_eq(t, "field")) {
        if (!pv_true(bent_field_exists(be, fs))) {
            return K("0");
        }
    } else if (pv_eq(t, "notfield")) {
        if (pv_true(bent_field_exists(be, fs))) {
            return K("0");
        }
    }
    return K("1");
}

/* $dm->{sortdataschema}->($f): the Sort::Key type of a sorting field (DataModel.pm 335). */
static const char *sortdataschema_type(PV *dm, PV *f) {
    if (pv_eq(f, "intciteorder") || pv_eq(f, "citeorder") || pv_eq(f, "citecount")) {
        return "int";
    }
    PV *integers = as_array(pv_get(pv_get(dm, "helpers"), "integers"));
    /* `first {$f eq $_} (...)` in boolean context: the element found must also be true */
    if (pv_true(first_eq(integers, f))) {
        return "int";
    }
    return "str";
}

void bb_generate_sortdataschema(PV *self, PV *list) {
    (void)self;
    PV *dm = bcfg_get_dm();
    PV *ds = NULL;
    PV *schema = NULL;

    PV *templates = bcfg_getblxoption(NULL, K("sortingtemplate"), NULL, NULL);
    if (!pv_is_hash(templates)) {
        pl_die("Biber.pm:3311", "Can't use an undefined value as a HASH reference");
    }
    PV *stn = bdl_get_sortingtemplatename(list);
    PV *named = pv_getn(templates, pv_s(stn), pv_len(stn));
    /* `keys ...->{$name}->%*` autovivifies the template entry */
    if (!pv_defined(named)) {
        named = pv_hash();
        pv_setn(templates, pv_s(stn), pv_len(stn), named);
    }
    if (!pv_is_hash(named)) {
        pl_die("Biber.pm:3311", "Not a HASH reference");
    }
    /* Check if sorting templatename for the list contains anything ... */
    if (pv_keys_count(named) > 0) {
        schema = named;
    } else {
        /* ... fall back to global default if named template does not exist */
        PV *global = bcfg_getblxoption(NULL, K("sortingtemplatename"), NULL, NULL);
        schema = pv_getn(templates, pv_s(global), pv_len(global));
    }

    bdl_set_sortingtemplate(list, schema); /* link the sort schema into the list */

    PV *spec = as_array(pv_get(schema, "spec"));
    for (size_t i = 0; i < pv_count(spec); ++i) {
        PV *sort = pv_at(spec, i);
        const char *direction = "";
        PV *s0 = pv_at(sort, 0);
        if (!pv_defined(s0)) {
            s0 = pv_hash(); /* each $sort->[0]->%* autovivifies */
            pv_set_at(sort, 0, s0);
        }
        /* Perl: hash order (each); only sort_direction matters */
        for (size_t k = 0; k < pv_keys_count(s0); ++k) {
            if (strcmp(pv_key_at(s0, k), "sort_direction") == 0) {
                if (pv_eq(pv_value_at(s0, k), "descending")) {
                    direction = "-";
                }
            }
        }
        /* [keys $sort->[1]->%*]->[0]: a sort item has one key */
        PV *item = pv_at(sort, 1);
        PV *field = pv_undef();
        if (pv_is_hash(item) && pv_keys_count(item) > 0) {
            field = pv_strn(pv_key_at(item, 0), item->u.hash.pairs[0].key_length);
        }
        const char *type = sortdataschema_type(dm, field);
        PV *entry = pv_hash();
        pv_set(entry, "spec", pv_fmt("%s%s", direction, type));
        pv_set(entry, type, K("1")); /* Speed shortcut for sortkey extraction sub */
        if (ds == NULL) {
            ds = pv_array();
        }
        pv_push(ds, entry);
    }
    bdl_set_sortdataschema(list, ds);
}

void bb_generate_sortinfo(PV *self, PV *dlist) {
    PV *keys = as_array(bdl_get_keys(dlist));
    for (size_t i = 0; i < pv_count(keys); ++i) {
        bb__generatesortinfo(self, pv_at(keys, i), dlist);
    }
}

void bb_uniqueness(PV *self, PV *dlist) {
    /* Set a flag for first uniquelist pass. This is a special case as we always want to run at least one uniquelist pass
     * if requested, regardless of unul_done global flag. */
    bool first_ul_pass = true;
    for (int pass = 0;; ++pass) {
        if (pass >= BB_UNIQUENESS_PASS_LIMIT) {
            pl_die("Biber.pm:3388", "uniquename/uniquelist processing did not settle after %d passes",
                   BB_UNIQUENESS_PASS_LIMIT);
        }
        if (!pv_true(bdl_get_unul_done(dlist))) {
            bdl_set_unul_changed(dlist, K("0")); /* reset state for global unul changed flag */
            bb_create_uniquename_info(self, dlist);
            bb_generate_uniquename(self, dlist);
        } else {
            break; /* uniquename/uniquelist disambiguation is finished as nothing changed */
        }
        /* Generate uniquelist information, if requested. Always run uniquelist at least once, if requested */
        if (first_ul_pass || !pv_true(bdl_get_unul_done(dlist))) {
            bdl_set_unul_changed(dlist, K("0"));
            first_ul_pass = false;
            bb_create_uniquelist_info(self, dlist);
            bb_generate_uniquelist(self, dlist);
        } else {
            break;
        }
    }
}

static bool is_min_un(PV *un) {
    return pv_eq(un, "mininit") || pv_eq(un, "minfull") || pv_eq(un, "minyearinit") || pv_eq(un, "minyearfull");
}

/* join("\x{10FFFD}", @$list) */
static PV *join_sep(PV *list) {
    return pl_join("\xF4\x8F\xBF\xBD", list);
}

void bb_create_uniquename_info(PV *self, PV *dlist) {
    PV *secnum = NULL;
    PV *section = current_section(self, &secnum);
    PV *bibentries = bsec_bibentries(section);

    /* Reset uniquename information as we have to generate it again because uniquelist information might have changed */
    bdl_reset_uniquenamecount(dlist);

    PV *citekeys = as_array(bsec_get_citekeys(section));
    for (size_t ci = 0; ci < pv_count(citekeys); ++ci) {
        PV *citekey = pv_at(citekeys, ci);
        PV *be = bents_entry(bibentries, citekey);
        PV *bee = bent_get_field(be, K("entrytype"));
        PV *lni = bent_get_labelname_info(be);

        if (!pv_defined(lni)) {
            continue; /* only care about labelname */
        }

        PV *nl = bent_get_field(be, lni);
        PV *nlid = nl_id(nl);

        PV *un = bcfg_getblxoption(secnum, K("uniquename"), bee, citekey);

        /* Per-namelist uniquename */
        if (pv_defined(pv_get(nl, "uniquename"))) {
            un = pv_get(nl, "uniquename");
        }

        /* Set the index limit beyond which we don't look for disambiguating information */
        PV *ul = pv_undef();
        if (pv_defined(bdl_get_uniquelist(dlist, nlid))) {
            ul = bdl_get_uniquelist(dlist, nlid);
        }
        PV *maxcn = bcfg_getblxoption(secnum, K("maxcitenames"), bee, citekey);
        PV *mincn = bcfg_getblxoption(secnum, K("mincitenames"), bee, citekey);

        long long num_names = nl_count(nl);
        PV *names = nl_names(nl);

        /* If name list was truncated in bib with "and others", this overrides maxcitenames */
        bool morenames = nl_morenames(nl);

        PV *truncnames = pv_hash();
        PV *basenames = pv_array();
        PV *allnames = pv_array();
        bool next_main = false;

        for (size_t ni = 0; ni < pv_count(names); ++ni) {
            PV *n = pv_at(names, ni);
            PV *nid = pv_get(n, "id");

            /* Per-name uniquename */
            if (pv_defined(pv_get(n, "uniquename"))) {
                un = pv_get(n, "uniquename");
            }

            if (pv_eq(un, "false")) {
                next_main = true;
                break;
            }

            PV *index = pv_get(n, "index");
            if (pv_eq(un, "allinit") || pv_eq(un, "allfull") || pv_eq(un, "minyearinit") || pv_eq(un, "minyearfull") ||
                (pv_true(ul) && num_le(index, ul)) || morenames || (double)num_names <= pv_num(maxcn) ||
                num_le(index, mincn)) { /* implicitly, $num_names > $maxcn here */
                pv_setn(truncnames, pv_s(nid), pv_len(nid), K("1"));
                if (is_min_un(un)) {
                    pv_push(basenames, bdl_get_basenamestring(dlist, nlid, nid));
                    pv_push(allnames, bdl_get_namestring(dlist, nlid, nid));
                }
            }
        }
        if (next_main) {
            continue;
        }

        /* Information for mininit or minfull, here the basename and non-basename is all names in the namelist, not just
         * the current name */
        PV *min_basename = pv_undef();
        PV *min_namestring = pv_undef();
        if (is_min_un(un)) {
            min_basename = join_sep(basenames);
            min_namestring = join_sep(allnames);
            if ((long long)pv_count(basenames) < num_names || morenames) {
                min_basename = pl_concat(min_basename, K("\xF4\x8F\xBF\xBD" "et al")); /* if truncated, record this */
                min_namestring = pl_concat(min_namestring, K("\xF4\x8F\xBF\xBD" "et al"));
            }
        }

        for (size_t ni = 0; ni < pv_count(names); ++ni) {
            PV *n = pv_at(names, ni);
            PV *nid = pv_get(n, "id");
            PV *namestrings = as_array(bdl_get_namestrings(dlist, nlid, nid));
            PV *namedisamiguationscope = pv_undef();
            PV *nskey = pv_undef();

            /* Disambiguation scope and key depend on the uniquename setting */
            if (pv_eq(un, "init") || pv_eq(un, "full") || pv_eq(un, "allinit") || pv_eq(un, "allfull")) {
                namedisamiguationscope = K("global");
                nskey = join_sep(namestrings);
            } else if (pv_eq(un, "mininit") || pv_eq(un, "minfull")) {
                namedisamiguationscope = min_basename;
                nskey = min_namestring;
                bdl_set_unmininfo(dlist, nlid, nid, min_basename);
            } else if (pv_eq(un, "minyearinit") || pv_eq(un, "minyearfull")) {
                PV *lyear = bent_get_field(be, K("labelyear"));
                if (!pv_defined(lyear)) {
                    lyear = K("");
                }
                namedisamiguationscope = pl_concat(min_basename, lyear);
                nskey = pl_concat(min_namestring, lyear);
                bdl_set_unmininfo(dlist, nlid, nid, pl_concat(min_basename, lyear));
            }

            if (pv_true(pv_getn(truncnames, pv_s(nid), pv_len(nid)))) {
                /* Record uniqueness information entry for all name contexts showing that they have been seen for this
                 * name key in this name scope */
                for (size_t si = 0; si < pv_count(namestrings); ++si) {
                    bdl_add_uniquenamecount(dlist, pv_at(namestrings, si), namedisamiguationscope, nskey);
                }
            }

            /* As above but here we are collecting (separate) information for all names, regardless of visibility
             * (needed to track uniquelist) */
            PV *eul = bcfg_getblxoption(secnum, K("uniquelist"), bee, citekey);

            /* Per-namelist uniquelist (a truth test here, where generate_uniquename tests definedness) */
            PV *nl2 = bent_get_field(be, lni);
            if (pv_defined(lni) && pv_true(pv_get(nl2, "uniquelist"))) {
                eul = pv_get(nl2, "uniquelist");
            }

            if (!pv_eq(eul, "false")) {
                for (size_t si = 0; si < pv_count(namestrings); ++si) {
                    bdl_add_uniquenamecount_all(dlist, pv_at(namestrings, si), namedisamiguationscope, nskey);
                }
            }
        }
    }
}

void bb_generate_uniquename(PV *self, PV *dlist) {
    PV *secnum = NULL;
    PV *section = current_section(self, &secnum);
    PV *bibentries = bsec_bibentries(section);

    PV *citekeys = as_array(bsec_get_citekeys(section));
    for (size_t ci = 0; ci < pv_count(citekeys); ++ci) {
        PV *citekey = pv_at(citekeys, ci);
        PV *be = bents_entry(bibentries, citekey);
        PV *bee = bent_get_field(be, K("entrytype"));
        PV *lni = bent_get_labelname_info(be);
        if (!pv_defined(lni)) {
            continue; /* only care about labelname */
        }

        PV *nl = bent_get_field(be, lni);
        PV *nlid = nl_id(nl);

        PV *un = bcfg_getblxoption(secnum, K("uniquename"), bee, citekey);

        /* Per-namelist uniquename */
        if (pv_defined(pv_get(nl, "uniquename"))) {
            un = pv_get(nl, "uniquename");
        }

        /* If defined, $ul will always be >1, see comment in set_uniquelist() in Names.pm */
        PV *ul = bdl_get_uniquelist(dlist, nlid);

        PV *maxcn = bcfg_getblxoption(secnum, K("maxcitenames"), bee, citekey);
        PV *mincn = bcfg_getblxoption(secnum, K("mincitenames"), bee, citekey);

        long long num_names = nl_count(nl);
        PV *names = nl_names(nl);
        bool morenames = nl_morenames(nl);

        PV *truncnames = pv_hash();
        bool next_main = false;

        for (size_t ni = 0; ni < pv_count(names); ++ni) {
            PV *n = pv_at(names, ni);
            PV *nid = pv_get(n, "id");

            /* Per-name uniquename */
            if (pv_defined(pv_get(n, "uniquename"))) {
                un = pv_get(n, "uniquename");
            }

            if (pv_eq(un, "false")) {
                next_main = true;
                break;
            }

            PV *index = pv_get(n, "index");
            if (pv_eq(un, "allinit") || pv_eq(un, "allfull") || (pv_true(ul) && num_le(index, ul)) || morenames ||
                (double)num_names <= pv_num(maxcn) || num_le(index, mincn)) {
                pv_setn(truncnames, pv_s(nid), pv_len(nid), K("1"));
            } else {
                /* Set anything now not visible due to uniquelist back to 0 */
                bdl_reset_uniquename(dlist, nlid, nid);
            }
        }
        if (next_main) {
            continue;
        }

        for (size_t ni = 0; ni < pv_count(names); ++ni) {
            PV *n = pv_at(names, ni);
            PV *nid = pv_get(n, "id");
            PV *namestrings = as_array(bdl_get_namestrings(dlist, nlid, nid));
            PV *namedisschema = as_array(bdl_get_namedisschema(dlist, nlid, nid));
            PV *namescope = K("global"); /* default */

            if (is_min_un(un)) {
                namescope = bdl_get_unmininfo(dlist, nlid, nid);
            }

            if (pv_true(pv_getn(truncnames, pv_s(nid), pv_len(nid)))) {
                for (size_t i = 0; i < pv_count(namestrings); ++i) {
                    PV *ns = pv_at(namestrings, i);
                    PV *nss = pv_at(namedisschema, i);
                    if (pv_num(bdl_get_numofuniquenames(dlist, ns, namescope)) == 1) {
                        bdl_set_uniquename(dlist, nlid, nid, nss);
                        /* We have found the most general disambiguation schema which disambiguates */
                        break;
                    }
                }
                /* Nothing disambiguates, set to just base of schema */
                if (!pv_defined(bdl_get_uniquename(dlist, nlid, nid))) {
                    bdl_set_uniquename(dlist, nlid, nid, pv_at(namedisschema, 0));
                }
            }

            PV *eul = bcfg_getblxoption(secnum, K("uniquelist"), bee, citekey);
            /* Per-namelist uniquelist */
            PV *nl2 = bent_get_field(be, bent_get_labelname_info(be));
            if (pv_defined(pv_get(nl2, "uniquelist"))) {
                eul = pv_get(nl2, "uniquelist");
            }

            /* As above but not just for visible names (needed for uniquelist) */
            if (!pv_eq(eul, "false")) {
                for (size_t i = 0; i < pv_count(namestrings); ++i) {
                    PV *ns = pv_at(namestrings, i);
                    PV *nss = pv_at(namedisschema, i);
                    if (pv_num(bdl_get_numofuniquenames_all(dlist, ns, namescope)) == 1) {
                        bdl_set_uniquename_all(dlist, nlid, nid, nss);
                        break;
                    }
                }
                /* Nothing disambiguates, set to just base of schema */
                if (!pv_defined(bdl_get_uniquename_all(dlist, nlid, nid))) {
                    bdl_set_uniquename_all(dlist, nlid, nid, pv_at(namedisschema, 0));
                }
            }
        }
    }
}

void bb_create_uniquelist_info(PV *self, PV *dlist) {
    PV *secnum = NULL;
    PV *section = current_section(self, &secnum);
    PV *bibentries = bsec_bibentries(section);

    /* Reset uniquelist information as we have to generate it again because uniquename information might have changed */
    bdl_reset_uniquelistcount(dlist);

    PV *citekeys = as_array(bsec_get_citekeys(section));
    for (size_t ci = 0; ci < pv_count(citekeys); ++ci) {
        PV *citekey = pv_at(citekeys, ci);
        PV *be = bents_entry(bibentries, citekey);
        PV *bee = bent_get_field(be, K("entrytype"));
        PV *maxcn = bcfg_getblxoption(secnum, K("maxcitenames"), bee, citekey);
        PV *mincn = bcfg_getblxoption(secnum, K("mincitenames"), bee, citekey);
        PV *lni = bent_get_labelname_info(be);
        if (!pv_defined(lni)) {
            continue; /* only care about labelname */
        }
        PV *nl = bent_get_field(be, lni);
        PV *nlid = nl_id(nl);
        PV *labelyear = bent_get_field(be, K("labelyear"));

        PV *ul = bcfg_getblxoption(secnum, K("uniquelist"), bee, citekey);

        /* Per-namelist uniquelist */
        if (pv_defined(pv_get(nl, "uniquelist"))) {
            ul = pv_get(nl, "uniquelist");
        }

        if (pv_eq(ul, "false")) {
            continue;
        }

        long long num_names = nl_count(nl);
        PV *namelist = pv_array();
        PV *ulminyear_namelist = pv_array();

        PV *names = nl_names(nl);
        for (size_t ni = 0; ni < pv_count(names); ++ni) {
            PV *n = pv_at(names, ni);
            PV *nid = pv_get(n, "id");
            PV *basename = bdl_get_basenamestring(dlist, nlid, nid);
            PV *namestrings = as_array(bdl_get_namestrings(dlist, nlid, nid));
            PV *namedisschema = as_array(bdl_get_namedisschema(dlist, nlid, nid));
            bool ulminyearflag = false;

            /* uniquelist = minyear */
            if (pv_eq(ul, "minyear")) {
                /* minyear uniquename, we set based on the max/mincitenames list */
                if ((double)num_names > pv_num(maxcn) && num_le(pv_get(n, "index"), mincn)) {
                    ulminyearflag = true;
                }
            }

            PV *unall = bdl_get_uniquename_all(dlist, nlid, nid);

            /* uniquename is not set so generate uniquelist based on just base name */
            if (!pv_defined(unall) || pv_eq(pv_at(unall, 0), "base")) {
                if (pv_defined(basename)) {
                    pv_push(namelist, basename);
                }
                if (ulminyearflag) {
                    pv_push(ulminyear_namelist, basename);
                }
            } else {
                for (size_t i = 0; i < pv_count(namedisschema); ++i) {
                    PV *nss = pv_at(namedisschema, i);
                    if (pv_true(bdl_compare(nss, unall))) {
                        if (pv_defined(pv_at(namestrings, i))) {
                            pv_push(namelist, pv_at(namestrings, i));
                        }
                        if (ulminyearflag) {
                            pv_push(ulminyear_namelist, pv_at(namestrings, i));
                        }
                    }
                }
            }

            bdl_add_uniquelistcount(dlist, namelist);
        }
        /* We need to know the list uniqueness counts for the whole list separately */
        bdl_add_uniquelistcount_final(dlist, namelist, NULL);

        /* uniquelist=minyear needs tracking only of namelists in same labelyear */
        if (pv_eq(ul, "minyear")) {
            bdl_add_uniquelistcount_final(dlist, namelist, labelyear);
        }

        /* Add count for uniquelist=minyear */
        if (!pv_true(bdl_compare(ulminyear_namelist, pv_array()))) {
            bdl_add_uniquelistcount_minyear(dlist, ulminyear_namelist, labelyear, namelist);
        }
    }
}

void bb_generate_uniquelist(PV *self, PV *dlist) {
    PV *secnum = NULL;
    PV *section = current_section(self, &secnum);
    PV *bibentries = bsec_bibentries(section);

    PV *citekeys = as_array(bsec_get_citekeys(section));
    for (size_t ci = 0; ci < pv_count(citekeys); ++ci) {
        PV *citekey = pv_at(citekeys, ci);
        PV *be = bents_entry(bibentries, citekey);
        PV *bee = bent_get_field(be, K("entrytype"));
        PV *labelyear = bent_get_field(be, K("labelyear"));
        PV *maxcn = bcfg_getblxoption(secnum, K("maxcitenames"), bee, citekey);
        PV *mincn = bcfg_getblxoption(secnum, K("mincitenames"), bee, citekey);
        PV *lni = bent_get_labelname_info(be);
        if (!pv_defined(lni)) {
            continue; /* only care about labelname */
        }
        PV *nl = bent_get_field(be, lni);

        PV *ul = bcfg_getblxoption(secnum, K("uniquelist"), bee, citekey);
        /* Per-namelist uniquelist */
        if (pv_defined(pv_get(nl, "uniquelist"))) {
            ul = pv_get(nl, "uniquelist");
        }

        if (pv_eq(ul, "false")) {
            continue;
        }

        PV *nlid = nl_id(nl);
        PV *namelist = pv_array();
        long long num_names = nl_count(nl);
        bool next_main = false;

        PV *names = nl_names(nl);
        for (size_t ni = 0; ni < pv_count(names); ++ni) {
            PV *n = pv_at(names, ni);
            PV *nid = pv_get(n, "id");
            PV *basename = bdl_get_basenamestring(dlist, nlid, nid);
            PV *namestrings = as_array(bdl_get_namestrings(dlist, nlid, nid));
            PV *namedisschema = as_array(bdl_get_namedisschema(dlist, nlid, nid));

            PV *unall = bdl_get_uniquename_all(dlist, nlid, nid);

            /* uniquename is not set so generate uniquelist based on just base name */
            if (!pv_defined(unall) || pv_eq(pv_at(unall, 0), "base")) {
                if (pv_defined(basename)) {
                    pv_push(namelist, basename);
                }
            } else {
                for (size_t i = 0; i < pv_count(namedisschema); ++i) {
                    PV *nss = pv_at(namedisschema, i);
                    if (pv_true(bdl_compare(nss, unall))) {
                        if (pv_defined(pv_at(namestrings, i))) {
                            pv_push(namelist, pv_at(namestrings, i));
                        }
                    }
                }
            }

            /* With uniquelist=minyear, uniquelist should not be set at all if there are no other entries with the same
             * max/mincitenames visible list and different years to disambiguate from */
            if (pv_eq(ul, "minyear") && (double)num_names > pv_num(maxcn) && num_le(pv_get(n, "index"), mincn) &&
                pv_num(bdl_get_uniquelistcount_minyear(dlist, namelist, labelyear)) == 1) {
                next_main = true;
                break;
            }

            /* list is unique after this many names so we set uniquelist to this point */
            if (pv_num(bdl_get_uniquelistcount(dlist, namelist)) == 1) {
                break;
            }
        }
        if (next_main) {
            continue;
        }

        bdl_set_uniquelist(dlist, nl, namelist, labelyear, ul, maxcn, mincn);
    }
}

/* first_index {$elem eq $_} @$keys: -1 when absent */
static long long first_index_eq(PV *keys, PV *elem) {
    size_t n = pv_count(keys);
    for (size_t i = 0; i < n; ++i) {
        if (pl_eq(elem, pv_at(keys, i))) {
            return (long long)i;
        }
    }
    return -1;
}

static int cmp_ll(const void *a, const void *b) {
    long long x = *(const long long *)a;
    long long y = *(const long long *)b;
    if (x < y) {
        return -1;
    }
    if (x > y) {
        return 1;
    }
    return 0;
}

void bb_generate_contextdata(PV *self, PV *dlist) {
    PV *secnum = NULL;
    PV *section = current_section(self, &secnum);
    PV *dmh = bcfg_get_dm_helpers();

    /* This loop critically depends on the order of the citekeys which is why we have to do sorting before this */
    PV *keys = as_array(bdl_get_keys(dlist));
    for (size_t ki = 0; ki < pv_count(keys); ++ki) {
        PV *key = pv_at(keys, ki);
        PV *be = bsec_bibentry(section, key);
        PV *bee = bent_get_field(be, K("entrytype"));
        PV *lni = bent_get_labelname_info(be);

        /* Sort any set members according to the list sorting order of the keys. */
        if (pv_eq(bent_get_field(be, K("entrytype")), "set")) {
            PV *es = pv_array();
            if (pv_true(bcfg_getblxoption(NULL, K("sortsets"), NULL, NULL))) {
                PV *setkeys = as_array(bent_get_field(be, K("entryset")));
                PV *dkeys = as_array(bdl_get_keys(dlist));
                size_t count = pv_count(setkeys);
                long long *indices = xmalloc((count + 1) * sizeof *indices);
                for (size_t i = 0; i < count; ++i) {
                    indices[i] = first_index_eq(dkeys, pv_at(setkeys, i));
                }
                /* qsort is not stable, but equal integers are indistinguishable */
                qsort(indices, count, sizeof *indices, cmp_ll);
                for (size_t i = 0; i < count; ++i) {
                    /* $keys->@[-1]: a member that is not in the list takes the list's last key, as Perl's slice does */
                    long long at = indices[i];
                    if (at < 0) {
                        at += (long long)pv_count(dkeys);
                    }
                    if (at < 0) {
                        pv_push(es, pv_undef());
                    } else {
                        pv_push(es, pv_at(dkeys, (size_t)at));
                    }
                }
                free(indices);
            } else {
                PV *eset = bent_get_field(be, K("entryset"));
                if (pv_true(eset)) {
                    es = pv_array_copy(as_array(eset));
                }
            }
            bdl_set_entryfield(dlist, key, K("entryset"), es);
        }

        /* Only generate extra* information if skiplab is not set. Don't forget that skiplab is implied for set members */
        if (!pv_true(bcfg_getblxoption(secnum, K("skiplab"), bee, key))) {
            /* extraname */
            PV *labelnamehash = bdl_get_entryfield(dlist, key, K("labelnamehash"));
            if (pv_true(labelnamehash)) {
                if (pv_num(bdl_get_seen_labelname(dlist, labelnamehash)) > 1) {
                    PV *v = bdl_incr_seen_extraname(dlist, labelnamehash);
                    bdl_set_extranamedata_for_key(dlist, key, v);
                }
            }
            /* extradate */
            if (pv_true(bcfg_getblxoption(NULL, K("labeldateparts"), bee, key))) {
                PV *ntdp = bdl_get_entryfield(dlist, key, K("nametitledateparts"));
                if (pv_num(bdl_get_seen_nametitledateparts(dlist, ntdp)) > 1) {
                    PV *v = bdl_incr_seen_extradate(dlist, ntdp);
                    bdl_set_extradatedata_for_key(dlist, key, v);
                }
            }
            /* extratitle */
            if (pv_true(bcfg_getblxoption(NULL, K("labeltitle"), bee, key))) {
                PV *nametitle = bdl_get_entryfield(dlist, key, K("nametitle"));
                if (pv_num(bdl_get_seen_nametitle(dlist, nametitle)) > 1) {
                    PV *v = bdl_incr_seen_extratitle(dlist, nametitle);
                    bdl_set_extratitledata_for_key(dlist, key, v);
                }
            }
            /* extratitleyear */
            if (pv_true(bcfg_getblxoption(NULL, K("labeltitleyear"), bee, key))) {
                PV *titleyear = bdl_get_entryfield(dlist, key, K("titleyear"));
                if (pv_num(bdl_get_seen_titleyear(dlist, titleyear)) > 1) {
                    PV *v = bdl_incr_seen_extratitleyear(dlist, titleyear);
                    bdl_set_extratitleyeardata_for_key(dlist, key, v);
                }
            }
            /* labelalpha: this works because labelalpha field is regenerated per-list */
            if (pv_true(bcfg_getblxoption(NULL, K("labelalpha"), bee, key))) {
                bdl_set_labelalphadata_for_key(dlist, key, bdl_get_entryfield(dlist, key, K("labelalpha")));
            }
            /* extraalpha */
            if (pv_true(bcfg_getblxoption(NULL, K("labelalpha"), bee, key))) {
                PV *la = bdl_get_entryfield(dlist, key, K("labelalpha"));
                if (pv_num(bdl_get_la_disambiguation(dlist, la)) > 1) {
                    PV *v = bdl_incr_seen_extraalpha(dlist, la);
                    bdl_set_extraalphadata_for_key(dlist, key, v);
                }
            }
        }

        /* uniquename */
        PV *namelists = as_array(pv_get(dmh, "namelists"));
        for (size_t fi = 0; fi < pv_count(namelists); ++fi) {
            PV *namefield = pv_at(namelists, fi);
            PV *nl = bent_get_field(be, namefield);
            if (!pv_true(nl)) {
                continue;
            }
            PV *nlid = nl_id(nl);
            if (!(pv_defined(lni) && pl_eq(lni, namefield))) {
                continue; /* labelname only */
            }
            PV *names = nl_names(nl);
            for (size_t ni = 0; ni < pv_count(names); ++ni) {
                PV *n = pv_at(names, ni);
                PV *nid = pv_get(n, "id");
                PV *uniquename = bdl_get_uniquename(dlist, nlid, nid);
                if (!pv_true(uniquename)) {
                    continue;
                }
                PV *namedisschema = as_array(bdl_get_namedisschema(dlist, nlid, nid));

                /* Construct per-namepart uniquename value */
                PV *pnun = pv_hash();
                for (size_t i = 0; i < pv_count(namedisschema); ++i) {
                    PV *nss = pv_at(namedisschema, i);
                    if (pv_true(bdl_compare(uniquename, nss))) {
                        /* Find where uniqueness is established, determine un settings up to this point:
                         * grep {$_->[0] ne 'base' and $_->[1] ne 'full'} $namedisschema->@[1..$i-1] */
                        PV *dis = pv_array();
                        for (size_t j = 1; j + 1 <= i; ++j) {
                            PV *d = pv_at(namedisschema, j);
                            if (!pv_eq(pv_at(d, 0), "base") && !pv_eq(pv_at(d, 1), "full")) {
                                pv_push(dis, d);
                            }
                        }
                        pv_push(dis, pv_at(namedisschema, i));
                        /* normalise 'fullonly' to 'full' now that we have stripped all non-disambiguating elements */
                        for (size_t j = 0; j < pv_count(dis); ++j) {
                            PV *d = pv_at(dis, j);
                            PV *part = pv_at(d, 0);
                            PV *value = pv_at(d, 1);
                            if (pv_is_str(value) && pv_eq(value, "fullonly")) {
                                value = K("full");
                            }
                            pv_setn(pnun, pv_s(part), pv_len(part), value);
                        }
                        break;
                    }
                }
                PV *parts = n_nameparts(n);
                for (size_t pi = 0; pi < pv_count(parts); ++pi) {
                    PV *np = pv_at(parts, pi);
                    PV *v = pv_getn(pnun, pv_s(np), pv_len(np));
                    if (!pv_defined(v)) {
                        v = K("none");
                    }
                    /* an array value (a 'base' element) stringifies to a reference, which is no key of the table */
                    PV *npun = pv_undef();
                    if (pv_is_str(v)) {
                        npun = pv_getn(bconst_UNIQUENAME_VALUES, pv_s(v), pv_len(v));
                    }
                    if (!pv_defined(npun)) {
                        npun = K("0");
                    }
                    bdl_set_unparts(dlist, nlid, nid, np, npun);
                }
            }
        }
    }
}

/* The entry, its type, for the generate_unique* subs. */
static PV *entry_of(PV *self, PV *citekey, PV **bee_out) {
    PV *section = current_section(self, NULL);
    PV *be = bents_entry(bsec_bibentries(section), citekey);
    *bee_out = bent_get_field(be, K("entrytype"));
    return be;
}

void bb_generate_singletitle(PV *self, PV *citekey, PV *dlist) {
    PV *bee = NULL;
    entry_of(self, citekey, &bee);
    if (pv_true(bcfg_getblxoption(NULL, K("singletitle"), bee, citekey))) {
        PV *sn = bdl_get_entryfield(dlist, citekey, K("seenname"));
        if (pv_defined(sn) && pv_num(bdl_get_seenname(dlist, sn)) < 2) {
            bdl_set_entryfield(dlist, citekey, K("singletitle"), K("1"));
        }
    }
}

void bb_generate_uniquetitle(PV *self, PV *citekey, PV *dlist) {
    PV *bee = NULL;
    entry_of(self, citekey, &bee);
    if (pv_true(bcfg_getblxoption(NULL, K("uniquetitle"), bee, citekey))) {
        PV *ut = bdl_get_entryfield(dlist, citekey, K("seentitle"));
        if (pv_defined(ut) && pv_num(bdl_get_seentitle(dlist, ut)) < 2) {
            bdl_set_entryfield(dlist, citekey, K("uniquetitle"), K("1"));
        }
    }
}

void bb_generate_uniquebaretitle(PV *self, PV *citekey, PV *dlist) {
    PV *bee = NULL;
    entry_of(self, citekey, &bee);
    if (pv_true(bcfg_getblxoption(NULL, K("uniquebaretitle"), bee, citekey))) {
        PV *ubt = bdl_get_entryfield(dlist, citekey, K("seenbaretitle"));
        if (pv_defined(ubt) && pv_num(bdl_get_seenbaretitle(dlist, ubt)) < 2) {
            bdl_set_entryfield(dlist, citekey, K("uniquebaretitle"), K("1"));
        }
    }
}

void bb_generate_uniquework(PV *self, PV *citekey, PV *dlist) {
    PV *bee = NULL;
    entry_of(self, citekey, &bee);
    if (pv_true(bcfg_getblxoption(NULL, K("uniquework"), bee, citekey))) {
        PV *sw = bdl_get_entryfield(dlist, citekey, K("seenwork"));
        if (pv_true(sw) && pv_num(bdl_get_seenwork(dlist, sw)) < 2) {
            bdl_set_entryfield(dlist, citekey, K("uniquework"), K("1"));
        }
    }
}

void bb_generate_uniquepa(PV *self, PV *citekey, PV *dlist) {
    PV *bee = NULL;
    entry_of(self, citekey, &bee);
    if (pv_true(bcfg_getblxoption(NULL, K("uniqueprimaryauthor"), bee, citekey))) {
        PV *spa = bdl_get_entryfield(dlist, citekey, K("seenprimaryauthor"));
        if (pv_true(spa) && pv_num(bdl_get_seenpa(dlist, spa)) < 2) {
            bdl_set_entryfield(dlist, citekey, K("uniqueprimaryauthor"), K("1"));
        }
    }
}

/* ---- sort_list ---- */

/* Perl's SvIV of a scalar (Sort::Key's 'int' keys): an integer string is read exactly (a value above IV_MAX but within
 * UV_MAX is kept as a UV, whose IV is the wrapped value); anything else goes through the NV and Perl's I_V cast. */
static long long perl_sv_iv(PV *v) {
    const char *s = pv_s(v);
    size_t n = pv_len(v);
    size_t i = 0;
    while (i < n && (s[i] == ' ' || s[i] == '\t' || s[i] == '\n' || s[i] == '\r' || s[i] == '\f' || s[i] == '\v')) {
        i += 1;
    }
    bool negative = false;
    if (i < n && (s[i] == '-' || s[i] == '+')) {
        negative = s[i] == '-';
        i += 1;
    }
    size_t digits_start = i;
    uint64_t value = 0;
    bool overflow = false;
    while (i < n && s[i] >= '0' && s[i] <= '9') {
        uint64_t digit = (uint64_t)(s[i] - '0');
        if (value > (UINT64_MAX - digit) / 10) {
            overflow = true;
        } else {
            value = value * 10 + digit;
        }
        i += 1;
    }
    size_t j = i;
    while (j < n && (s[j] == ' ' || s[j] == '\t' || s[j] == '\n' || s[j] == '\r' || s[j] == '\f' || s[j] == '\v')) {
        j += 1;
    }
    bool integer_string = i > digits_start && j == n && !overflow;
    if (integer_string) {
        if (!negative) {
            return (long long)value; /* above IV_MAX: Perl's UV read as an IV */
        }
        if (value <= (uint64_t)INT64_MAX + 1) {
            if (value == (uint64_t)INT64_MAX + 1) {
                return INT64_MIN;
            }
            return -(long long)value;
        }
    }
    double d = pv_num(v);
    /* Perl's I_V */
    if (d < 9223372036854775808.0) {
        if (d < -9223372036854775808.0) {
            return INT64_MIN;
        }
        if (isnan(d)) {
            return 0;
        }
        return (long long)d;
    }
    if (d < 18446744073709551616.0) {
        return (long long)(uint64_t)d;
    }
    if (d > 0) {
        return (long long)UINT64_MAX;
    }
    return 0; /* NaN */
}

/* The text of q{FIELD} as the eval in sort_list reads "...->getSortKey(q{FIELD})": a backslash before a brace or a
 * backslash stands for that character, braces nest, and the q{} must close exactly at the brace after FIELD. Returns NULL
 * when it does not (Perl's eval then fails with a syntax error and gives undef). */
static PV *perl_q_braces(PV *field) {
    const char *s = pv_s(field);
    size_t n = pv_len(field);
    BStr out = {0};
    int depth = 1;
    size_t i = 0;
    /* the text the parser sees is FIELD followed by "})" */
    while (true) {
        char c = '}';
        if (i < n) {
            c = s[i];
        } else if (i > n) {
            bstr_free(&out);
            return NULL; /* runs past the brace after FIELD: no terminator */
        }
        if (c == '\\') {
            char next = '}';
            if (i + 1 < n) {
                next = s[i + 1];
            } else if (i + 1 > n) {
                bstr_free(&out);
                return NULL;
            }
            if (i + 1 == n) {
                /* the backslash escapes the closing brace, and ")" follows: no terminator */
                bstr_free(&out);
                return NULL;
            }
            if (next == '{' || next == '}' || next == '\\') {
                bstr_addc(&out, next);
            } else {
                bstr_addc(&out, '\\');
                bstr_addc(&out, next);
            }
            i += 2;
            continue;
        }
        if (c == '}') {
            depth -= 1;
            if (depth == 0) {
                if (i != n) {
                    bstr_free(&out);
                    return NULL; /* closes inside FIELD: what follows is a syntax error */
                }
                PV *result = pv_strn(bstr_cstr(&out), out.length);
                bstr_free(&out);
                return result;
            }
        } else if (c == '{') {
            depth += 1;
        }
        if (i == n) {
            /* the brace after FIELD did not close the q{}: it runs on through ")" and finds no terminator */
            bstr_free(&out);
            return NULL;
        }
        bstr_addc(&out, c);
        i += 1;
    }
}

/* One sorting set's collation, as sort_list builds the code string of its collator. */
typedef struct {
    PV *new_locale;     /* Biber::UCollate->new($sl, %collopts) for this field, or NULL for the list's collator */
    PV *level;          /* ->change(level => ...), or NULL when not given */
    PV *ubl;            /* ->change(upper_before_lower => ...), or NULL when not given */
    PV *code;           /* the code string ($cobj . $fc): the cache key prefix */
} SortColl;

typedef struct {
    size_t nkeys;
    bool *is_int;
    bool *descending;
    long long *ints;    /* [item * nkeys + field] */
    PV **strs;          /* [item * nkeys + field] */
} SortKeys;

/* Sort::Key's multikey comparison: field by field, 'str' with sv_cmp (bytes) and 'int' with <=>, '-' reversed. */
static int multikey_compare(const SortKeys *k, size_t a, size_t b) {
    for (size_t f = 0; f < k->nkeys; ++f) {
        int r = 0;
        if (k->is_int[f]) {
            long long x = k->ints[a * k->nkeys + f];
            long long y = k->ints[b * k->nkeys + f];
            if (x < y) {
                r = -1;
            } else if (x > y) {
                r = 1;
            }
        } else {
            r = pv_cmp_str(k->strs[a * k->nkeys + f], k->strs[b * k->nkeys + f], NULL);
            if (r < 0) {
                r = -1;
            } else if (r > 0) {
                r = 1;
            }
        }
        if (k->descending[f]) {
            r = -r;
        }
        if (r != 0) {
            return r;
        }
    }
    return 0;
}

/* Perl's sortsv is a stable merge sort, so ties keep the input order (0..$#keys); any stable sort gives the same order. */
static void stable_sort_indices(size_t *items, size_t count, const SortKeys *k) {
    if (count < 2) {
        return;
    }
    size_t *scratch = xmalloc(count * sizeof *scratch);
    for (size_t width = 1; width < count; width *= 2) {
        for (size_t lo = 0; lo < count; lo += 2 * width) {
            size_t mid = lo + width;
            if (mid > count) {
                mid = count;
            }
            size_t hi = lo + 2 * width;
            if (hi > count) {
                hi = count;
            }
            size_t i = lo;
            size_t j = mid;
            size_t o = lo;
            while (i < mid && j < hi) {
                if (multikey_compare(k, items[j], items[i]) < 0) {
                    scratch[o] = items[j];
                    j += 1;
                } else {
                    scratch[o] = items[i];
                    i += 1;
                }
                o += 1;
            }
            while (i < mid) {
                scratch[o] = items[i];
                i += 1;
                o += 1;
            }
            while (j < hi) {
                scratch[o] = items[j];
                j += 1;
                o += 1;
            }
        }
        memcpy(items, scratch, count * sizeof *items);
    }
    free(scratch);
}

void bb_sort_list(PV *self, PV *dlist) {
    (void)self;
    PV *sortingtemplate = bdl_get_sortingtemplate(dlist);
    PV *lsds = bdl_get_sortdataschema(dlist);
    PV *keys = pv_array_copy(as_array(bdl_get_keys(dlist)));
    PV *lstn = bdl_get_sortingtemplatename(dlist);
    PV *ltype = bdl_get_type(dlist);
    PV *lname = bdl_get_name(dlist);
    PV *tlocale = pv_get(sortingtemplate, "locale");
    if (!pv_true(tlocale)) {
        tlocale = bcfg_getblxoption(NULL, K("sortlocale"), NULL, NULL);
    }
    PV *llocale = butil_locale2bcp47(tlocale);

    /* Set up locale. Order of priority is: the Biber sortlocale option, the sorting template's locale, the global biblatex
     * sortlocale option */
    PV *thislocale = bcfg_getoption(K("sortlocale"));
    if (!pv_true(thislocale)) {
        thislocale = llocale;
    }

    if (pv_true(bcfg_getoption(K("fastsort")))) {
        biber_warn(K("fastsort option no longer required/supported, defaulting to UCA"), NULL);
    }

    /* The option's own hash: Biber's changes below stay in the configuration, as in Perl */
    PV *collopts = bcfg_getoption(K("collate_options"));
    if (!pv_is_hash(collopts)) {
        pl_die("Biber.pm:4296", "Can't use an undefined value as a HASH reference");
    }

    /* UCA level 2 if case insensitive sorting is requested */
    if (!pv_true(bcfg_getoption(K("sortcase")))) {
        pv_set(collopts, "level", K("2"));
    }

    /* Add upper_before_lower option */
    pv_set(collopts, "upper_before_lower", bcfg_getoption(K("sortupper")));

    /* Create collation object */
    PV *collator = pl_ucollate_new(thislocale, collopts);

    pl_info("Biber.pm:4307", "Sorting list '%s' of type '%s' with template '%s' and locale '%s'", pv_s(lname), pv_s(ltype),
            pv_s(lstn), pv_s(thislocale));

    /* Log if U::C::L currently has no tailoring for used locale */
    if (pv_eq(pl_ucollate_getlocale(collator), "default")) {
        pl_info("Biber.pm:4314", "No sort tailoring available for locale '%s'", pv_s(thislocale));
    }

    /* Instantiate Sort::Key sorter with correct data schema */
    PV *schema = deref_array(lsds, "Biber.pm:4321");
    size_t nkeys = pv_count(schema);
    if (nkeys == 0) {
        pl_die("Biber.pm:4321", "too few keys");
    }
    SortKeys sk = {0};
    sk.nkeys = nkeys;
    sk.is_int = xmalloc(nkeys * sizeof *sk.is_int);
    sk.descending = xmalloc(nkeys * sizeof *sk.descending);
    for (size_t f = 0; f < nkeys; ++f) {
        PV *spec = pv_get(pv_at(schema, f), "spec");
        const char *t = pv_s(spec);
        bool desc = false;
        if (t[0] == '-' || t[0] == '+') {
            desc = t[0] == '-';
            t += 1;
        }
        if (strcmp(t, "str") == 0 || strcmp(t, "string") == 0) {
            sk.is_int[f] = false;
        } else if (strcmp(t, "int") == 0 || strcmp(t, "integer") == 0) {
            sk.is_int[f] = true;
        } else {
            free(sk.is_int);
            free(sk.descending);
            pl_die("Biber.pm:4321", "unknown key type '%s'", t);
        }
        sk.descending[f] = desc;
    }

    /* Construct data needed for sort key extractor */
    PV *tspec = as_array(pv_get(sortingtemplate, "spec"));
    size_t nsets = pv_count(tspec);
    SortColl *colls = xmalloc((nsets + 1) * sizeof *colls);
    for (size_t si = 0; si < nsets; ++si) {
        PV *sortset = pv_at(tspec, si);
        PV *s0 = pv_at(sortset, 0);
        if (!pv_defined(s0) && pv_is_array(sortset)) {
            s0 = pv_hash(); /* $sortset->[0]{locale} autovivifies */
            pv_set_at(sortset, 0, s0);
        }
        SortColl *c = &colls[si];
        c->new_locale = NULL;
        c->level = NULL;
        c->ubl = NULL;

        /* Re-instantiate collation object if a different locale is required for this sort item */
        BStr code = {0};
        PV *sl = butil_locale2bcp47(pv_get(s0, "locale"));
        if (pv_defined(sl) && !pl_eq(sl, thislocale)) {
            c->new_locale = sl;
            /* Perl's string also lists %collopts, which is the same for every field of this list */
            bstr_adds(&code, "Biber::UCollate->new('");
            bstr_add(&code, pv_s(sl), pv_len(sl));
            bstr_adds(&code, "',...)");
        } else {
            bstr_adds(&code, "$Collator");
        }

        /* If the case or upper option on a field is not the global default set it locally on the $Collator */
        bool any_fc = false;
        BStr fc = {0};
        PV *sc = pv_get(s0, "sortcase");
        if (pv_defined(sc) && pv_num(sc) != pv_num(bcfg_getoption(K("sortcase")))) {
            if (pv_true(sc)) {
                c->level = K("4");
                bstr_adds(&fc, "level => 4");
            } else {
                c->level = K("2");
                bstr_adds(&fc, "level => 2");
            }
            any_fc = true;
        }
        PV *su = pv_get(s0, "sortupper");
        if (pv_defined(su) && pv_num(su) != pv_num(bcfg_getoption(K("sortupper")))) {
            if (any_fc) {
                bstr_addc(&fc, ',');
            }
            if (pv_true(su)) {
                c->ubl = K("1");
                bstr_adds(&fc, "upper_before_lower => 1");
            } else {
                c->ubl = K("0");
                bstr_adds(&fc, "upper_before_lower => 0");
            }
            any_fc = true;
        }

        if (any_fc) {
            /* This field has custom collation options */
            bstr_adds(&code, "->change(");
            bstr_add(&code, bstr_cstr(&fc), fc.length);
            bstr_adds(&code, ")");
        } else {
            /* Reset collation options to global defaults if there are no field options (->change modifies the object) */
            PV *level = pv_get(collopts, "level");
            PV *ubl = pv_get(collopts, "upper_before_lower");
            c->level = level;
            c->ubl = ubl;
            bstr_adds(&code, "->change(level => ");
            bstr_add(&code, pv_s(level), pv_len(level));
            bstr_adds(&code, " ,upper_before_lower => ");
            bstr_add(&code, pv_s(ubl), pv_len(ubl));
            bstr_adds(&code, ")");
        }
        bstr_free(&fc);
        c->code = pv_strn(bstr_cstr(&code), code.length);
        bstr_free(&code);
    }

    /* The sort key extractor, called on each key in order, field by field. Unicode::Collate keys are cached by the code
     * string of the call (collator and field), as Biber does; a cache hit skips the ->change() call, so the collator's state
     * follows exactly the calls Biber makes. */
    size_t count = pv_count(keys);
    sk.ints = xmalloc((count * nkeys + 1) * sizeof *sk.ints);
    sk.strs = xmalloc((count * nkeys + 1) * sizeof *sk.strs);
    PV *cache = pv_hash();
    for (size_t item = 0; item < count; ++item) {
        PV *key = pv_at(keys, item);
        PV *fields = as_array(pv_at(bdl_get_sortdata_for_key(dlist, key), 1));
        size_t nfields = pv_count(fields);
        if (nfields != nkeys) {
            free(sk.is_int);
            free(sk.descending);
            free(sk.ints);
            free(sk.strs);
            free(colls);
            pl_die("Biber.pm:4409", "wrong number of results returned from multikey generation sub (%zu expected, %zu returned)",
                   nkeys, nfields);
        }
        for (size_t i = 0; i < nfields; ++i) {
            PV *sortfield = pv_at(fields, i);
            size_t slot = item * nkeys + i;
            sk.ints[slot] = 0;
            sk.strs[slot] = K("");
            /* Resolve real zeros back again */
            if (pv_true(pv_get(pv_at(schema, i), "int"))) {
                /* normalise all strings to a large int so that they sort after real ints as a fallback */
                if (pv_looks_like_number(sortfield)) {
                    sk.ints[slot] = perl_sv_iv(sortfield);
                } else {
                    sk.ints[slot] = 2000000000;
                }
                continue;
            }
            if (i >= nsets) {
                /* no collator code for this field: Perl's eval of "->getSortKey(...)" fails, giving undef */
                continue;
            }
            SortColl *c = &colls[i];
            BStr ck = {0};
            bstr_add(&ck, pv_s(c->code), pv_len(c->code));
            bstr_adds(&ck, "->getSortKey(q{");
            bstr_add(&ck, pv_s(sortfield), pv_len(sortfield));
            bstr_adds(&ck, "})");
            PV *cached = pv_getn(cache, bstr_cstr(&ck), ck.length);
            if (pv_true(cached)) {
                sk.strs[slot] = cached;
                bstr_free(&ck);
                continue;
            }
            PV *text = perl_q_braces(sortfield);
            PV *sortkey = pv_undef();
            if (text != NULL) {
                PV *coll = collator;
                if (c->new_locale != NULL) {
                    coll = pl_ucollate_new(c->new_locale, collopts);
                }
                pl_ucollate_change(coll, c->level, c->ubl);
                sortkey = pl_ucollate_sort_key(coll, text);
            }
            if (pv_true(sortkey)) {
                pv_setn(cache, bstr_cstr(&ck), ck.length, sortkey);
                sk.strs[slot] = sortkey;
            }
            /* an undef key (a failed eval) compares as "" */
            bstr_free(&ck);
        }
    }

    size_t *order = xmalloc((count + 1) * sizeof *order);
    for (size_t i = 0; i < count; ++i) {
        order[i] = i;
    }
    stable_sort_indices(order, count, &sk);

    PV *sorted = pv_array();
    for (size_t i = 0; i < count; ++i) {
        pv_push(sorted, pv_at(keys, order[i]));
    }
    free(order);
    free(sk.is_int);
    free(sk.descending);
    free(sk.ints);
    free(sk.strs);
    free(colls);

    bdl_set_keys(dlist, sorted);
}

/* ---- preprocess_options ---- */

static bool is_compiled_pattern(PV *v) {
    size_t n = pv_count(bb_compiled_patterns);
    for (size_t i = 0; i < n; ++i) {
        if (pv_at(bb_compiled_patterns, i) == v) {
            return true;
        }
    }
    return false;
}

static void compile_option_patterns(const char *option) {
    PV *opts = bcfg_getoption(pv_str(option));
    if (!pv_true(opts)) {
        return;
    }
    PV *list = deref_array(opts, "Biber.pm:4434");
    for (size_t i = 0; i < pv_count(list); ++i) {
        PV *opt = pv_at(list, i);
        PV *re = pv_get(opt, "value");
        if (is_compiled_pattern(re)) {
            continue; /* qr/$qr/ is the same pattern */
        }
        /* qr/$re/ compiles now: a bad pattern is an error here, as in Perl */
        pl_match_pv(K(""), re, "");
        PV *compiled = pv_fmt("(?^:%s)", pv_s(re));
        if (bb_compiled_patterns == NULL) {
            bb_compiled_patterns = pv_array();
        }
        pv_push(bb_compiled_patterns, compiled);
        pv_set(opt, "value", compiled);
    }
}

void bb_preprocess_options(PV *self) {
    (void)self;
    compile_option_patterns("nosort");
    compile_option_patterns("nonamestring");
    compile_option_patterns("nolabel");
    compile_option_patterns("noinit");
}

/* ---- fetch_data, get_dependents, remove_undef_dependent ---- */

/* The input module for a data source, as Biber's `eval "require Biber::Input::$type::$datatype"` finds it: only
 * file/bibtex is ported; file/biblatexml exists in Biber 2.21 but not here (an explicit error); anything else is Biber's
 * error. */
static void require_input_package(PV *type, PV *datatype, bool fetch_message) {
    if (pv_eq(type, "file") && pv_eq(datatype, "bibtex")) {
        return;
    }
    if (pv_eq(type, "file") && pv_eq(datatype, "biblatexml")) {
        pl_not_implemented("biblatexml data sources");
    }
    PV *package = pv_fmt("Biber::Input::%s::%s", pv_s(type), pv_s(datatype));
    if (fetch_message) {
        /* The packages in Biber 2.21's Biber/Input, as its glob lists them */
        biber_error(pv_fmt("Error loading data source package '%s' for '%s' '%s' datasource. Valid type/datatypes are: "
                           "file/biblatexml,file/bibtex",
                           pv_s(package), pv_s(datatype), pv_s(type)),
                    false);
    } else {
        biber_error(pv_fmt("Error loading data source package '%s': Can't locate Biber/Input/%s/%s.pm in @INC",
                           pv_s(package), pv_s(type), pv_s(datatype)),
                    false);
    }
    /* With nodieonerror Biber goes on and calls the missing package's extract_entries */
    pl_die("Biber.pm:4681", "Undefined subroutine &%s::extract_entries called", pv_s(package));
}

void bb_fetch_data(PV *self) {
    PV *secnum = NULL;
    PV *section = current_section(self, &secnum);

    if (tool_mode()) {
        pl_not_implemented("Biber's tool mode (--tool)");
    }

    /* Only looking for static keys, dynamic key entries are not in any datasource ... */
    PV *citekeys = pv_array_copy(as_array(bsec_get_static_citekeys(section)));

    /* Clear all T::B macro definitions between sections if asked as T::B never clears these */
    if (pv_true(bcfg_getoption(K("clrmacros")))) {
        tbe_delete_all_macros();
    }

    /* (Re-)define the old BibTeX month macros to what biblatex wants unless user stops this. Perl: hash order (keys
     * %MONTHS); each macro is set on its own, so the order does not matter. */
    if (!pv_true(bcfg_getoption(K("nostdmacros")))) {
        for (size_t i = 0; i < pv_keys_count(bconst_MONTHS); ++i) {
            PV *mon = pv_strn(pv_key_at(bconst_MONTHS, i), bconst_MONTHS->u.hash.pairs[i].key_length);
            tbe_delete_macro(mon);
            tbe_add_macro_text(mon, pv_value_at(bconst_MONTHS, i));
        }
    }

    /* First we look for the directly cited keys in each datasource */
    PV *remaining_keys = citekeys;

    /* Process datasource globs */
    PV *ds = NULL;
    PV *sources = deref_array(bsec_get_datasources(section), "Biber.pm:4607");
    for (size_t i = 0; i < pv_count(sources); ++i) {
        PV *datasource = pv_at(sources, i);
        if (!pv_eq(pv_get(datasource, "type"), "file")) {
            if (ds == NULL) {
                ds = pv_array();
            }
            pv_push(ds, datasource);
        }
        PV *globbed = as_array(butil_glob_data_file(pv_get(datasource, "name"), pv_get(datasource, "glob")));
        for (size_t g = 0; g < pv_count(globbed); ++g) {
            PV *entry = pv_hash();
            pv_set(entry, "type", pv_get(datasource, "type"));
            pv_set(entry, "name", pv_at(globbed, g));
            pv_set(entry, "datatype", pv_get(datasource, "datatype"));
            pv_set(entry, "encoding", pv_get(datasource, "encoding"));
            if (ds == NULL) {
                ds = pv_array();
            }
            pv_push(ds, entry);
        }
    }
    if (ds == NULL) {
        ds = pv_undef();
    }
    bsec_set_datasources(section, ds);

    /* Now actually fetch data with expanded list of data sources */
    sources = deref_array(bsec_get_datasources(section), "Biber.pm:4621");
    for (size_t i = 0; i < pv_count(sources); ++i) {
        /* shortcut if we have found all the keys now */
        if (!(pv_count(remaining_keys) > 0 || pv_true(bsec_is_allkeys(section)))) {
            break;
        }
        PV *datasource = pv_at(sources, i);
        PV *type = pv_get(datasource, "type");
        PV *name = pv_get(datasource, "name");
        PV *encoding = pv_get(datasource, "encoding");
        PV *datatype = pv_get(datasource, "datatype");
        if (pv_eq(datatype, "biblatexml")) {
            pl_not_implemented("biblatexml data sources");
        }
        require_input_package(type, datatype, true);

        pl_info("Biber.pm:4678", "Looking for %s %s '%s' for section %s", pv_s(datatype), pv_s(type), pv_s(name),
                pv_s(secnum));

        remaining_keys = as_array(bin_extract_entries(butil_locate_data_file(name), encoding, remaining_keys));
    }

    /* error reporting */
    for (size_t i = 0; i < pv_count(remaining_keys); ++i) {
        PV *citekey = pv_at(remaining_keys, i);
        biber_warn(pv_fmt("I didn't find a database entry for '%s' (section %s)", pv_s(citekey), pv_s(secnum)), NULL);
        bsec_del_citekey(section, citekey);
        bsec_add_undef_citekey(section, citekey);
    }

    /* dependent key list generation */
    bb_get_dependents(self, pv_array_copy(as_array(bsec_get_citekeys(section))), NULL, NULL);
}

/* One level of Biber's get_dependents: the dependents of `keys` that still have to be found, with `keyswithdeps` updated.
 * Returns the new dependents found (the keys to recurse with); `missing` gets the keys not found. */
static PV *dependents_level(PV *self, PV *keys, PV *keyswithdeps, PV *missing) {
    PV *section = current_section(self, NULL);
    PV *new_deps = pv_array();

    for (size_t ki = 0; ki < pv_count(keys); ++ki) {
        PV *citekey = pv_at(keys, ki);
        /* aliases need resolving here and are treated as dependents */
        PV *real = bsec_get_citekey_alias(section, citekey);
        if (pv_true(real)) {
            pv_push(new_deps, real);
            push_unless_first(keyswithdeps, real);
            continue;
        }
        /* Dynamic sets don't exist yet but their members do */
        PV *dmems = as_array(bsec_get_dynamic_set(section, citekey));
        if (pv_count(dmems) > 0) {
            /* skip looking for dependent if it's already there */
            for (size_t i = 0; i < pv_count(dmems); ++i) {
                PV *dm = pv_at(dmems, i);
                if (!pv_true(bsec_bibentry(section, dm))) {
                    pv_push(new_deps, dm);
                    push_unless_first(keyswithdeps, citekey);
                }
            }
            continue;
        }

        /* This must exist for all but dynamic sets */
        PV *be = bsec_bibentry(section, citekey);
        if (!pv_defined(be)) {
            pl_die("Biber.pm:4754", "Can't call method \"get_field\" on an undefined value");
        }

        /* xdata */
        PV *xdata = bent_get_xdata_refs(be);
        if (pv_true(xdata)) {
            for (size_t i = 0; i < pv_count(xdata); ++i) {
                PV *xdatum = pv_at(xdata, i);
                PV *xentries = as_array(pv_get(xdatum, "xdataentries"));
                for (size_t j = 0; j < pv_count(xentries); ++j) {
                    PV *xdref = pv_at(xentries, j);
                    /* skip looking for dependent if it's already there (loop suppression) */
                    if (!pv_true(bsec_bibentry(section, xdref))) {
                        pv_push(new_deps, xdref);
                    }
                    push_unless_first(keyswithdeps, citekey);
                }
            }
        }

        /* xrefs */
        PV *refkey = bent_get_field(be, K("xref"));
        if (pv_true(refkey)) {
            if (!pv_true(bsec_bibentry(section, refkey))) {
                pv_push(new_deps, refkey);
            }
            push_unless_first(keyswithdeps, citekey);
        }

        /* crossrefs */
        refkey = bent_get_field(be, K("crossref"));
        if (pv_true(refkey)) {
            if (!pv_true(bsec_bibentry(section, refkey))) {
                pv_push(new_deps, refkey);
            }
            push_unless_first(keyswithdeps, citekey);
        }

        /* static sets */
        if (pv_eq(bent_get_field(be, K("entrytype")), "set")) {
            PV *smems = as_array(bent_get_field(be, K("entryset")));
            for (size_t i = 0; i < pv_count(smems); ++i) {
                PV *sm = pv_at(smems, i);
                if (!pv_true(bsec_has_citekey(section, sm))) {
                    pv_push(new_deps, sm);
                    push_unless_first(keyswithdeps, citekey);
                }
            }
        }

        /* Related entries */
        PV *relkeys = bent_get_field(be, K("related"));
        if (pv_true(relkeys)) {
            for (size_t i = 0; i < pv_count(relkeys); ++i) {
                PV *rm = pv_at(relkeys, i);
                if (!(pv_true(bsec_has_citekey(section, rm)) || pv_true(bsec_is_related(section, rm)))) {
                    /* record that $rm is used as a related entry key */
                    bsec_add_related(section, rm);
                    pv_push(new_deps, rm);
                }
                push_unless_first(keyswithdeps, citekey);
            }
        }
    }

    /* Remove repeated keys which are dependents of more than one entry */
    new_deps = uniq(new_deps);

    if (pv_count(new_deps) > 0) {
        /* No need to go back to the datasource if allkeys, just see if the keys are in section */
        if (pv_true(bsec_is_allkeys(section))) {
            for (size_t i = 0; i < pv_count(new_deps); ++i) {
                PV *dk = pv_at(new_deps, i);
                if (!pv_true(bsec_has_citekey(section, dk))) {
                    pv_push(missing, dk);
                }
            }
        } else {
            /* $missing->@* = $new_deps->@* */
            while (pv_count(missing) > 0) {
                pv_pop(missing);
            }
            for (size_t i = 0; i < pv_count(new_deps); ++i) {
                pv_push(missing, pv_at(new_deps, i));
            }
            PV *sources = deref_array(bsec_get_datasources(section), "Biber.pm:4841");
            for (size_t i = 0; i < pv_count(sources); ++i) {
                /* shortcut if we have found all the keys now */
                if (pv_count(missing) == 0) {
                    break;
                }
                PV *datasource = pv_at(sources, i);
                require_input_package(pv_get(datasource, "type"), pv_get(datasource, "datatype"), false);
                PV *found = as_array(bin_extract_entries(butil_locate_data_file(pv_get(datasource, "name")),
                                                         pv_get(datasource, "encoding"), missing));
                PV *copy = pv_array_copy(found);
                while (pv_count(missing) > 0) {
                    pv_pop(missing);
                }
                for (size_t j = 0; j < pv_count(copy); ++j) {
                    pv_push(missing, pv_at(copy, j));
                }
            }
        }

        for (size_t i = 0; i < pv_count(missing); ++i) {
            /* Remove the missing key from the list to recurse with */
            new_deps = grep_ne(new_deps, pv_at(missing, i));
        }
    }
    return new_deps;
}

void bb_get_dependents(PV *self, PV *keys, PV *keyswithdeps, PV *missing) {
    /* Biber recurses once per level and, after the deeper levels return, removes each level's missing keys from every key
     * flagged as having dependents. The recursion is a loop here: the levels' missing lists are kept and handled deepest
     * first, against the final list of keys with dependents (the deeper levels only ever add to it). */
    PV *kwd = keyswithdeps;
    if (!pv_is_array(kwd)) {
        kwd = pv_array();
    }
    PV *level_missing = pv_array();
    PV *level_keys = as_array(keys);
    PV *first_missing = missing;
    for (int level = 0;; ++level) {
        if (level >= BB_DEPENDENTS_LEVEL_LIMIT) {
            pl_die("Biber.pm:4869", "dependent entries (crossref, xref, xdata, sets, related) nested deeper than %d levels",
                   BB_DEPENDENTS_LEVEL_LIMIT);
        }
        PV *m = NULL;
        if (level == 0 && pv_is_array(first_missing)) {
            m = first_missing;
        } else {
            m = pv_array();
        }
        PV *new_deps = dependents_level(self, level_keys, kwd, m);
        pv_push(level_missing, m);
        /* recurse if there are more things to find */
        if (pv_count(new_deps) == 0) {
            break;
        }
        level_keys = new_deps;
    }

    /* Now remove any missing entries from various places in all entries we have flagged as having dependents */
    for (size_t l = pv_count(level_missing); l > 0; --l) {
        PV *m = pv_at(level_missing, l - 1);
        for (size_t i = 0; i < pv_count(kwd); ++i) {
            for (size_t j = 0; j < pv_count(m); ++j) {
                bb_remove_undef_dependent(self, pv_at(kwd, i), pv_at(m, j));
            }
        }
    }
}

void bb_remove_undef_dependent(PV *self, PV *citekey, PV *missing_key) {
    PV *secnum = NULL;
    PV *section = current_section(self, &secnum);

    /* remove from any dynamic keys */
    PV *dmems = as_array(bsec_get_dynamic_set(section, citekey));
    if (pv_count(dmems) > 0) {
        if (pv_true(first_eq(dmems, missing_key))) {
            bsec_set_dynamic_set(section, citekey, grep_ne(dmems, missing_key));
            biber_warn(pv_fmt("I didn't find a database entry for dynamic set member '%s' - ignoring (section %s)",
                              pv_s(missing_key), pv_s(secnum)),
                       NULL);
        }
        return;
    }

    PV *be = bsec_bibentry(section, citekey);
    bool noremove = pv_true(bcfg_getoption(K("tool_noremove_missing_dependants")));

    /* remove any xrefs */
    PV *xref = bent_get_field(be, K("xref"));
    if (pv_true(xref) && pl_eq(xref, missing_key)) {
        biber_warn(pv_fmt("I didn't find a database entry for xref '%s' in entry '%s' - ignoring (section %s)",
                          pv_s(missing_key), pv_s(citekey), pv_s(secnum)),
                   NULL);
        if (!noremove) {
            bent_del_field(be, K("xref"));
        }
    }

    /* remove any crossrefs */
    PV *crossref = bent_get_field(be, K("crossref"));
    if (pv_true(crossref) && pl_eq(crossref, missing_key)) {
        biber_warn(pv_fmt("I didn't find a database entry for crossref '%s' in entry '%s' - ignoring (section %s)",
                          pv_s(missing_key), pv_s(citekey), pv_s(secnum)),
                   NULL);
        if (!noremove) {
            bent_del_field(be, K("crossref"));
        }
    }

    /* remove xdata */
    PV *xdata = bent_get_field(be, K("xdata"));
    if (pv_true(xdata)) {
        if (pv_true(first_eq(xdata, missing_key))) {
            biber_warn(pv_fmt("I didn't find a database entry for xdata entry '%s' in entry '%s' - ignoring (section %s)",
                              pv_s(missing_key), pv_s(citekey), pv_s(secnum)),
                       NULL);
        }
        if (!noremove) {
            bent_set_datafield(be, K("xdata"), grep_ne(xdata, missing_key));
        }
    }

    /* remove static sets */
    if (pv_eq(bent_get_field(be, K("entrytype")), "set")) {
        PV *smems = as_array(bent_get_field(be, K("entryset")));
        if (pv_true(first_eq(smems, missing_key))) {
            bent_set_datafield(be, K("entryset"), grep_ne(smems, missing_key));
            biber_warn(pv_fmt("I didn't find a database entry for static set member '%s' in entry '%s' - ignoring (section %s)",
                              pv_s(missing_key), pv_s(citekey), pv_s(secnum)),
                       NULL);
        }
    }

    /* remove related entries */
    PV *relkeys = bent_get_field(be, K("related"));
    if (pv_true(relkeys)) {
        if (pv_true(first_eq(relkeys, missing_key))) {
            bent_set_datafield(be, K("related"), grep_ne(relkeys, missing_key));
            /* If no more related entries, remove the other related fields */
            if (pv_count(bent_get_field(be, K("related"))) == 0) {
                bent_del_field(be, K("relatedtype"));
                bent_del_field(be, K("relatedstring"));
            }
            biber_warn(pv_fmt("I didn't find a database entry for related entry '%s' in entry '%s' - ignoring (section %s)",
                              pv_s(missing_key), pv_s(citekey), pv_s(secnum)),
                       NULL);
        }
    }
}

/* ---- _parse_sort ---- */

static int cmp_order(const PV *a, const PV *b, void *context) {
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

PV *bb__parse_sort(PV *root_obj) {
    PV *sorting = NULL;

    PV *sorts = pv_array_copy(deref_array(pv_get(root_obj, "sort"), "Biber.pm:4996"));
    pv_sort(sorts, cmp_order, NULL);
    for (size_t i = 0; i < pv_count(sorts); ++i) {
        PV *sort = pv_at(sorts, i);
        PV *sortingitems = NULL;

        /* Generate sorting pass structures */
        PV *items = pv_array_copy(deref_array(pv_get(sort, "sortitem"), "Biber.pm:5000"));
        pv_sort(items, cmp_order, NULL);
        for (size_t j = 0; j < pv_count(items); ++j) {
            PV *sortitem = pv_at(items, j);
            PV *attributes = pv_hash();
            static const char *const attrs[] = {
                "substring_side", "substring_width", "pad_width", "pad_char", "pad_side", "literal",
            };
            for (size_t a = 0; a < sizeof attrs / sizeof attrs[0]; ++a) {
                PV *v = pv_get(sortitem, attrs[a]);
                if (pv_defined(v)) {
                    pv_set(attributes, attrs[a], v);
                }
            }
            PV *item = pv_hash();
            PV *content = pv_get(sortitem, "content");
            pv_setn(item, pv_s(content), pv_len(content), attributes);
            if (sortingitems == NULL) {
                sortingitems = pv_array();
            }
            pv_push(sortingitems, item);
        }

        /* Only push a sortitem if defined. Also, we only push the sort attributes if there are any sortitems otherwise we
         * end up with a blank sort. $sopts stays undef when no attribute is set. */
        PV *sopts = NULL;
        static const char *const opts[] = {"final", "sort_direction", "sortcase", "sortupper", "locale"};
        for (size_t o = 0; o < sizeof opts / sizeof opts[0]; ++o) {
            PV *v = pv_get(sort, opts[o]);
            if (pv_defined(v)) {
                if (sopts == NULL) {
                    sopts = pv_hash();
                }
                pv_set(sopts, opts[o], v);
            }
        }
        if (sortingitems != NULL) {
            if (sopts == NULL) {
                sopts = pv_undef();
            }
            pv_unshift(sortingitems, sopts);
            if (sorting == NULL) {
                sorting = pv_array();
            }
            pv_push(sorting, sortingitems);
        }
    }

    PV *locale = pv_get(root_obj, "locale");
    if (!pv_true(locale)) {
        locale = bcfg_getblxoption(NULL, K("sortlocale"), NULL, NULL);
    }
    PV *result = pv_hash();
    pv_set(result, "locale", butil_locale2bcp47(locale));
    if (sorting == NULL) {
        sorting = pv_undef();
    }
    pv_set(result, "spec", sorting);
    return result;
}
