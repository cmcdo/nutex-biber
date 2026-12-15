/* nutex-biber, a C port of Biber 2.21 for NuTeX: Artistic License 2.0 (LICENSE), with the notices in NOTICE.
 * Ported from Biber 2.21's lib/Biber/Input/file/bibtex.pm. */
/* Biber::Input::file::bibtex (Biber/Input/file/bibtex.pm of Biber 2.21), over PVs: see biber_input.h.
 *
 * Text::BibTeX::Entry objects are the tbe_ functions of biber_glue.h. Biber's `encode('UTF-8', NFC($x))` at every Text::BibTeX
 * set/get boundary is pl_nfc($x) here (the glue holds Perl character strings). Debug and trace logging is left out, as
 * PORTING.md says. */
#include "biber_core.h"
#include "biber_uni.h"

#include <stdbool.h>
#include <stddef.h>
#include <string.h>

/* state $cache */
static PV *cache;

void bin_init_globals(void) {
    cache = pv_hash();
}

void bin_init_cache(void) {
    cache = pv_hash();
}

/* ---- helpers ---- */

static PV *current_section(void) {
    PV *secnum = bb_get_current_section(bb_MASTER);
    return bsecs_get_section(bb_sections(bb_MASTER), secnum);
}

static PV *nfc(PV *v) {
    if (v == NULL || !pv_defined(v)) {
        return pl_nfc(K(""));
    }
    return pl_nfc(v);
}

/* $h->{k} as a hash, autovivified. */
static PV *vivify_hash(PV *h, const char *k) {
    return pv_vivify(h, k, NULL);
}

/* $h->{k} as an array, autovivified (push $h->{k}->@*). */
static PV *vivify_array(PV *h, const char *k) {
    PV *a = pv_get(h, k);
    if (pv_is_array(a)) {
        return a;
    }
    a = pv_array();
    pv_set(h, k, a);
    return a;
}

/* @$a = grep {$key ne $_} @$a */
static void grep_out(PV *a, PV *key) {
    size_t i = 0;
    while (i < pv_count(a)) {
        if (pl_eq(pv_at(a, i), key)) {
            pv_splice_remove(a, i);
        }
        else {
            i++;
        }
    }
}

/* $h->{map_x}: Perl truth of a step/map value. */
static bool flag(PV *h, const char *k) {
    return pv_true(pv_get(h, k));
}

/* first {fc($_->{content}) eq fc($type)} @$list */
static bool content_fc_in(PV *list, PV *type) {
    PV *ft = pl_fc(type);
    for (size_t i = 0; i < pv_count(list); i++) {
        PV *c = pl_fc(pv_get(pv_at(list, i), "content"));
        if (pl_eq(c, ft)) {
            return true;
        }
    }
    return false;
}

/* first {$_->{content} eq $s} @$list */
static bool content_in(PV *list, PV *s) {
    for (size_t i = 0; i < pv_count(list); i++) {
        if (pl_eq(pv_get(pv_at(list, i), "content"), s)) {
            return true;
        }
    }
    return false;
}

/* $x =~ s/(?<!\\)\$(\d)/$imatches[$1-1]/ge (or \d+ when `multi`): re-instating the captures of an earlier map_match. The
 * split with a capturing pattern gives text, digits, text, ... in order, with Perl's own \d and lookbehind. An index $1-1 below
 * zero counts from the end, as Perl's array subscripts do ($0 is the last capture); undef interpolates as "". */
static PV *reinstate_captures(PV *s, PV *imatches, bool multi) {
    if (s == NULL || !pv_defined(s)) {
        return s;   /* s/// on undef leaves it undef */
    }
    PV *parts = NULL;
    if (multi) {
        parts = pl_split("(?<!\\\\)\\$(\\d+)", "", s, -1);
    }
    else {
        parts = pl_split("(?<!\\\\)\\$(\\d)", "", s, -1);
    }
    BStr out = {0};
    for (size_t i = 0; i < pv_count(parts); i++) {
        PV *p = pv_at(parts, i);
        if (i % 2 == 0) {
            bstr_add(&out, pv_s(p), pv_len(p));
            continue;
        }
        long long index = pv_iv(p) - 1;
        long long count = (long long)pv_count(imatches);
        if (index < 0) {
            index = count + index;
        }
        if (index >= 0 && index < count) {
            PV *v = pv_at(imatches, (size_t)index);
            bstr_add(&out, pv_s(v), pv_len(v));
        }
    }
    PV *r = pv_strn(bstr_cstr(&out), out.length);
    bstr_free(&out);
    return r;
}

/* Remove a trailing "\n" (chomp). */
static PV *chomp(PV *s) {
    size_t n = pv_len(s);
    if (n > 0 && pv_s(s)[n - 1] == '\n') {
        return pv_strn(pv_s(s), n - 1);
    }
    return s;
}

/* ---- extract_entries ---- */

PV *bin_extract_entries(PV *filename, PV *encoding, PV *keys) {
    PV *secnum = bb_get_current_section(bb_MASTER);
    PV *section = bsecs_get_section(bb_sections(bb_MASTER), secnum);
    PV *rkeys = pv_array();
    if (pv_is_array(keys)) {
        rkeys = pv_array_copy(keys);
    }

    /* Check for empty files and files with no macros because they confuse btparse, and for a file that cannot be read in its
     * encoding (the .bib reader makes all three checks, with Biber's messages) */
    if (!tbe_check_file(filename, encoding)) {
        return rkeys;
    }

    /* Get a reference to the correct sourcemap sections, if they exist. Maps are applied in order USER->STYLE->DRIVER */
    PV *smaps = pv_array();
    PV *sourcemap = bcfg_getoption(K("sourcemap"));
    if (pv_defined(sourcemap)) {
        /* User maps, allow multiple \DeclareSourcemap */
        for (size_t i = 0; i < pv_count(sourcemap); i++) {
            PV *m = pv_at(sourcemap, i);
            if (pv_eq(pv_get(m, "datatype"), "bibtex") && pv_eq(pv_get(m, "level"), "user")) {
                pv_push(smaps, m);
            }
        }
        /* Style maps: allow multiple style maps from multiple \DeclareStyleSourcemap */
        for (size_t i = 0; i < pv_count(sourcemap); i++) {
            PV *m = pv_at(sourcemap, i);
            if (pv_eq(pv_get(m, "datatype"), "bibtex") && pv_eq(pv_get(m, "level"), "style")) {
                pv_push(smaps, m);
            }
        }
        /* Driver default maps: the first only */
        for (size_t i = 0; i < pv_count(sourcemap); i++) {
            PV *m = pv_at(sourcemap, i);
            if (pv_eq(pv_get(m, "datatype"), "bibtex") && pv_eq(pv_get(m, "level"), "driver")) {
                pv_push(smaps, m);
                break;
            }
        }
    }

    /* Biber redirects STDERR to a temporary file here to capture libbtparse's messages: discard what came before. */
    (void)tbe_stderr_take();

    /* Increment the number of times each datafile has been referenced */
    PV *counts = vivify_hash(cache, "counts");
    pv_set(counts, pv_s(filename), pv_int(pv_iv(pv_get(counts, pv_s(filename))) + 1));

    /* Don't read the file again if it's already cached */
    PV *data = vivify_hash(cache, "data");
    if (!pv_true(pv_get(data, pv_s(filename)))) {
        bin_cache_data(filename, encoding);
    }

    PV *orig_key_order = vivify_hash(cache, "orig_key_order");

    if (pv_true(bsec_is_allkeys(section))) {
        /* Loop over all entries, creating objects. Perl: hash order (each); here the order of the file. */
        PV *fdata = pv_get(data, pv_s(filename));
        PV *fkeys = pv_keys(fdata);
        for (size_t i = 0; i < pv_count(fkeys); i++) {
            PV *key = pv_at(fkeys, i);
            PV *entry = pv_get(fdata, pv_s(key));

            /* Record a key->datasource name mapping for error reporting */
            bsec_set_keytods(section, key, filename);

            if (!pv_true(bin_create_entry(key, entry, filename, smaps, rkeys))) {
                /* if create entry returns false, remove the key from the cache */
                grep_out(vivify_array(orig_key_order, pv_s(filename)), key);
            }
        }

        /* Loop over all aliases, creating data in section object. Perl: hash order (each). */
        PV *aliases = pv_get(data, "citekey_aliases");
        for (size_t i = 0; i < pv_keys_count(aliases); i++) {
            bsec_set_citekey_alias(section, pv_str(pv_key_at(aliases, i)), pv_value_at(aliases, i));
        }

        /* If allkeys, push all bibdata keys into citekeys, in .bib order */
        bsec_add_citekeys(section, pv_array_copy(vivify_array(orig_key_order, pv_s(filename))));

        /* Special case when allkeys but also some dynamic set entries */
        if (pv_true(bsec_has_dynamic_sets(section))) {
            bsec_add_citekeys(section, bsec_dynamic_set_keys(section));
        }
    }
    else {
        /* loop over all keys we're looking for and create objects */
        for (size_t i = 0; i < pv_count(keys); i++) {
            PV *wanted_key = pv_at(keys, i);

            /* Record a key->datasource name mapping for error reporting */
            bsec_set_keytods(section, wanted_key, filename);

            PV *entry = pv_get(pv_get(data, pv_s(filename)), pv_s(wanted_key));
            PV *rk = pv_get(pv_get(data, "citekey_aliases"), pv_s(wanted_key));
            if (pv_true(entry)) {
                /* Skip creation if it's already been done, for example, via a citekey alias */
                if (!pv_true(bents_entry_exists(bsec_bibentries(section), wanted_key))) {
                    if (!pv_true(bin_create_entry(wanted_key, entry, filename, smaps, rkeys))) {
                        /* if create entry returns false, remove the key from the cache and section */
                        bsec_del_citekey(section, wanted_key);
                        grep_out(vivify_array(orig_key_order, pv_s(filename)), wanted_key);
                        biber_warn(pv_fmt("Entry with key '%s' in section '%s' is cited and found but not created (likely due "
                                          "to sourcemap)", pv_s(wanted_key), pv_s(secnum)), NULL);
                    }
                }
                /* found a key, remove it from the list of keys we want */
                grep_out(rkeys, wanted_key);
            }
            else if (pv_true(rk)) {
                bsec_set_citekey_alias(section, wanted_key, rk);

                /* Make sure there is a real, cited entry for the citekey alias just in case only the alias is cited */
                if (!pv_true(bents_entry_exists(bsec_bibentries(section), rk))) {
                    PV *gentry = pv_get(pv_get(data, "GLOBALDS"), pv_s(rk));
                    if (pv_true(gentry)) {
                        if (!pv_true(bin_create_entry(rk, gentry, filename, smaps, rkeys))) {
                            /* Biber deletes the alias from the citekeys but the real key from the order (sic) */
                            bsec_del_citekey(section, wanted_key);
                            grep_out(vivify_array(orig_key_order, pv_s(filename)), rk);
                            biber_warn(pv_fmt("Entry with key '%s' in section '%s' is cited and found but not created "
                                              "(likely due to sourcemap)", pv_s(rk), pv_s(secnum)), NULL);
                        }
                        if (pv_true(bsec_has_cited_citekey(section, wanted_key))) {
                            PV *one = pv_array();
                            pv_push(one, rk);
                            bsec_add_citekeys(section, one);
                        }
                    }
                }

                /* found an alias key, remove it from the list of keys we want */
                grep_out(rkeys, wanted_key);
            }
            else {
                PV *okey = bsec_has_badcasekey(section, wanted_key);
                if (pv_true(okey)) {
                    biber_warn(pv_fmt("Possible typo (case mismatch) between citation and datasource keys: '%s' and '%s' in "
                                      "file '%s'", pv_s(wanted_key), pv_s(okey), pv_s(filename)), NULL);
                }
            }
        }
    }

    /* Put any Text::BibTeX errors into the biber warnings/errors collections */
    PV *lines = tbe_stderr_take();
    for (size_t i = 0; i < pv_count(lines); i++) {
        PV *line = pv_at(lines, i);
        if (pl_match(line, "overriding\\sexisting\\sdefinition\\sof\\smacro", "")) {
            continue;   /* ignore macro redefs */
        }
        if (pl_match(line, "error:", "")) {
            line = chomp(line);
            /* Both branches of Biber's test for 'skipping to next "@"' give the same error */
            biber_error(pv_fmt("BibTeX subsystem: %s", pv_s(line)), false);
        }
        else if (pl_match(line, "warning:", "")) {
            line = chomp(line);
            biber_warn(pv_fmt("BibTeX subsystem: %s", pv_s(line)), NULL);
        }
    }

    /* Only push the preambles from the file if we haven't seen this data file before and there are some preambles to push */
    PV *preambles = pv_get(pv_get(cache, "preamble"), pv_s(filename));
    if (pv_iv(pv_get(counts, pv_s(filename))) < 2 && pv_count(preambles) > 0) {
        PV *mp = vivify_array(bb_MASTER, "preamble");
        for (size_t i = 0; i < pv_count(preambles); i++) {
            pv_push(mp, pv_at(preambles, i));
        }
    }

    /* Save comments if in tool mode */
    if (pv_true(bcfg_getoption(K("tool")))) {
        pl_not_implemented("biber tool mode (saving the comments of a BibTeX data source)");
    }

    return rkeys;
}

/* ---- create_entry ---- */

/* What a step test says: go on with the step, skip the step (next), or skip the rest of the map (next MAP). */
typedef enum {
    STEP_GO,
    STEP_NEXT,
    STEP_NEXT_MAP
} StepFlow;

/* The skip of a failed test: `next MAP` when the step has map_final, else `next`. */
static StepFlow failed_test(PV *step) {
    if (flag(step, "map_final")) {
        return STEP_NEXT_MAP;
    }
    return STEP_NEXT;
}

typedef struct {
    PV *section;
    PV *secnum;
    PV *key;
    PV *entry;          /* the clone being mapped */
    PV *rkeys;
    PV *newentries;     /* %newentries, in creation order (Perl: hash order) */
    PV *smap;
    PV *map;
    PV *level;
    PV *last_type;
    PV *last_field;
    PV *last_fieldval;
    PV *imatches;       /* @imatches */
} MapState;

/* One step of a map (the body of `foreach my $step ($map->{map_step}->@*)`). Returns STEP_NEXT_MAP for `next MAP`, else
 * STEP_NEXT (the step is done or skipped). Sets *null_entry for map_entry_null (`return 0`). */
static StepFlow map_step(MapState *ms, PV *step, PV *maploop, bool *null_entry) {
    PV *section = ms->section;
    PV *key = ms->key;
    PV *level = ms->level;

    /* entry deletion. Really only useful with allkeys or tool mode */
    if (flag(step, "map_entry_null")) {
        *null_entry = true;
        return STEP_NEXT_MAP;
    }

    /* new entry */
    PV *newkey = butil_maploopreplace(pv_get(step, "map_entry_new"), maploop);
    if (pv_true(newkey)) {
        newkey = reinstate_captures(newkey, ms->imatches, false);

        PV *newentrytype = butil_maploopreplace(pv_get(step, "map_entry_newtype"), maploop);
        if (!pv_true(newentrytype)) {
            biber_warn(pv_fmt("Source mapping (type=%s, key=%s): Missing type for new entry '%s', skipping step ...",
                              pv_s(level), pv_s(key), pv_s(newkey)), NULL);
            return STEP_NEXT;
        }
        PV *newentry = tbe_new();
        tbe_set_metatype(newentry, K("regular"));
        tbe_set_key(newentry, nfc(newkey));
        tbe_set_type(newentry, nfc(newentrytype));

        /* found a new entry key, remove it from the list of keys we want since we have "found" it by creating it */
        grep_out(ms->rkeys, newkey);

        /* Add to the section if explicitly nocited in the map */
        if (flag(step, "map_entry_nocite")) {
            bsec_add_nocite(section, newkey);
            PV *one = pv_array();
            pv_push(one, newkey);
            bsec_add_citekeys(section, one);
        }

        /* Need to add the new key to the section if allkeys is set since all keys are cleared for allkeys sections */
        if (pv_true(bsec_is_allkeys(section))) {
            PV *one = pv_array();
            pv_push(one, newkey);
            bsec_add_citekeys(section, one);
        }
        pv_set(ms->newentries, pv_s(newkey), newentry);
    }

    /* entry clone */
    PV *clonekey = butil_maploopreplace(pv_get(step, "map_entry_clone"), maploop);
    if (pv_true(clonekey)) {
        clonekey = reinstate_captures(clonekey, ms->imatches, false);

        /* found a clone key, remove it from the list of keys we want */
        grep_out(ms->rkeys, clonekey);

        /* Add to the section if explicitly nocited in the map */
        if (flag(step, "map_entry_nocite")) {
            bsec_add_nocite(section, clonekey);
            PV *one = pv_array();
            pv_push(one, clonekey);
            bsec_add_citekeys(section, one);
        }

        if (pv_true(bsec_is_allkeys(section))) {
            PV *one = pv_array();
            pv_push(one, clonekey);
            bsec_add_citekeys(section, one);
        }
        pv_set(ms->newentries, pv_s(clonekey), tbe_clone(ms->entry));
    }

    /* An entry created by map_entry_new or map_entry_clone previously can be the target for field setting options */
    PV *etarget = NULL;
    PV *etargetkey = butil_maploopreplace(pv_get(step, "map_entrytarget"), maploop);
    if (pv_true(etargetkey)) {
        etargetkey = reinstate_captures(etargetkey, ms->imatches, false);
        etarget = pv_get(ms->newentries, pv_s(etargetkey));
        if (!pv_true(etarget)) {
            biber_warn(pv_fmt("Source mapping (type=%s, key=%s): Dynamically created entry target '%s' does not exist "
                              "skipping step ...", pv_s(level), pv_s(key), pv_s(etargetkey)), NULL);
            return STEP_NEXT;
        }
    }
    else {
        /* default is that we operate on the same entry */
        etarget = ms->entry;
        etargetkey = key;
    }

    /* Entrytype map */
    PV *typesource = butil_maploopreplace(pv_get(step, "map_type_source"), maploop);
    if (pv_true(typesource)) {
        typesource = pl_fc(typesource);
        if (!pl_eq(tbe_type(etarget), typesource)) {
            /* Skip the rest of the map if this step doesn't match and match is final, else just this step */
            return failed_test(step);
        }
        /* Change entrytype if requested */
        ms->last_type = tbe_type(etarget);
        PV *t = pl_fc(butil_maploopreplace(pv_get(step, "map_type_target"), maploop));
        tbe_set_type(etarget, nfc(t));
    }

    bool fieldcontinue = false;
    PV *fieldsource = NULL;

    /* Negated source field map */
    PV *nfieldsource = butil_maploopreplace(pv_get(step, "map_notfield"), maploop);
    if (pv_true(nfieldsource)) {
        nfieldsource = pl_fc(nfieldsource);
        if (tbe_exists(etarget, nfieldsource)) {
            return failed_test(step);
        }
        fieldcontinue = true;
    }

    /* \cite{key} or \nocite{key} */
    if (flag(step, "map_entrykey_citedornocited")) {
        if (!pv_true(bsec_is_specificcitekey(section, key))) {
            return failed_test(step);
        }
    }

    /* \cite{key} */
    if (flag(step, "map_entrykey_cited")) {
        if (!pv_true(bsec_is_cite(section, key))) {
            return failed_test(step);
        }
    }

    /* \nocite{key}: if cited, don't want to do the allkeys_nocite check as this overrides */
    if (flag(step, "map_entrykey_nocited")) {
        if (pv_true(bsec_is_cite(section, key)) ||
            (!pv_true(bsec_is_nocite(section, key)) && !pv_true(bsec_is_allkeys_nocite(section)))) {
            return failed_test(step);
        }
    }

    /* \nocite{key} or \nocite{*} */
    if (flag(step, "map_entrykey_allnocited")) {
        if (!pv_true(bsec_is_allkeys_nocite(section))) {
            return failed_test(step);
        }
    }

    /* \nocite{*} */
    if (flag(step, "map_entrykey_starnocited")) {
        if (pv_true(bsec_is_allkeys_nocite(section)) &&
            (pv_true(bsec_is_cite(section, key)) || pv_true(bsec_is_nocite(section, key)))) {
            return failed_test(step);
        }
    }

    /* Field map */
    fieldsource = butil_maploopreplace(pv_get(step, "map_field_source"), maploop);
    if (pv_true(fieldsource)) {
        fieldsource = pl_fc(fieldsource);

        /* key is a pseudo-field. It's guaranteed to exist so just check if that's what's being asked for */
        if (!(pv_eq(fieldsource, "entrykey") || tbe_exists(etarget, fieldsource))) {
            return failed_test(step);
        }
        fieldcontinue = true;
    }

    if (fieldcontinue) {
        /* With only map_notfield, $fieldsource is whatever maploopreplace gave (undef or a false string) */
        ms->last_field = fieldsource;
        if (pv_eq(fieldsource, "entrykey")) {
            ms->last_fieldval = tbe_key(etarget);
        }
        else {
            ms->last_fieldval = tbe_get(etarget, nfc(fieldsource));
        }

        bool negmatch = false;
        /* Negated matches are a normal match with a special flag. Biber stores the pattern in the step's map_match, where
         * it stays for every later entry (sic). */
        PV *nm = pv_get(step, "map_notmatch");
        if (!pv_true(nm)) {
            nm = pv_get(step, "map_notmatchi");
        }
        if (pv_true(nm)) {
            pv_set(step, "map_match", nm);
            negmatch = true;
        }

        bool caseinsensitive = false;
        /* Case insensitive matches are a normal match with a special flag */
        PV *mi = pv_get(step, "map_matchi");
        if (!pv_true(mi)) {
            mi = pv_get(step, "map_notmatchi");
        }
        if (pv_true(mi)) {
            pv_set(step, "map_match", mi);
            caseinsensitive = true;
        }

        bool caseinsensitives = false;
        PV *mis = pv_get(step, "map_matchesi");
        if (pv_true(mis)) {
            pv_set(step, "map_matches", mis);
            caseinsensitives = true;
        }

        PV *msv = pv_get(step, "map_matches");
        if (pv_true(msv)) {
            PV *msa = pl_split("\\s*,\\s*", "", msv, 0);
            PV *rsa = pl_split("\\s*,\\s*", "", pv_get(step, "map_replace"), 0);
            if (pv_count(msa) != pv_count(rsa)) {
                /* "Different number of fixed matches vs replaces": a debug message only */
                return STEP_NEXT;
            }
            for (size_t i = 0; i < pv_count(msa); i++) {
                PV *m = pv_at(msa, i);
                bool hit = false;
                if (caseinsensitives && pl_eq(pl_fc(ms->last_fieldval), pl_fc(m))) {
                    hit = true;
                }
                if (pl_eq(ms->last_fieldval, m)) {
                    hit = true;
                }
                if (hit) {
                    /* The replacement is set as it is, without NFC (as Biber does) */
                    tbe_set(etarget, nfc(fieldsource), pv_at(rsa, i));
                }
            }
        }

        /* map fields to targets */
        PV *m = butil_maploopreplace(pv_get(step, "map_match"), maploop);
        if (pv_true(m)) {
            if (pv_defined(pv_get(step, "map_replace"))) {   /* replace can be null */
                /* Can't modify entrykey */
                if (pv_eq(fieldsource, "entrykey")) {
                    return STEP_NEXT;
                }
                PV *r = butil_maploopreplace(pv_get(step, "map_replace"), maploop);
                PV *ci = K("0");
                if (caseinsensitive) {
                    ci = K("1");
                }
                tbe_set(etarget, nfc(fieldsource), nfc(butil_ireplace(ms->last_fieldval, m, r, ci)));
            }
            else {
                /* Re-instate any unescaped $1 .. $n of an earlier map_match */
                m = reinstate_captures(m, ms->imatches, true);
                PV *neg = K("0");
                if (negmatch) {
                    neg = K("1");
                }
                PV *ci = K("0");
                if (caseinsensitive) {
                    ci = K("1");
                }
                ms->imatches = butil_imatch(ms->last_fieldval, m, neg, ci);
                if (!pv_is_array(ms->imatches)) {
                    ms->imatches = pv_array();
                }
                if (pv_count(ms->imatches) == 0) {
                    return failed_test(step);
                }
            }
        }

        /* Set to a different target if there is one */
        PV *target = butil_maploopreplace(pv_get(step, "map_field_target"), maploop);
        if (pv_true(target)) {
            target = pl_fc(target);
            /* Can't remap entry key pseudo-field */
            if (pv_eq(fieldsource, "entrykey")) {
                return STEP_NEXT;
            }

            if (tbe_exists(etarget, target)) {
                PV *overwrite = pv_get(ms->map, "map_overwrite");
                if (!pv_defined(overwrite)) {
                    overwrite = pv_get(ms->smap, "map_overwrite");
                }
                if (!pv_true(overwrite)) {
                    return STEP_NEXT;
                }
            }
            /* The value comes from $entry, not $etarget (as Biber does) */
            tbe_set(etarget, nfc(target), nfc(tbe_get(ms->entry, nfc(fieldsource))));
            tbe_delete(etarget, fieldsource);
        }
    }

    /* field changes */
    PV *field = butil_maploopreplace(pv_get(step, "map_field_set"), maploop);
    if (pv_true(field)) {
        field = pl_fc(field);
        /* Deal with special tokens */
        if (flag(step, "map_null")) {
            tbe_delete(etarget, field);
        }
        else {
            if (tbe_exists(etarget, field)) {
                PV *overwrite = pv_get(ms->map, "map_overwrite");
                if (!pv_defined(overwrite)) {
                    overwrite = pv_get(ms->smap, "map_overwrite");
                }
                if (!pv_true(overwrite)) {
                    return failed_test(step);
                }
            }

            PV *orig = K("");
            /* If append or appendstrict is set, keep the original value and append the new. */
            if (flag(step, "map_append") || flag(step, "map_appendstrict")) {
                orig = tbe_get(etarget, nfc(field));
                if (!pv_true(orig)) {
                    orig = K("");
                }
            }

            if (flag(step, "map_origentrytype")) {
                if (!pv_true(ms->last_type)) {
                    return STEP_NEXT;
                }
                tbe_set(etarget, nfc(field), nfc(butil_appendstrict_check(step, orig, ms->last_type)));
            }
            else if (flag(step, "map_origfieldval")) {
                if (!pv_true(ms->last_fieldval)) {
                    return STEP_NEXT;
                }
                tbe_set(etarget, nfc(field), nfc(butil_appendstrict_check(step, orig, ms->last_fieldval)));
            }
            else if (flag(step, "map_origfield")) {
                if (!pv_true(ms->last_field)) {
                    return STEP_NEXT;
                }
                tbe_set(etarget, nfc(field), nfc(butil_appendstrict_check(step, orig, ms->last_field)));
            }
            else {
                PV *fv = butil_maploopreplace(pv_get(step, "map_field_value"), maploop);
                /* Re-instate any unescaped $1 .. $9 of an earlier map_match */
                fv = reinstate_captures(fv, ms->imatches, false);
                tbe_set(etarget, nfc(field), nfc(butil_appendstrict_check(step, orig, fv)));
            }
        }
    }
    return STEP_NEXT;
}

PV *bin_create_entry(PV *key, PV *entry, PV *datasource, PV *smaps, PV *rkeys) {
    PV *secnum = bb_get_current_section(bb_MASTER);
    PV *section = bsecs_get_section(bb_sections(bb_MASTER), secnum);
    PV *crret = K("1");

    if (!pv_eq(tbe_metatype(entry), "regular")) {
        return crret;
    }

    MapState ms;
    ms.section = section;
    ms.secnum = secnum;
    ms.key = key;
    ms.rkeys = rkeys;
    ms.newentries = pv_hash();   /* In case we create a new entry in a map */

    /* Work on a clone so that modifications do not propagate to other refsections */
    ms.entry = tbe_clone(entry);

    /* Datasource mapping applied in $smap order (USER->STYLE->DRIVER) */
    for (size_t si = 0; si < pv_count(smaps); si++) {
        PV *smap = pv_at(smaps, si);
        if (!pv_defined(pv_get(smap, "map_overwrite"))) {
            pv_set(smap, "map_overwrite", K("0"));   /* default */
        }
        ms.smap = smap;
        ms.level = pv_get(smap, "level");

        PV *maps = pv_get(smap, "map");
        for (size_t mi = 0; mi < pv_count(maps); mi++) {
            PV *map = pv_at(maps, mi);
            ms.map = map;

            /* Skip if this map element specifies a particular refsection and it is not this one */
            if (pv_exists(map, "refsection")) {
                if (pv_num(secnum) != pv_num(pv_get(map, "refsection"))) {
                    continue;
                }
            }

            /* Check pertype restrictions */
            if (pv_exists(map, "per_type") && !content_fc_in(pv_get(map, "per_type"), tbe_type(ms.entry))) {
                continue;
            }

            /* Check negated pertype restrictions */
            if (pv_exists(map, "per_nottype") && content_fc_in(pv_get(map, "per_nottype"), tbe_type(ms.entry))) {
                continue;
            }

            /* Check per_datasource restrictions (not case insensitively). kpsewhich returns absolute paths: compare the file
             * name only then (File::Spec->splitpath's third part). */
            PV *test_path = datasource;
            if (pv_len(datasource) > 0 && pv_s(datasource)[0] == '/') {
                const char *slash = strrchr(pv_s(datasource), '/');
                test_path = pv_str(slash + 1);
            }
            if (pv_exists(map, "per_datasource") && !content_in(pv_get(map, "per_datasource"), test_path)) {
                continue;
            }

            ms.last_type = tbe_type(ms.entry);   /* defaults to the entrytype unless changed below */
            ms.last_field = pv_undef();
            ms.last_fieldval = pv_undef();
            ms.imatches = pv_array();            /* For persisting parenthetical matches over several steps */

            /* Set up any mapping foreach loop */
            PV *maploops = pv_array();
            pv_push(maploops, K(""));
            PV *foreach = pv_get(map, "map_foreach");
            if (pv_true(foreach)) {
                PV *dslist = pv_get(bconst_DATAFIELD_SETS, pv_s(pl_fc(foreach)));
                PV *felist = NULL;
                if (pv_true(dslist)) {   /* datafield set list */
                    maploops = pv_array_copy(dslist);
                }
                else {
                    /* casefold here as the field name does not come from Text::BibTeX */
                    felist = tbe_get(ms.entry, nfc(pl_fc(foreach)));
                    if (pv_true(felist)) {   /* datafield */
                        maploops = pl_split("\\s*,\\s*", "", felist, 0);
                    }
                    else {   /* explicit CSV */
                        maploops = pl_split("\\s*,\\s*", "", foreach, 0);
                    }
                }
            }

            /* MAP: */
            for (size_t li = 0; li < pv_count(maploops); li++) {
                PV *maploop = pv_at(maploops, li);
                PV *steps = pv_get(map, "map_step");
                for (size_t ti = 0; ti < pv_count(steps); ti++) {
                    bool null_entry = false;
                    StepFlow flow = map_step(&ms, pv_at(steps, ti), maploop, &null_entry);
                    if (null_entry) {
                        return K("0");   /* don't create an entry at all */
                    }
                    if (flow == STEP_NEXT_MAP) {
                        break;
                    }
                }
            }
        }
    }

    crret = bin__create_entry(key, ms.entry);

    /* Need to also instantiate fields in any new entries created by map. Perl: hash order (each %newentries); here the order
     * of creation. */
    for (size_t i = 0; i < pv_keys_count(ms.newentries); i++) {
        (void)bin__create_entry(pv_str(pv_key_at(ms.newentries, i)), pv_value_at(ms.newentries, i));
    }
    return crret;
}

/* ---- _create_entry ---- */

PV *bin__create_entry(PV *k, PV *e) {
    if (!pv_true(e)) {
        return K("1");   /* newentry might be undef */
    }
    PV *secnum = bb_get_current_section(bb_MASTER);
    PV *section = bsecs_get_section(bb_sections(bb_MASTER), secnum);
    PV *ds = bsec_get_keytods(section, k);
    PV *dm = bcfg_get_dm();

    PV *bibentry = bent_new(NULL);

    bent_set_field(bibentry, K("citekey"), k);

    /* Biber saves the entry's text (Text::BibTeX's print_s) as the field 'rawdata', which nothing reads in a .bbl run: left
     * out. */

    PV *entrytype = tbe_type(e);
    bent_set_field(bibentry, K("entrytype"), pl_fc(entrytype));

    /* We put all the fields we find modulo field aliases into the object */
    PV *fields = tbe_fieldlist(e);
    for (size_t i = 0; i < pv_count(fields); i++) {
        PV *f = pv_at(fields, i);
        PV *fc = pl_fc(f);

        /* Process local options as early as possible in order to make them available for things like parsename() */
        if (pv_eq(fc, "options")) {
            PV *value = tbe_get(e, nfc(f));
            PV *srx = bcfg_getoption(K("xsvsep"));
            butil_process_entry_options(k, pl_split_pv(srx, "", value, 0), secnum);
        }

        /* Now run any defined handler */
        if (pv_true(bdm_is_field(dm, fc))) {
            /* Check the Text::BibTeX field in case we have e.g. date = {} (undef ne '' is false too) */
            PV *raw = tbe_get(e, nfc(f));
            if (pv_len(raw) > 0) {
                BinHandler handler = bin__get_handler(fc);
                if (handler == NULL) {
                    pl_die("bibtex.pm:979", "Can't use an undefined value as a subroutine reference (no handler for the "
                           "field '%s')", pv_s(fc));
                }
                PV *v = handler(bibentry, e, f, k);
                if (v != NULL && pv_defined(v)) {
                    if (pv_is_str(v) && pv_eq(v, "BIBER_SKIP_ENTRY")) {
                        return K("0");   /* field data is bad enough to cause entry to be skipped */
                    }
                    bent_set_datafield(bibentry, fc, v);
                }
            }
        }
        else if (pv_true(bcfg_getoption(K("validate_datamodel")))) {
            biber_warn(pv_fmt("Datamodel: %s entry '%s' (%s): Field '%s' invalid in data model - ignoring", pv_s(entrytype),
                              pv_s(k), pv_s(ds), pv_s(f)), bibentry);
        }
    }

    bent_set_field(bibentry, K("datatype"), K("bibtex"));
    bents_add_entry(bsec_bibentries(section), k, bibentry);
    return K("1");
}

/* ---- handlers ---- */

PV *bin__annotation(PV *bibentry, PV *entry, PV *field, PV *key) {
    (void)bibentry;
    PV *fc = pl_fc(field);   /* Casefolded field which is what we need internally */
    PV *value = tbe_get(entry, nfc(field));
    PV *ann = pl_quotemeta(bcfg_getoption(K("annotation_marker")));
    PV *nam = pl_quotemeta(bcfg_getoption(K("named_annotation_marker")));

    /* Get annotation name, "default" if none: $fc =~ s/^(.+$ann)$nam(.+)$/$1/ */
    PV *name = K("default");
    PV *named = pv_fmt("^(.+%s)%s(.+)$", pv_s(ann), pv_s(nam));
    PV *caps = pl_match_captures_pv(fc, named, "");
    if (caps != NULL) {
        name = pv_at(caps, 2);
        fc = pl_subst_pv(fc, named, K("$1"), "", NULL);
    }
    fc = pl_subst_pv(fc, pv_fmt("%s$", pv_s(ann)), K(""), "", NULL);

    PV *parts = pl_split("\\s*;\\s*", "", value, 0);
    for (size_t i = 0; i < pv_count(parts); i++) {
        PV *a = pv_at(parts, i);
        PV *count = pv_undef();
        PV *part = pv_undef();
        PV *annotations = pv_undef();
        PV *m = pl_match_captures(a, "^\\s*(\\d+)?:?([^=]+)?=(.+)", "");
        if (m != NULL) {
            count = pv_at(m, 1);
            part = pv_at(m, 2);
            annotations = pv_at(m, 3);
        }
        /* Is the annotations a literal annotation? */
        PV *literal = K("0");
        PV *lm = pl_match_captures(annotations, "^\\s*\"(.+)\"\\s*$", "");
        if (pv_defined(annotations) && lm != NULL) {
            literal = K("1");
            annotations = pv_at(lm, 1);
        }
        if (pv_true(part)) {
            bann_set_annotation(K("part"), key, fc, name, annotations, literal, count, part);
        }
        else if (pv_true(count)) {
            bann_set_annotation(K("item"), key, fc, name, annotations, literal, count, NULL);
        }
        else {
            bann_set_annotation(K("field"), key, fc, name, annotations, literal, NULL, NULL);
        }
    }
    return pv_undef();
}

/* looks_like_number(Unicode::UCD::num($s)): num gives a number for a string of decimal digits (\p{Nd}) all from the same run of
 * ten, or for a single character with a numeric value; else undef. Deviation: for a single character that is not \p{N} (a Han
 * numeral such as U+4E09, which has a Unicode numeric value) this says "not a number". */
static bool ucd_num_is_number(PV *s) {
    const char *p = pv_s(s);
    size_t n = pv_len(s);
    size_t pos = 0;
    size_t chars = 0;
    uint32_t zero = 0;
    bool all_digits = true;
    uint32_t first = 0;
    while (pos < n) {
        uint32_t cp = bu_decode(p, n, &pos);
        if (chars == 0) {
            first = cp;
        }
        chars++;
        if (!bu_is_digit(cp)) {
            all_digits = false;
            continue;
        }
        /* The zero of its run: the runs of \p{Nd} are blocks of ten consecutive code points */
        uint32_t start = cp;
        while (start > 0 && bu_is_digit(start - 1)) {
            start--;
        }
        uint32_t z = cp - ((cp - start) % 10);
        if (chars == 1) {
            zero = z;
        }
        else if (z != zero) {
            all_digits = false;
        }
    }
    if (chars == 0) {
        return false;
    }
    if (chars == 1) {
        return bu_is_number(first);
    }
    return all_digits;
}

PV *bin__literal(PV *bibentry, PV *entry, PV *field, PV *key) {
    PV *fc = pl_fc(field);   /* Casefolded field which is what we need internally */
    PV *value = tbe_get(entry, nfc(field));

    /* Record any XDATA and skip if we did */
    if (pv_true(bent_add_xdata_ref(bibentry, field, value, NULL))) {
        return value;   /* Return raw xdata */
    }

    /* If we have already split some date fields into literal fields like date -> year/month/day, don't overwrite them */
    if (pv_eq(fc, "year")) {
        if (pv_true(bent_get_datafield(bibentry, K("year")))) {
            return pv_undef();
        }
        if (pv_true(value) && !ucd_num_is_number(value)) {
            biber_warn(pv_fmt("legacy year field '%s' in entry '%s' is not an integer - this will probably not sort properly.",
                              pv_s(value), pv_s(key)), NULL);
        }
    }
    if (pv_eq(fc, "month")) {
        if (pv_true(bent_get_datafield(bibentry, K("month")))) {
            return pv_undef();
        }
        if (pv_true(value) && !ucd_num_is_number(value)) {
            biber_warn(pv_fmt("legacy month field '%s' in entry '%s' is not an integer - this will probably not sort properly.",
                              pv_s(value), pv_s(key)), NULL);
        }
    }

    /* Deal with ISBN options */
    if (pv_eq(fc, "isbn")) {
        PV *isbn = pl_isbn_new(value);

        /* Ignore invalid ISBNs */
        if (!pv_true(isbn) || !pl_isbn_is_valid(isbn)) {
            biber_warn(pv_fmt("ISBN '%s' in entry '%s' is invalid - run biber with '--validate_datamodel' for details.",
                              pv_s(value), pv_s(key)), NULL);
            return value;
        }

        /* Force to a specified format */
        if (pv_true(bcfg_getoption(K("isbn13")))) {
            isbn = pl_isbn_as_isbn13(isbn);
            if (!pv_true(isbn)) {
                pl_die("bibtex.pm:1089", "Can't call method \"isbn\" on an undefined value");
            }
            value = pl_isbn_isbn(isbn);
        }
        else if (pv_true(bcfg_getoption(K("isbn10")))) {
            isbn = pl_isbn_as_isbn10(isbn);
            if (!pv_true(isbn)) {
                /* as_isbn10 of a 979 ISBN is undef, and Perl dies calling ->isbn on it */
                pl_die("bibtex.pm:1093", "Can't call method \"isbn\" on an undefined value");
            }
            value = pl_isbn_isbn(isbn);
        }

        /* Normalise if requested */
        if (pv_true(bcfg_getoption(K("isbn_normalise")))) {
            value = pl_isbn_as_string(isbn);
        }
    }

    /* Try to sanitise months to biblatex requirements */
    if (pv_eq(fc, "month")) {
        return bin__hack_month(value);
    }
    /* Rationalise any BCP47 style langids into babel/polyglossia names */
    if (pv_eq(fc, "langid")) {
        PV *map = pv_get(bconst_LOCALE_MAP_R, pv_s(value));
        if (pv_true(map)) {
            return map;
        }
    }
    return value;
}

PV *bin__uri(PV *bibentry, PV *entry, PV *field, PV *key) {
    (void)key;
    PV *value = tbe_get(entry, nfc(field));
    /* Record any XDATA */
    (void)bent_add_xdata_ref(bibentry, field, value, NULL);
    return value;
}

PV *bin__xsv(PV *bibentry, PV *entry, PV *field, PV *key) {
    (void)key;
    PV *srx = bcfg_getoption(K("xsvsep"));
    PV *value = pl_split_pv(srx, "", tbe_get(entry, nfc(field)), 0);
    /* Record any XDATA */
    (void)bent_add_xdata_ref(bibentry, field, value, NULL);
    return value;
}

PV *bin__verbatim(PV *bibentry, PV *entry, PV *field, PV *key) {
    (void)key;
    PV *value = tbe_get(entry, nfc(field));
    /* Record any XDATA */
    (void)bent_add_xdata_ref(bibentry, field, value, NULL);
    return value;
}

/* Range fields: m-n -> [m, n]; m -> [m, undef]; m- -> [m, '']; -n -> ['', n]; - -> ['', undef] */
PV *bin__range(PV *bibentry, PV *entry, PV *field, PV *key) {
    PV *values_ref = pv_undef();
    PV *value = tbe_get(entry, nfc(field));

    /* Record any XDATA and skip if we did */
    if (pv_true(bent_add_xdata_ref(bibentry, field, value, NULL))) {
        return value;   /* Return raw value */
    }

    PV *values = pl_split("\\s*[;,]\\s*", "", value, 0);
    /* If there is a range sep, then we set the end of the range even if it's null. If no range sep, then the end of the range
     * is undef */
    for (size_t i = 0; i < pv_count(values); i++) {
        PV *v = pv_at(values, i);
        PV *ovalue = v;
        v = pl_subst(v, "~", " ", "g", NULL);   /* Some normalisation for malformed fields */
        /* The first of these that matches gives $1, $2, $3. When none matches, $1 and $2 are those of the last successful
         * match in scope, which are undef here (the s/~/ /g has no groups; earlier matches are in other blocks or subs). */
        PV *caps = pl_match_captures(v, "\\A\\s*(\\P{Pd}+)\\s*\\z", "xms");   /* Simple value without range */
        if (caps == NULL) {
            caps = pl_match_captures(v, "\\A\\s*(\\{[^\\}]+\\}|[^\\p{Pd} ]+)\\s*(\\p{Pd}+)\\s*(\\{[^\\}]+\\}|\\P{Pd}*)\\s*\\z",
                                     "xms");
        }
        if (caps == NULL) {
            caps = pl_match_captures(v, "\\A\\s*(.+)(\\p{Pd}{2,})(.+)\\s*\\z", "xms");   /* M-1--M-4 */
        }
        if (caps == NULL) {
            caps = pl_match_captures(v, "\\A\\s*(.+)(\\p{Pd}+)(.+)\\s*\\z", "xms");   /* blah M-1 */
        }
        PV *start = pv_undef();
        PV *end = pv_undef();
        if (caps != NULL) {
            start = pv_at(caps, 1);
            if (pv_true(pv_at(caps, 2))) {
                end = pv_at(caps, 3);
            }
        }
        if (pv_defined(start)) {
            start = pl_subst(start, "\\A\\{([^\\}]+)\\}\\z", "$1", "", NULL);
        }
        if (pv_true(end)) {
            end = pl_subst(end, "\\A\\{([^\\}]+)\\}\\z", "$1", "", NULL);
        }
        if (!pv_is_array(values_ref)) {
            values_ref = pv_array();
        }
        PV *pair = pv_array();
        if (pv_true(start)) {
            pv_push(pair, start);
            pv_push(pair, end);
        }
        else {
            biber_warn(pv_fmt("Range field '%s' in entry '%s' is malformed, falling back to literal", pv_s(field), pv_s(key)),
                       bibentry);
            pv_push(pair, ovalue);
            pv_push(pair, pv_undef());
        }
        pv_push(values_ref, pair);
    }
    return values_ref;
}

PV *bin__name(PV *bibentry, PV *entry, PV *field, PV *key) {
    PV *fc = pl_fc(field);   /* Casefolded field which is what we need internally */
    PV *section = current_section();
    PV *value = tbe_get(entry, nfc(field));
    PV *xnamesep = bcfg_getoption(K("xnamesep"));
    PV *dm = bcfg_get_dm();

    PV *params = pv_hash();
    pv_set(params, "type", fc);
    PV *names = bnames_new(params);

    PV *tmp = tbe_split_list(value, bcfg_getoption(K("namesep")));

    for (size_t i = 0; i < pv_count(tmp); i++) {
        PV *name = pv_at(tmp, i);

        /* Record any XDATA and skip if we did */
        if (pv_true(bent_add_xdata_ref(bibentry, field, name, pv_int((long long)i)))) {
            /* Add special xdata ref empty name as placeholder */
            PV *xp = pv_hash();
            pv_set(xp, "xdata", name);
            bnames_add_name(names, bename_new(xp));
            continue;
        }

        /* per-namelist options */
        PV *nlm = pl_match_captures_pv(name, pv_fmt("^(\\S+)\\s*%s\\s*(\\S+)?$", pv_s(xnamesep)), "");
        if (nlm != NULL) {
            PV *nlo = pl_lc(pv_at(nlm, 1));
            PV *nlov = pv_at(nlm, 2);
            if (!pv_defined(nlov)) {
                nlov = K("1");   /* bare options are just boolean numerals */
            }
            if (pv_exists(pv_get(bconst_CONFIG_SCOPEOPT_BIBLATEX, "NAMELIST"), pv_s(nlo))) {
                PV *cfopt = pv_get(pv_get(pv_get(bconst_CONFIG_BIBLATEX_OPTIONS, "NAMELIST"), pv_s(nlo)), "INPUT");
                PV *oo = butil_expand_option_input(nlo, nlov, cfopt);
                for (size_t j = 0; j < pv_count(oo); j++) {
                    PV *o = pv_at(oo, j);
                    /* $names->set_<option> */
                    bnames_set_option(names, pv_at(o, 0), pv_at(o, 1));
                }
                continue;
            }
        }

        /* Consecutive "and" causes Text::BibTeX::Name to segfault */
        if (!pv_true(name)) {
            biber_warn(pv_fmt("Name in key '%s' is empty (probably consecutive 'and'): skipping entry '%s'", pv_s(key),
                              pv_s(key)), bibentry);
            bsec_del_citekey(section, key);
            return K("BIBER_SKIP_ENTRY");
        }

        PV *npv = bdm_get_constant_value(dm, K("nameparts"));
        PV *nps = pl_join("|", npv);
        PV *no = NULL;

        /* extended name format */
        if (pl_match_pv(name, pv_fmt("(?:%s)\\s*%s", pv_s(nps), pv_s(xnamesep)), "") &&
            !pv_true(bcfg_getoption(K("noxname")))) {
            /* Skip names that don't parse for some reason */
            no = bin_parsename_x(section, name, fc, key);
            if (!pv_true(no)) {
                continue;
            }
        }
        else {   /* Normal bibtex name format */
            /* Check for malformed names in names which aren't completely escaped */
            if (!pl_match(name, "\\A\\{\\X+\\}\\z", "xms")) {
                /* Too many commas */
                size_t commas = 0;
                for (size_t c = 0; c < pv_len(name); c++) {
                    if (pv_s(name)[c] == ',') {
                        commas++;
                    }
                }
                if (commas > 2) {
                    biber_error(pv_fmt("Name \"%s\" has too many commas, skipping entry '%s'", pv_s(name), pv_s(key)), true);
                    bsec_del_citekey(section, key);
                    return K("BIBER_SKIP_ENTRY");
                }

                /* Consecutive commas cause Text::BibTeX::Name to segfault */
                if (strstr(pv_s(name), ",,") != NULL) {
                    biber_error(pv_fmt("Name \"%s\" is malformed (consecutive commas): skipping entry '%s'", pv_s(name),
                                       pv_s(key)), true);
                    bsec_del_citekey(section, key);
                    return K("BIBER_SKIP_ENTRY");
                }
            }

            /* Skip names that don't parse for some reason */
            no = bin_parsename(section, name, fc);
            if (!pv_true(no)) {
                continue;
            }
        }

        /* Deal with implied "et al" in data source */
        if (pl_eq(pl_lc(bename_get_rawstring(no)), bcfg_getoption(K("others_string")))) {
            bnames_set_morenames(names);
        }
        else {
            bnames_add_name(names, no);
        }
    }

    /* Don't set if there were no valid names due to special errors above */
    if (pv_true(bnames_count(names))) {
        return names;
    }
    return pv_undef();
}

PV *bin__list(PV *bibentry, PV *entry, PV *field, PV *key) {
    (void)key;
    PV *value = tbe_get(entry, nfc(field));
    PV *tmp = tbe_split_list(value, bcfg_getoption(K("listsep")));
    PV *result = pv_array();
    for (size_t i = 0; i < pv_count(tmp); i++) {
        PV *e = pv_at(butil_remove_outer(pv_at(tmp, i)), 1);
        /* Record any XDATA */
        (void)bent_add_xdata_ref(bibentry, field, e, pv_int((long long)i));
        pv_push(result, e);
    }
    return result;
}

PV *bin__urilist(PV *bibentry, PV *entry, PV *field, PV *key) {
    (void)key;
    PV *value = tbe_get(entry, nfc(field));
    PV *tmp = tbe_split_list(value, bcfg_getoption(K("listsep")));
    PV *result = pv_array();
    for (size_t i = 0; i < pv_count(tmp); i++) {
        PV *e = pv_at(tmp, i);
        /* Record any XDATA */
        (void)bent_add_xdata_ref(bibentry, field, e, pv_int((long long)i));
        pv_push(result, e);
    }
    return result;
}

/* ---- cache_data ---- */

void bin_cache_data(PV *filename, PV *encoding) {
    PV *section = current_section();
    const char *fname = pv_s(filename);

    /* Initialise this */
    pv_set(vivify_hash(cache, "preamble"), fname, pv_array());

    /* Convert/decode file and parse it (preprocess_file, parse_decode and Text::BibTeX::File in the glue) */
    PV *entries = tbe_read_file(filename, encoding);

    /* Log that we found a data file */
    pl_info("bibtex.pm:1519", "Found BibTeX data source '%s'", fname);

    PV *data = vivify_hash(cache, "data");
    for (size_t i = 0; i < pv_count(entries); i++) {
        PV *entry = pv_at(entries, i);
        PV *metatype = tbe_metatype(entry);
        if (pv_eq(metatype, "preamble")) {
            pv_push(pv_get(pv_get(cache, "preamble"), fname), tbe_value(entry));
            continue;
        }
        /* Save comments for output in tool mode unless comment stripping is requested */
        if (pv_eq(metatype, "comment")) {
            if (pv_true(bcfg_getoption(K("tool"))) && !pv_true(bcfg_getoption(K("strip_comments")))) {
                pl_not_implemented("biber tool mode (saving the comments of a BibTeX data source)");
            }
            continue;
        }
        /* Record macros so we can output them properly in tool mode */
        if (pv_eq(metatype, "macrodef")) {
            PV *fl = tbe_fieldlist(entry);
            for (size_t j = 0; j < pv_count(fl); j++) {
                PV *f = pv_at(fl, j);
                pv_set(bconst_RSTRINGS, pv_s(tbe_get(entry, f)), f);
            }
            continue;
        }

        /* Ignore misc BibTeX entry types we don't care about */
        if (pv_eq(metatype, "unknown")) {
            continue;
        }

        /* If an entry has no key, ignore it and warn. Deviation: Biber names the temporary UTF-8 copy of the file
         * (<md5>_<pid>.utf8 in its temporary directory); this names the data file. */
        if (!pv_true(tbe_key(entry))) {
            biber_warn(pv_fmt("Invalid or undefined BibTeX entry key in file '%s', skipping ...", fname), NULL);
            continue;
        }

        PV *key = tbe_key(entry);
        PV *aliases = vivify_hash(data, "citekey_aliases");

        /* Check if this key has already been registered as a citekey alias, if so, the key takes priority */
        if (pv_exists(aliases, pv_s(key))) {
            biber_warn(pv_fmt("Citekey alias '%s' is also a real entry key, skipping ...", pv_s(key)), NULL);
            pv_delete(aliases, pv_s(key));
        }

        /* Any secondary keys? */
        PV *ids = tbe_get(entry, K("ids"));
        if (pv_true(ids)) {
            PV *srx = bcfg_getoption(K("xsvsep"));
            PV *idl = pl_split_pv(srx, "", ids, 0);
            for (size_t j = 0; j < pv_count(idl); j++) {
                PV *id = pv_at(idl, j);

                /* Skip aliases which are this very key (deep recursion ...) */
                if (pl_eq(id, key)) {
                    biber_warn(pv_fmt("BAD RECURSION! Entry alias '%s' is identical to the entry key, skipping ...",
                                      pv_s(id)), NULL);
                    continue;
                }

                /* Skip aliases which are also real entry keys */
                if (pv_true(bsec_has_everykey(section, id))) {
                    biber_warn(pv_fmt("Entry alias '%s' is also a real entry key, skipping ...", pv_s(id)), NULL);
                    continue;
                }

                /* Warn on conflicting aliases */
                if (pv_exists(aliases, pv_s(id))) {
                    PV *otherid = pv_get(aliases, pv_s(id));
                    if (!pl_eq(otherid, key)) {
                        biber_warn(pv_fmt("Entry alias '%s' already has an alias '%s', skipping ...", pv_s(id),
                                          pv_s(otherid)), NULL);
                    }
                }
                else {
                    pv_set(aliases, pv_s(id), key);
                }
            }
        }

        /* If we've already seen a case variant, warn */
        PV *okey = bsec_has_badcasekey(section, key);
        if (pv_true(okey)) {
            biber_warn(pv_fmt("Possible typo (case mismatch) between datasource keys: '%s' and '%s' in file '%s'", pv_s(key),
                              pv_s(okey), fname), NULL);
        }

        /* If we've already seen this key in a datasource, ignore it and warn unless user wants duplicates */
        if (pv_true(bsec_has_everykey(section, key)) && !pv_true(bcfg_getoption(K("noskipduplicates")))) {
            biber_warn(pv_fmt("Duplicate entry key: '%s' in file '%s', skipping ...", pv_s(key), fname), NULL);
            continue;
        }
        if (pv_true(bsec_has_everykey(section, key))) {
            biber_warn(pv_fmt("Duplicate entry key: '%s' in file '%s'", pv_s(key), fname), NULL);
        }
        bsec_add_everykey(section, key);

        /* Bad entry */
        if (!tbe_parse_ok(entry)) {
            biber_warn(pv_fmt("Entry %s does not parse correctly", pv_s(key)), NULL);
            continue;
        }

        /* Cache the entry, in this file's cache and the global "all datasources" one */
        pv_set(vivify_hash(data, fname), pv_s(key), entry);
        pv_set(vivify_hash(data, "GLOBALDS"), pv_s(key), entry);
        /* The original .bib entry order, for sorting=none + allkeys */
        pv_push(vivify_array(vivify_hash(cache, "orig_key_order"), fname), key);
    }
}

/* ---- _hack_month, _get_handler ---- */

PV *bin__hack_month(PV *in_month) {
    static const char *const months[12][2] = {
        {"jan", "1"}, {"feb", "2"}, {"mar", "3"}, {"apr", "4"}, {"may", "5"}, {"jun", "6"},
        {"jul", "7"}, {"aug", "8"}, {"sep", "9"}, {"oct", "10"}, {"nov", "11"}, {"dec", "12"}
    };
    PV *m = pl_match_captures(in_month, "\\A\\s*((?:jan|feb|mar|apr|may|jun|jul|aug|sep|oct|nov|dec).*)\\s*\\z", "i");
    if (m == NULL) {
        return in_month;
    }
    PV *abbr = pl_lc(pl_gc_substr(pv_at(m, 1), 0, 3));
    for (size_t i = 0; i < 12; i++) {
        if (pv_eq(abbr, months[i][0])) {
            return pv_str(months[i][1]);
        }
    }
    /* $months{...} of an abbreviation that /i matched but lc does not give (such as "ſep"): undef */
    return pv_undef();
}

BinHandler bin__get_handler(PV *field) {
    PV *ann = pv_get(bconst_CONFIG_META_MARKERS, "annotation");
    PV *nam = pv_get(bconst_CONFIG_META_MARKERS, "namedannotation");
    if (pl_match_pv(field, pv_fmt("%s(?:%s.+)?$", pv_s(ann), pv_s(nam)), "")) {
        return bin__annotation;
    }

    PV *dm = bcfg_get_dm();
    PV *fieldtype = bdm_get_fieldtype(dm, field);
    PV *format = bdm_get_fieldformat(dm, field);
    PV *datatype = bdm_get_datatype(dm, field);
    if (!pv_true(format)) {
        format = K("default");
    }
    const char *ft = pv_s(fieldtype);
    const char *fo = pv_s(format);
    const char *dt = pv_s(datatype);

    if (strcmp(ft, "field") == 0 && strcmp(fo, "default") == 0) {
        if (strcmp(dt, "code") == 0 || strcmp(dt, "datepart") == 0 || strcmp(dt, "entrykey") == 0 ||
            strcmp(dt, "integer") == 0 || strcmp(dt, "key") == 0 || strcmp(dt, "literal") == 0) {
            return bin__literal;
        }
        if (strcmp(dt, "date") == 0) {
            return bin__datetime;
        }
        if (strcmp(dt, "range") == 0) {
            return bin__range;
        }
        if (strcmp(dt, "verbatim") == 0) {
            return bin__verbatim;
        }
        if (strcmp(dt, "uri") == 0) {
            return bin__uri;
        }
        return NULL;
    }
    if (strcmp(ft, "field") == 0 && strcmp(fo, "xsv") == 0) {
        if (strcmp(dt, "entrykey") == 0 || strcmp(dt, "literal") == 0 || strcmp(dt, "keyword") == 0 ||
            strcmp(dt, "option") == 0) {
            return bin__xsv;
        }
        return NULL;
    }
    if (strcmp(ft, "list") == 0 && strcmp(fo, "default") == 0) {
        if (strcmp(dt, "key") == 0 || strcmp(dt, "literal") == 0 || strcmp(dt, "verbatim") == 0) {
            return bin__list;
        }
        if (strcmp(dt, "name") == 0) {
            return bin__name;
        }
        if (strcmp(dt, "uri") == 0) {
            return bin__urilist;
        }
        return NULL;
    }
    return NULL;
}
