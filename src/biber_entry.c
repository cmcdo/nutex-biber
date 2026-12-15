/* nutex-biber, a C port of Biber 2.21 for NuTeX: Artistic License 2.0 (LICENSE), with the notices in NOTICE.
 * Ported from Biber 2.21's lib/Biber/Entry.pm and lib/Biber/Entries.pm. */
/* Biber::Entry (Biber 2.21, lib/Biber/Entry.pm) and Biber::Entries (lib/Biber/Entries.pm), ported over PVs. See
 * biber_entry.h.
 *
 * Entry.pm has no `no autovivification`: reading $self->{datafields}{$key} creates $self->{datafields}. The port does the same
 * (it shows only in notnull).
 *
 * Biber's quirks kept here, each marked where it happens:
 * - clone, set_inherit_from and inherit_from loop over the datamodel's helper list `datefields` with `$df =~ s/date$//`,
 *   which, through foreach's aliasing, rewrites the helper list itself ("origdate" becomes "orig"). The Output's bbl writer
 *   does the same. The port rewrites the list too.
 * - clone's list of derived date fields names 'yeardivision' twice and not 'endyeardivision'.
 * - datafields/derivedfields/fields sort under `use locale` (strcoll in the user's LC_COLLATE). Field names are ASCII lower
 *   case letters and digits, which sort the same in every glibc locale as bytewise, so the port sorts bytewise.
 *
 * Perl hash order: clone copies datafields with `each` (the copy's key order does not matter: every iteration over fields is
 * sorted); Biber::Entries::entries returns `values`, here in the order the entries were added. */
#include "biber_core.h"

#include <stdbool.h>
#include <stddef.h>
#include <string.h>

/* Recursion limits where Biber recurses on data (it has loop guards but no depth limit). */
enum {
    ENTRY_RECURSION_LIMIT = 2000
};

static int relclone_depth = 0;
static int resolve_xdata_depth = 0;
static int inherit_from_depth = 0;

void bent_init_globals(void) {
    relclone_depth = 0;
    resolve_xdata_depth = 0;
    inherit_from_depth = 0;
}

/* ---- small Perl helpers ---- */

static PV *perl_bool(bool b) {
    if (b) {
        return K("1");
    }
    return K("0");
}

static PV *hget(const PV *hash, const PV *key) {
    return pv_getn(hash, pv_s(key), pv_len(key));
}

static void hset(PV *hash, const PV *key, PV *value) {
    pv_setn(hash, pv_s(key), pv_len(key), value);
}

static bool hexists(const PV *hash, const PV *key) {
    return pv_existsn(hash, pv_s(key), pv_len(key));
}

static void hdelete(PV *hash, const PV *key) {
    if (!pv_is_hash(hash)) {
        return;
    }
    pv_delete(hash, pv_s(key));
}

/* $self->{$name}, made a hash when it is not one (autovivification). */
static PV *viv_hash(PV *hash, const char *name) {
    PV *next = pv_get(hash, name);
    if (!pv_is_hash(next)) {
        next = pv_hash();
        pv_set(hash, name, next);
    }
    return next;
}

static PV *datafields(PV *self) {
    return viv_hash(self, "datafields");
}

static PV *derived(PV *self) {
    return viv_hash(self, "derivedfields");
}

/* $array->[$i] with Perl's negative indices. */
static PV *perl_at(const PV *array, long long i) {
    long long count = (long long)pv_count(array);
    if (i < 0) {
        i += count;
    }
    if (i < 0 || i >= count) {
        return pv_undef();
    }
    return pv_at(array, (size_t)i);
}

/* splice(@$array, $offset, $length, @$items) in place, offset and length within the array (an offset past the end is the
 * end, as Perl does after its warning). */
static void array_splice(PV *array, size_t offset, size_t length, const PV *items) {
    size_t count = pv_count(array);
    if (offset > count) {
        offset = count;
    }
    if (length > count - offset) {
        length = count - offset;
    }
    PV *tail = pv_array();
    for (size_t i = offset + length; i < count; i++) {
        pv_push(tail, pv_at(array, i));
    }
    while (pv_count(array) > offset) {
        pv_pop(array);
    }
    for (size_t i = 0; i < pv_count(items); i++) {
        pv_push(array, pv_at(items, i));
    }
    for (size_t i = 0; i < pv_count(tail); i++) {
        pv_push(array, pv_at(tail, i));
    }
}

/* first {$_ eq $s} @$array as a truth value (first returns the element, so a false element does not count). */
static bool first_eq(const PV *array, const PV *s) {
    for (size_t i = 0; i < pv_count(array); i++) {
        PV *item = pv_at(array, i);
        if (pl_eq(item, (PV *)s)) {
            return pv_true(item);
        }
    }
    return false;
}

/* `$df =~ s/date$//` on element i of the helper list `datefields`, which foreach aliases (see the head of the file). Returns
 * the new value. */
static PV *strip_datefield(PV *list, size_t i) {
    PV *df = pv_at(list, i);
    const char *p = pv_s(df);
    size_t n = pv_len(df);
    size_t end = n;
    if (end > 0 && p[end - 1] == '\n') {
        end--;   /* $ matches before a final newline, which stays */
    }
    if (end < 4 || memcmp(p + end - 4, "date", 4) != 0) {
        return df;
    }
    char *buffer = pv_alloc(n - 4 + 1);
    memcpy(buffer, p, end - 4);
    memcpy(buffer + end - 4, p + end, n - end);
    PV *stripped = pv_strn(buffer, n - 4);
    pv_set_at(list, i, stripped);
    return stripped;
}

/* `$datefield =~ s/date$//r`: the same without changing anything. */
static PV *without_date(PV *df) {
    const char *p = pv_s(df);
    size_t n = pv_len(df);
    size_t end = n;
    if (end > 0 && p[end - 1] == '\n') {
        end--;
    }
    if (end < 4 || memcmp(p + end - 4, "date", 4) != 0) {
        return df;
    }
    char *buffer = pv_alloc(n - 4 + 1);
    memcpy(buffer, p, end - 4);
    memcpy(buffer + end - 4, p + end, n - end);
    return pv_strn(buffer, n - 4);
}

static PV *concat_cs(PV *a, const char *b) {
    return pv_fmt("%s%s", pv_s(a), b);
}

static PV *current_section(PV **secnum_out) {
    PV *secnum = bb_get_current_section(bb_MASTER);
    if (secnum_out != NULL) {
        *secnum_out = secnum;
    }
    return bsecs_get_section(bb_sections(bb_MASTER), secnum);
}

/* Biber records graph information when the output format is dot, which NuTeX does not have. */
static void no_dot_output(void) {
    if (pv_eq(bcfg_getoption(K("output_format")), "dot")) {
        pl_not_implemented("Biber's dot output format (the graph of entries)");
    }
}

/* ---- Biber::Entry ---- */

PV *bent_new(PV *obj) {
    if (pv_defined(obj) && strcmp(pv_ref(obj), "HASH") == 0) {
        return pv_bless(obj, "Biber::Entry");
    }
    return pv_bless(pv_hash(), "Biber::Entry");
}

void bent_relclone(PV *self) {
    PV *citekey = bent_get_field(self, K("citekey"));
    PV *secnum = NULL;
    PV *section = current_section(&secnum);
    (void)citekey;
    PV *relkeys = bent_get_field(self, K("related"));
    if (!pv_true(relkeys)) {
        return;
    }
    if (relclone_depth >= ENTRY_RECURSION_LIMIT) {
        pl_die("Entry.pm:140", "RELATED entries nested more than %d deep", (int)ENTRY_RECURSION_LIMIT);
    }
    relclone_depth++;
    PV *clonekeys = pv_array();
    for (size_t i = 0; i < pv_count(relkeys); i++) {
        PV *relkey = pv_at(relkeys, i);
        /* Resolve any alias */
        PV *nrelkey = bsec_get_citekey_alias(section, relkey);
        if (!pv_defined(nrelkey)) {
            nrelkey = relkey;
        }
        /* `$relkey = $nrelkey` writes through foreach's alias into the RELATED list itself */
        relkey = nrelkey;
        pv_set_at(relkeys, i, relkey);

        /* Loop avoidance, in case we are back in an entry again in the guise of a clone. We can record the related clone
         * but don't create it again */
        PV *ck = bsec_get_keytorelclone(section, relkey);
        if (pv_true(ck)) {
            pv_push(clonekeys, ck);
            no_dot_output();
            continue;
        }
        PV *relentry = bsec_bibentry(section, relkey);
        if (!pv_defined(relentry)) {
            pl_die("Entry.pm:100", "Can't call method \"clone\" on an undefined value (RELATED entry '%s')", pv_s(relkey));
        }
        /* Digest::MD5 can't deal with straight UTF8 so encode it first */
        PV *clonekey = pl_md5_hex(relkey);
        pv_push(clonekeys, clonekey);
        PV *relclone = bent_clone(relentry, clonekey);

        /* Set related clone options */
        PV *relopts = bent_get_field(self, K("relatedoptions"));
        if (pv_true(relopts)) {
            /* Check if this clone was also directly cited. If so, set skipbib/skipbiblist if they are unset as otherwise
             * this entry would appear twice in bibliographies but with different keys. */
            if (pv_true(bsec_has_citekey(section, relkey))) {
                PV *skips = pv_array();
                pv_push(skips, K("skipbib"));
                pv_push(skips, K("skipbiblist"));
                relopts = butil_merge_entry_options(relopts, skips);
            }
            butil_process_entry_options(clonekey, relopts, secnum);
            bent_set_datafield(relclone, K("options"), relopts);
        }
        else {
            /* related clone needs its own options plus all the dataonly opts, any conflicts and explicit options win */
            PV *dataonly = pv_array();
            pv_push(dataonly, K("skipbib"));
            pv_push(dataonly, K("skiplab"));
            pv_push(dataonly, K("skipbiblist"));
            pv_push(dataonly, K("uniquename=false"));
            pv_push(dataonly, K("uniquelist=false"));
            PV *newopts = butil_merge_entry_options(dataonly, bent_get_field(relentry, K("options")));
            /* Preserve options already in the clone but add 'dataonly' options */
            butil_process_entry_options(clonekey, newopts, secnum);
            bent_set_datafield(relclone, K("options"), newopts);
        }

        bents_add_entry(bsec_bibentries(section), clonekey, relclone);
        bsec_keytorelclone(section, relkey, clonekey);
        no_dot_output();

        /* recurse so we can do cascading related entries */
        bent_relclone(relclone);
    }
    relclone_depth--;
    /* point to clone keys and add to citekeys. We have to add the citekeys as we need these clones in the .bbl but the
     * dataonly will cause biblatex not to print them in the bib */
    bsec_add_citekeys(section, clonekeys);
    bent_set_datafield(self, K("related"), pv_array_copy(clonekeys));
}

/* The derived date fields clone copies (Entry.pm:177; 'yeardivision' twice and no 'endyeardivision', as in Biber). */
static const char *const clone_date_suffixes[] = {
    "dateunspecified", "datesplit", "datejulian", "enddatejulian", "dateapproximate", "enddateapproximate",
    "dateuncertain", "enddateuncertain", "yeardivision", "yeardivision", "era", "endera"
};

/* The derived date fields inherit_from copies (Entry.pm:1072). */
static const char *const inherit_date_suffixes[] = {
    "dateunspecified", "datesplit", "datejulian", "enddatejulian", "dateapproximate", "enddateapproximate",
    "dateuncertain", "enddateuncertain", "yeardivision", "endyeardivision", "era", "endera"
};

PV *bent_clone(PV *self, PV *newkey) {
    PV *new_entry = bent_new(NULL);
    PV *dmh = bcfg_get_dm_helpers();

    /* while (my ($k, $v) = each(%{$self->{datafields}})): Perl hash order, see the head of the file */
    PV *source = datafields(self);
    for (size_t i = 0; i < pv_keys_count(source); i++) {
        const char *k = pv_key_at(source, i);
        pv_set(viv_hash(new_entry, "datafields"), k, pv_value_at(source, i));
    }
    PV *orig = viv_hash(self, "origfields");
    for (size_t i = 0; i < pv_keys_count(orig); i++) {
        const char *k = pv_key_at(orig, i);
        pv_set(viv_hash(new_entry, "origfields"), k, pv_value_at(orig, i));
    }

    /* Clone xdata information (the same array) */
    pv_set(new_entry, "xdatarefs", pv_get(self, "xdatarefs"));

    /* clone derived date fields */
    PV *datefields = pv_get(dmh, "datefields");
    for (size_t i = 0; i < pv_count(datefields); i++) {
        PV *df = strip_datefield(datefields, i);
        for (size_t j = 0; j < sizeof clone_date_suffixes / sizeof clone_date_suffixes[0]; j++) {
            PV *name = concat_cs(df, clone_date_suffixes[j]);
            PV *ds = hget(derived(self), name);
            if (pv_true(ds)) {
                hset(derived(new_entry), name, ds);
            }
        }
    }

    /* Clone annotations */
    bann_copy_annotations(bent_get_field(self, K("citekey")), newkey);

    /* Need to add entrytype and datatype */
    pv_set(derived(new_entry), "entrytype", pv_get(derived(self), "entrytype"));
    pv_set(derived(new_entry), "datatype", pv_get(derived(self), "datatype"));

    /* put in key if specified */
    if (pv_true(newkey)) {
        pv_set(derived(new_entry), "citekey", newkey);
    }
    /* Record the key of the source of the clone in the clone. Useful for loop detection etc. in biblatex */
    pv_set(derived(new_entry), "clonesourcekey", bent_get_field(self, K("citekey")));
    return new_entry;
}

PV *bent_notnull(PV *self) {
    return perl_bool(pv_keys_count(self) > 0);
}

PV *bent_add_xdata_ref(PV *self, PV *reffield, PV *value, PV *reffieldposition) {
    if (pv_eq(reffield, "xdata")) {
        /* whole XDATA fields are a simple case */
        PV *ref = pv_hash();
        pv_set(ref, "reffield", K("xdata"));
        pv_set(ref, "refposition", K("0"));
        pv_set(ref, "xdataentries", value);
        pv_set(ref, "xdatafield", pv_undef());
        pv_set(ref, "xdataposition", K("0"));
        PV *refs = pv_get(self, "xdatarefs");
        if (!pv_is_array(refs)) {
            refs = pv_array();
            pv_set(self, "xdatarefs", refs);
        }
        pv_push(refs, ref);
        return K("1");
    }
    /* Granular XDATA reference */
    PV *xnamesep = bcfg_getoption(K("xnamesep"));
    PV *xdatamarker = bcfg_getoption(K("xdatamarker"));
    /* m/^$xdatamarker$xnamesep(\S+)$/xi */
    PV *pattern = pv_fmt("^%s%s(\\S+)$", pv_s(xdatamarker), pv_s(xnamesep));
    PV *captures = pl_match_captures_pv(value, pattern, "xi");
    if (captures == NULL) {
        return K("0");
    }
    PV *xdataref = pv_at(captures, 1);
    PV *xdatasep = bcfg_getoption(K("xdatasep"));
    const char *sep = pv_s(xdatasep);
    /* m/^([^$xdatasep]+)$xdatasep([^$xdatasep]+)(?:$xdatasep(\d+))?$/x */
    PV *refpattern = pv_fmt("^([^%s]+)%s([^%s]+)(?:%s(\\d+))?$", sep, sep, sep, sep);
    PV *parts = pl_match_captures_pv(xdataref, refpattern, "x");
    PV *xe = pv_undef();
    PV *xf = pv_undef();
    PV *xfp = pv_undef();
    if (parts != NULL) {
        xe = pv_at(parts, 1);
        xf = pv_at(parts, 2);
        xfp = pv_at(parts, 3);
    }
    if (!pv_true(xf)) {
        /* There must be a field in a granular XDATA ref */
        PV *entry_key = bent_get_field(self, K("citekey"));
        PV *bee = bent_get_field(self, K("entrytype"));
        PV *secnum = bb_get_current_section(bb_MASTER);
        biber_warn(pv_fmt("%s entry '%s' has XDATA reference from field '%s' that contains no source field (section %s)",
                          pv_s(bee), pv_s(entry_key), pv_s(reffield), pv_s(secnum)),
                   self);
        return K("0");
    }
    PV *ref = pv_hash();
    /* field pointing to XDATA */
    pv_set(ref, "reffield", reffield);
    /* field position pointing to XDATA, 1-based */
    if (pv_defined(reffieldposition)) {
        pv_set(ref, "refposition", pv_int(pv_iv(reffieldposition) + 1));
    }
    else {
        pv_set(ref, "refposition", K("1"));
    }
    /* XDATA entry */
    PV *entries = pv_array();
    pv_push(entries, xe);
    pv_set(ref, "xdataentries", entries);
    /* XDATA field */
    pv_set(ref, "xdatafield", xf);
    /* XDATA field position, 1-based */
    if (pv_defined(xfp)) {
        pv_set(ref, "xdataposition", xfp);
    }
    else {
        pv_set(ref, "xdataposition", K("*"));
    }
    PV *refs = pv_get(self, "xdatarefs");
    if (!pv_is_array(refs)) {
        refs = pv_array();
        pv_set(self, "xdatarefs", refs);
    }
    pv_push(refs, ref);
    return K("1");
}

PV *bent_get_xdata_refs(PV *self) {
    return pv_get(self, "xdatarefs");
}

PV *bent_get_xdata_ref(PV *self, PV *field, PV *pos) {
    PV *refs = pv_get(self, "xdatarefs");
    for (size_t i = 0; i < pv_count(refs); i++) {
        PV *xdatum = pv_at(refs, i);
        if (pl_eq(pv_get(xdatum, "reffield"), field)) {
            if (pv_true(pos)) {
                if (pv_num(pv_get(xdatum, "refposition")) == pv_num(pos)) {
                    return xdatum;
                }
            }
            else {
                return xdatum;
            }
        }
    }
    return pv_undef();
}

PV *bent_is_xdata_resolved(PV *self, PV *field, PV *pos) {
    PV *refs = pv_get(self, "xdatarefs");
    for (size_t i = 0; i < pv_count(refs); i++) {
        PV *xdatum = pv_at(refs, i);
        if (pl_eq(pv_get(xdatum, "reffield"), field)) {
            if (pv_true(pos)) {
                if (pv_num(pv_get(xdatum, "refposition")) == pv_num(pos)) {
                    return pv_get(xdatum, "resolved");
                }
            }
            else {
                return pv_get(xdatum, "resolved");
            }
        }
    }
    return K("0");
}

void bent_set_labelname_info(PV *self, PV *data) {
    pv_set(self, "labelnameinfo", data);
}

PV *bent_get_labelname_info(PV *self) {
    return pv_get(self, "labelnameinfo");
}

void bent_set_labelnamefh_info(PV *self, PV *data) {
    pv_set(self, "labelnamefhinfo", data);
}

PV *bent_get_labelnamefh_info(PV *self) {
    return pv_get(self, "labelnamefhinfo");
}

void bent_set_labeltitle_info(PV *self, PV *data) {
    pv_set(self, "labeltitleinfo", data);
}

PV *bent_get_labeltitle_info(PV *self) {
    return pv_get(self, "labeltitleinfo");
}

void bent_set_labeldate_info(PV *self, PV *data) {
    pv_set(self, "labeldateinfo", data);
}

PV *bent_get_labeldate_info(PV *self) {
    return pv_get(self, "labeldateinfo");
}

void bent_set_field(PV *self, PV *key, PV *val) {
    /* All derived fields can be null */
    if (val == NULL) {
        val = pv_undef();
    }
    hset(derived(self), key, val);
}

PV *bent_get_field(PV *self, PV *key) {
    if (!pv_true(key)) {
        return pv_undef();
    }
    PV *v = hget(datafields(self), key);
    if (pv_defined(v)) {
        return v;
    }
    return hget(derived(self), key);
}

void bent_set_datafield(PV *self, PV *key, PV *val) {
    if (val == NULL) {
        val = pv_undef();
    }
    hset(datafields(self), key, val);
}

PV *bent_get_datafield(PV *self, PV *key) {
    return hget(datafields(self), key);
}

void bent_del_field(PV *self, PV *key) {
    hdelete(datafields(self), key);
    hdelete(derived(self), key);
}

void bent_del_datafield(PV *self, PV *key) {
    hdelete(datafields(self), key);
}

PV *bent_field_exists(PV *self, PV *key) {
    if (hexists(datafields(self), key)) {
        return K("1");
    }
    return perl_bool(hexists(derived(self), key));
}

static const char *const dateparts[] = {
    "year", "month", "day", "hour", "minute", "second", "yeardivision", "timezone"
};

/* $field =~ s/(?:end)?(?:year|month|day|hour|minute|second|yeardivision|timezone)$//r */
static PV *date_stem(PV *field) {
    return pl_subst(field, "(?:end)?(?:year|month|day|hour|minute|second|yeardivision|timezone)$", "", "", NULL);
}

PV *bent_date_fields_exist(PV *self, PV *field) {
    PV *t = date_stem(field);
    for (size_t i = 0; i < sizeof dateparts / sizeof dateparts[0]; i++) {
        PV *plain = pv_fmt("%s%s", pv_s(t), dateparts[i]);
        PV *end = pv_fmt("%send%s", pv_s(t), dateparts[i]);
        if (hexists(datafields(self), plain) || hexists(datafields(self), end)) {
            return K("1");
        }
    }
    return K("0");
}

PV *bent_delete_date_fields(PV *self, PV *field) {
    PV *t = date_stem(field);
    for (size_t i = 0; i < sizeof dateparts / sizeof dateparts[0]; i++) {
        hdelete(datafields(self), pv_fmt("%s%s", pv_s(t), dateparts[i]));
        hdelete(datafields(self), pv_fmt("%send%s", pv_s(t), dateparts[i]));
    }
    return K("1");
}

PV *bent_datafields(PV *self) {
    /* use locale; sort keys: see the head of the file */
    return pv_keys_sorted(datafields(self));
}

PV *bent_count_datafields(PV *self) {
    return pv_int((long long)pv_keys_count(datafields(self)));
}

PV *bent_derivedfields(PV *self) {
    return pv_keys_sorted(derived(self));
}

/* %keys = (%{$self->{derivedfields}}, %{$self->{datafields}}) */
static PV *all_keys(PV *self) {
    PV *keys = pv_hash();
    PV *d = derived(self);
    for (size_t i = 0; i < pv_keys_count(d); i++) {
        pv_set(keys, pv_key_at(d, i), K("1"));
    }
    PV *data = datafields(self);
    for (size_t i = 0; i < pv_keys_count(data); i++) {
        pv_set(keys, pv_key_at(data, i), K("1"));
    }
    return keys;
}

PV *bent_fields(PV *self) {
    return pv_keys_sorted(all_keys(self));
}

PV *bent_count_fields(PV *self) {
    return pv_int((long long)pv_keys_count(all_keys(self)));
}

PV *bent_has_keyword(PV *self, PV *keyword) {
    /* no autovivification here */
    PV *keywords = pv_get(pv_get(self, "datafields"), "keywords");
    if (pv_true(keywords)) {
        return perl_bool(first_eq(keywords, keyword));
    }
    return K("0");
}

void bent_add_warning(PV *self, PV *warning) {
    PV *d = derived(self);
    PV *warnings = pv_get(d, "warnings");
    if (!pv_is_array(warnings)) {
        warnings = pv_array();
        pv_set(d, "warnings", warnings);
    }
    pv_push(warnings, warning);
}

/* Datesplit is a special non datafield and needs to be inherited for any validation checks which may occur later
 * (set_inherit_from and inherit_from end with this; it rewrites the helper list, see the head of the file). */
static void inherit_datesplit(PV *self, PV *parent) {
    PV *datefields = pv_get(bcfg_get_dm_helpers(), "datefields");
    for (size_t i = 0; i < pv_count(datefields); i++) {
        PV *df = strip_datefield(datefields, i);
        PV *name = concat_cs(df, "datesplit");
        PV *ds = bent_get_field(parent, name);
        if (pv_true(ds)) {
            bent_set_field(self, name, ds);
        }
    }
}

void bent_set_inherit_from(PV *self, PV *parent) {
    /* Data source fields */
    PV *fields = bent_datafields(parent);
    for (size_t i = 0; i < pv_count(fields); i++) {
        PV *field = pv_at(fields, i);
        if (pv_true(bent_field_exists(self, field))) {
            continue;  /* Don't overwrite existing fields */
        }
        /* Annotations are allowed for set parents themselves so never inherit these. */
        if (pl_eq(pl_fc(field), pl_fc(K("annotation")))) {
            continue;
        }
        /* sets can have their own shorthands and it's not useful to inherit this anyway */
        if (pl_eq(pl_fc(field), pl_fc(K("shorthand")))) {
            continue;
        }
        bent_set_datafield(self, field, bent_get_field(parent, field));
    }
    inherit_datesplit(self, parent);
}

/* A granular XDATA reference to a name list (Entry.pm:810). Returns false when it is not resolved. */
static bool resolve_xdata_names(PV *self, PV *xdatum, PV *xdataentry, PV *xdref, const PV *bee, const PV *entry_key,
                                const PV *secnum) {
    PV *xdatafield = pv_get(xdatum, "xdatafield");
    PV *xdataposition = pv_get(xdatum, "xdataposition");
    PV *reffield = pv_get(xdatum, "reffield");
    PV *refposition = pv_get(xdatum, "refposition");
    PV *sourcekey = bent_get_field(xdataentry, K("citekey"));
    PV *targetkey = bent_get_field(self, K("citekey"));
    PV *target = bent_get_field(self, reffield);
    PV *source = bent_get_field(xdataentry, xdatafield);
    if (pv_eq(xdataposition, "*")) {
        /* insert all positions from XDATA field */
        if (!pv_defined(target)) {
            pl_die("Entry.pm:813", "Can't call method \"splice\" on an undefined value (field '%s')", pv_s(reffield));
        }
        bnames_splice(target, source, refposition);
        /* Inherit annotations for the field and remap indices to new positions in target */
        long long count = pv_iv(bnames_count(source));
        for (long long i = 1; i <= count; i++) {
            bann_inherit_annotations(sourcekey, targetkey, xdatafield, reffield, pv_int(i),
                                     pv_int(pv_iv(refposition) + (i - 1)));
        }
        return true;
    }
    if (!pv_true(bnames_is_nth_name(source, xdataposition))) {
        biber_warn(pv_fmt("Field '%s' in %s entry '%s' references field '%s' position %s in entry '%s' and this position does "
                          "not exist, not resolving (section %s)",
                          pv_s(reffield), pv_s(bee), pv_s(entry_key), pv_s(xdatafield), pv_s(xdataposition), pv_s(xdref),
                          pv_s(secnum)),
                   self);
        return false;
    }
    if (!pv_defined(target)) {
        pl_die("Entry.pm:833", "Can't call method \"replace_name\" on an undefined value (field '%s')", pv_s(reffield));
    }
    bnames_replace_name(target, bnames_nth_name(source, xdataposition), refposition);
    /* Inherit annotations for the field and remap indices to new positions in target */
    bann_inherit_annotations(sourcekey, targetkey, xdatafield, reffield, xdataposition, refposition);
    return true;
}

/* A granular XDATA reference to a list that is not a name list (Entry.pm:850). Returns false when it is not resolved. */
static bool resolve_xdata_list(PV *self, PV *xdatum, PV *xdataentry, PV *xdref, PV *section, const PV *bee,
                               const PV *entry_key, const PV *secnum) {
    PV *xdatafield = pv_get(xdatum, "xdatafield");
    PV *xdataposition = pv_get(xdatum, "xdataposition");
    PV *reffield = pv_get(xdatum, "reffield");
    PV *refposition = pv_get(xdatum, "refposition");
    PV *sourcekey = bent_get_field(xdataentry, K("citekey"));
    PV *targetkey = bent_get_field(self, K("citekey"));
    PV *target = bent_get_field(self, reffield);
    if (!pv_is_array(target)) {
        pl_die("Entry.pm:855", "Not an ARRAY reference (field '%s')", pv_s(reffield));
    }
    if (pv_eq(xdataposition, "*")) {
        /* insert all positions from XDATA field. Biber takes the entry by the key as written, without resolving an alias. */
        PV *bibentries = bsec_bibentries(section);
        PV *be = bents_entry(bibentries, pv_at(pv_get(xdatum, "xdataentries"), 0));
        if (!pv_defined(be)) {
            pl_die("Entry.pm:855", "Can't call method \"get_field\" on an undefined value (XDATA entry '%s')", pv_s(xdref));
        }
        PV *items = bent_get_field(be, xdatafield);
        long long offset = pv_iv(refposition) - 1;
        if (offset < 0) {
            offset = 0;
        }
        array_splice(target, (size_t)offset, 1, items);
        /* Inherit annotations for the field and remap indices to new positions in target */
        long long count = (long long)pv_count(bent_get_field(xdataentry, xdatafield));
        for (long long i = 1; i <= count; i++) {
            bann_inherit_annotations(sourcekey, targetkey, xdatafield, reffield, pv_int(i),
                                     pv_int(pv_iv(refposition) + (i - 1)));
        }
        return true;
    }
    /* ->[$xdataposition-1]: position 0 reads index -1, the last item, as Perl does */
    PV *item = perl_at(bent_get_field(xdataentry, xdatafield), pv_iv(xdataposition) - 1);
    if (!pv_true(item)) {
        biber_warn(pv_fmt("Field '%s' in %s entry '%s' references field '%s' position %s in entry '%s' and this position does "
                          "not exist, not resolving (section %s)",
                          pv_s(reffield), pv_s(bee), pv_s(entry_key), pv_s(xdatafield), pv_s(xdataposition), pv_s(xdref),
                          pv_s(secnum)),
                   self);
        return false;
    }
    long long index = pv_iv(refposition) - 1;
    if (index < 0) {
        index += (long long)pv_count(target);
    }
    if (index < 0) {
        pl_die("Entry.pm:885", "Modification of non-creatable array value attempted, subscript %lld", pv_iv(refposition) - 1);
    }
    pv_set_at(target, (size_t)index, item);
    /* Inherit annotations for the field and remap indices to new positions in target */
    bann_inherit_annotations(sourcekey, targetkey, xdatafield, reffield, xdataposition, refposition);
    return true;
}

void bent_resolve_xdata(PV *self, PV *xdata) {
    PV *secnum = NULL;
    PV *section = current_section(&secnum);
    PV *entry_key = bent_get_field(self, K("citekey"));
    PV *bee = bent_get_field(self, K("entrytype"));
    PV *dm = bcfg_get_dm();

    if (resolve_xdata_depth >= ENTRY_RECURSION_LIMIT) {
        pl_die("Entry.pm:747", "XDATA references nested more than %d deep", (int)ENTRY_RECURSION_LIMIT);
    }
    resolve_xdata_depth++;
    for (size_t i = 0; i < pv_count(xdata); i++) {
        PV *xdatum = pv_at(xdata, i);
        PV *xdataentries = pv_get(xdatum, "xdataentries");
        for (size_t j = 0; j < pv_count(xdataentries); j++) {
            PV *xdref = pv_at(xdataentries, j);
            PV *xdataentry = bsec_bibentry(section, xdref);
            if (!pv_true(xdataentry)) {
                biber_warn(pv_fmt("%s entry '%s' references XDATA entry '%s' which does not exist, not resolving (section %s)",
                                  pv_s(bee), pv_s(entry_key), pv_s(xdref), pv_s(secnum)),
                           self);
                pv_set(xdatum, "resolved", K("0"));
                continue;
            }
            if (!pv_eq(bent_get_field(xdataentry, K("entrytype")), "xdata")) {
                biber_warn(pv_fmt("%s entry '%s' references XDATA entry '%s' which is not an XDATA entry, not resolving "
                                  "(section %s)",
                                  pv_s(bee), pv_s(entry_key), pv_s(xdref), pv_s(secnum)),
                           self);
                pv_set(xdatum, "resolved", K("0"));
                continue;
            }
            /* record the XDATA resolve between these entries to prevent loops */
            bcfg_set_inheritance(K("xdata"), xdref, entry_key);
            /* Detect XDATA loops */
            if (pv_true(bcfg_is_inheritance_path(K("xdata"), entry_key, xdref))) {
                biber_error(pv_fmt("Circular XDATA inheritance between '%s'<->'%s'", pv_s(xdref), pv_s(entry_key)), false);
                continue;
            }
            PV *recurse_xdata = bent_get_xdata_refs(xdataentry);
            if (pv_true(recurse_xdata)) {
                bent_resolve_xdata(xdataentry, recurse_xdata);
            }
            if (!pv_defined(pv_get(xdatum, "xdatafield"))) {
                /* Whole entry XDATA reference so inherit all fields */
                PV *fields = bent_datafields(xdataentry);
                for (size_t k = 0; k < pv_count(fields); k++) {
                    PV *field = pv_at(fields, k);
                    if (pv_eq(field, "ids")) {
                        continue;  /* Never inherit aliases */
                    }
                    bent_set_datafield(self, field, bent_get_field(xdataentry, field));
                    /* Inherit field annotations too */
                    bann_inherit_annotations(bent_get_field(xdataentry, K("citekey")), bent_get_field(self, K("citekey")),
                                             field, field, NULL, NULL);
                    no_dot_output();
                }
            }
            else {
                /* Granular XDATA inheritance */
                PV *xdatafield = pv_get(xdatum, "xdatafield");
                PV *reffield = pv_get(xdatum, "reffield");
                PV *reffielddm = bdm_get_dm_for_field(dm, reffield);
                PV *xdatafielddm = bdm_get_dm_for_field(dm, xdatafield);
                if (!(pl_eq(pv_get(reffielddm, "fieldtype"), pv_get(xdatafielddm, "fieldtype")) &&
                      pl_eq(pv_get(reffielddm, "datatype"), pv_get(xdatafielddm, "datatype")))) {
                    biber_warn(pv_fmt("Field '%s' in %s entry '%s' which xdata references field '%s' in entry '%s' are not the "
                                      "same types, not resolving (section %s)",
                                      pv_s(reffield), pv_s(bee), pv_s(entry_key), pv_s(xdatafield), pv_s(xdref), pv_s(secnum)),
                               self);
                    pv_set(xdatum, "resolved", K("0"));
                    continue;
                }
                if (!pv_true(bent_get_field(xdataentry, xdatafield))) {
                    biber_warn(pv_fmt("Field '%s' in %s entry '%s' references XDATA field '%s' in entry '%s' and this field does "
                                      "not exist, not resolving (section %s)",
                                      pv_s(reffield), pv_s(bee), pv_s(entry_key), pv_s(xdatafield), pv_s(xdref), pv_s(secnum)),
                               self);
                    pv_set(xdatum, "resolved", K("0"));
                    continue;
                }
                if (pv_true(bdm_field_is_type(dm, K("list"), K("name"), reffield))) {
                    /* Name lists */
                    if (!resolve_xdata_names(self, xdatum, xdataentry, xdref, bee, entry_key, secnum)) {
                        pv_set(xdatum, "resolved", K("0"));
                        continue;
                    }
                }
                else if (pv_true(bdm_field_is_fieldtype(dm, K("list"), reffield))) {
                    /* Non-name lists */
                    if (!resolve_xdata_list(self, xdatum, xdataentry, xdref, section, bee, entry_key, secnum)) {
                        pv_set(xdatum, "resolved", K("0"));
                        continue;
                    }
                }
                else {
                    /* Non-list */
                    bent_set_datafield(self, reffield, bent_get_field(xdataentry, xdatafield));
                    /* Inherit annotations for the field and remap indices to new positions in target */
                    bann_inherit_annotations(bent_get_field(xdataentry, K("citekey")), bent_get_field(self, K("citekey")),
                                             xdatafield, reffield, NULL, NULL);
                }
            }
            pv_set(xdatum, "resolved", K("1"));
        }
    }
    resolve_xdata_depth--;
}

/* The per-entry noinherit datafield set (Biber::Config->getblxoption($secnum, 'noinherit', undef, $target_key)) contains
 * `field`. */
static bool noinherit_has(PV *secnum, PV *target_key, PV *field) {
    PV *niset = bcfg_getblxoption(secnum, K("noinherit"), NULL, target_key);
    if (!pv_true(niset)) {
        return false;
    }
    return first_eq(hget(bconst_DATAFIELD_SETS, niset), field);
}

void bent_inherit_from(PV *self, PV *parent) {
    PV *dmh = bcfg_get_dm_helpers();
    PV *secnum = NULL;
    PV *section = current_section(&secnum);
    PV *target_key = bent_get_field(self, K("citekey"));    /* target/child key */
    PV *source_key = bent_get_field(parent, K("citekey"));  /* source/parent key */

    /* record the inheritance between these entries to prevent loops and repeats. */
    bcfg_set_inheritance(K("crossref"), source_key, target_key);
    /* Detect crossref loops */
    if (!pv_true(bcfg_is_inheritance_path(K("crossref"), target_key, source_key))) {
        /* cascading crossrefs */
        PV *ppkey = bent_get_field(parent, K("crossref"));
        if (pv_true(ppkey)) {
            PV *grandparent = bsec_bibentry(section, ppkey);
            if (!pv_defined(grandparent)) {
                pl_die("Entry.pm:952", "Can't call method \"get_field\" on an undefined value (CROSSREF entry '%s')",
                       pv_s(ppkey));
            }
            if (inherit_from_depth >= ENTRY_RECURSION_LIMIT) {
                pl_die("Entry.pm:952", "CROSSREF entries nested more than %d deep", (int)ENTRY_RECURSION_LIMIT);
            }
            inherit_from_depth++;
            bent_inherit_from(parent, grandparent);
            inherit_from_depth--;
        }
    }
    else {
        biber_error(pv_fmt("Circular inheritance between '%s'<->'%s'", pv_s(source_key), pv_s(target_key)), false);
    }

    PV *bee = bent_get_field(self, K("entrytype"));
    PV *tbee = bent_get_field(self, K("entrytype"));
    PV *parenttype = bent_get_field(parent, K("entrytype"));
    PV *inheritance = bcfg_getblxoption(NULL, K("inheritance"), NULL, NULL);
    PV *processed = pv_hash();
    (void)tbee;

    /* get defaults */
    PV *defaults = pv_get(inheritance, "defaults");
    /* global defaults ... */
    PV *inherit_all = pv_get(defaults, "inherit_all");
    PV *override_target = pv_get(defaults, "override_target");
    PV *dignore = pv_get(defaults, "ignore");
    /* override with type_pair specific defaults if they exist ... */
    PV *type_pairs = pv_get(defaults, "type_pair");
    for (size_t i = 0; i < pv_count(type_pairs); i++) {
        PV *type_pair = pv_at(type_pairs, i);
        PV *source = pv_get(type_pair, "source");
        PV *target = pv_get(type_pair, "target");
        if ((pv_eq(source, "*") || pl_eq(source, parenttype)) && (pv_eq(target, "*") || pl_eq(target, bee))) {
            if (pv_true(pv_get(type_pair, "inherit_all"))) {
                inherit_all = pv_get(type_pair, "inherit_all");
            }
            if (pv_true(pv_get(type_pair, "override_target"))) {
                override_target = pv_get(type_pair, "override_target");
            }
            if (pv_defined(pv_get(type_pair, "ignore"))) {
                dignore = pv_get(type_pair, "ignore");
            }
        }
    }

    /* First process any fields that have special treatment */
    PV *inherits = pv_get(inheritance, "inherit");
    for (size_t i = 0; i < pv_count(inherits); i++) {
        PV *inherit = pv_at(inherits, i);
        /* Match for this combination of entry and crossref parent? */
        PV *pairs = pv_get(inherit, "type_pair");
        for (size_t j = 0; j < pv_count(pairs); j++) {
            PV *type_pair = pv_at(pairs, j);
            PV *source = pv_get(type_pair, "source");
            PV *target = pv_get(type_pair, "target");
            if (!((pv_eq(source, "*") || pl_eq(source, parenttype)) && (pv_eq(target, "*") || pl_eq(target, bee)))) {
                continue;
            }
            PV *fields = pv_get(inherit, "field");
            for (size_t k = 0; k < pv_count(fields); k++) {
                PV *field = pv_at(fields, k);
                PV *fsource = pv_get(field, "source");
                PV *ftarget = pv_get(field, "target");
                /* Skip for fields in the per-entry noinherit datafield set (`my $niset = ... and exists(...)` assigns the
                 * option and then tests both) */
                if (pv_exists(field, "target") && noinherit_has(secnum, target_key, ftarget)) {
                    continue;
                }
                if (!pv_true(bent_field_exists(parent, fsource))) {
                    continue;
                }
                hset(processed, fsource, K("1"));
                /* localise defaults according to field, if specified */
                PV *field_override_target = pv_get(field, "override_target");
                if (!pv_defined(field_override_target)) {
                    field_override_target = K("false");
                }
                if (pv_true(pv_get(field, "skip"))) {
                    /* Skip this field if requested */
                    hset(processed, fsource, K("1"));
                }
                else if (!pv_true(bent_field_exists(self, ftarget)) || pv_eq(field_override_target, "true")) {
                    /* Set the field if it doesn't exist or override is requested */
                    bent_set_datafield(self, ftarget, bent_get_field(parent, fsource));
                    bann_inherit_annotations(source_key, target_key, fsource, ftarget, NULL, NULL);
                    /* Ignore uniqueness information tracking for this inheritance? */
                    PV *ignore = pv_get(inherit, "ignore");
                    if (!pv_true(ignore)) {
                        ignore = dignore;
                    }
                    bcfg_add_uniq_ignore(target_key, ftarget, ignore);
                    no_dot_output();
                }
            }
        }
    }

    /* Now process the rest of the (original data only) fields, if necessary */
    if (pv_eq(inherit_all, "true")) {
        PV *fields = bent_datafields(parent);
        /* Special case: WITH NO override: If the child has any Xdate datepart, don't inherit any Xdateparts from parent
         * otherwise you can end up with rather broken dates in the child. Remove such fields before we start since it can't
         * be done in the loop because as soon as one Xdatepart field has been inherited, no more will be. Save removed
         * fields as this is needed when copying derived special date fields below as these also need skipping if we have
         * skipped the *date field from which they were derived. WITH override: Remove all related dateparts so that there is
         * no conflict with inherited. ONLY DO THIS FOR ENTRIES WITH xDATE FIELDS */
        PV *filtered_fields = pv_array();
        PV *removed_fields = pv_array();
        for (size_t i = 0; i < pv_count(fields); i++) {
            PV *field = pv_at(fields, i);
            if (first_eq(pv_get(dmh, "dateparts"), field)) {
                if (pv_true(bent_get_field(parent, K("datesplit"))) && pv_true(bent_get_field(self, K("datesplit")))) {
                    if (pv_true(bent_date_fields_exist(self, field))) {
                        if (pv_eq(override_target, "true")) {
                            bent_delete_date_fields(self, field);  /* clear out all date field parts in target */
                        }
                        else {
                            pv_push(removed_fields, field);
                            continue;
                        }
                    }
                }
            }
            pv_push(filtered_fields, field);
        }
        fields = filtered_fields;

        /* copy derived date fields as these are technically data */
        PV *datefields = pv_get(dmh, "datefields");
        for (size_t i = 0; i < pv_count(datefields); i++) {
            PV *datefield = pv_at(datefields, i);
            PV *df = without_date(datefield);
            /* Ignore derived date special fields from date fields which we have skipped because they already exist in the
             * child. (Biber compares the date field's name with the removed datepart names, which never match.) */
            if (first_eq(removed_fields, datefield)) {
                continue;
            }
            for (size_t j = 0; j < sizeof inherit_date_suffixes / sizeof inherit_date_suffixes[0]; j++) {
                PV *name = concat_cs(df, inherit_date_suffixes[j]);
                PV *ds = hget(derived(parent), name);
                if (pv_true(ds)) {
                    /* Set unless the child has the *date datepart, otherwise you can end up with rather broken dates in
                     * the child. */
                    hset(derived(self), name, ds);
                }
            }
        }

        for (size_t i = 0; i < pv_count(fields); i++) {
            PV *field = pv_at(fields, i);
            /* Skip for fields in the per-entry noinherit datafield set */
            if (noinherit_has(secnum, target_key, field)) {
                continue;
            }
            if (pv_true(hget(processed, field))) {
                continue;  /* Skip if we have already dealt with this field above */
            }
            /* Set the field if it doesn't exist or override is requested */
            if (!pv_true(bent_field_exists(self, field)) || pv_eq(override_target, "true")) {
                bent_set_datafield(self, field, bent_get_field(parent, field));
                bann_inherit_annotations(source_key, target_key, field, field, NULL, NULL);
                /* Ignore uniqueness information tracking for this inheritance? */
                bcfg_add_uniq_ignore(target_key, field, dignore);
                no_dot_output();
            }
        }
    }

    inherit_datesplit(self, parent);
}

/* ---- Biber::Entries ---- */

PV *bents_new(void) {
    return pv_bless(pv_hash(), "Biber::Entries");
}

PV *bents_notnull(PV *self) {
    return perl_bool(pv_keys_count(self) > 0);
}

PV *bents_entry_exists(PV *self, PV *citekey) {
    return perl_bool(pv_defined(hget(self, citekey)));
}

PV *bents_entry(PV *self, PV *citekey) {
    return hget(self, citekey);
}

PV *bents_entries(PV *self) {
    /* values %$self: Perl hash order; here the order of addition */
    PV *entries = pv_array();
    for (size_t i = 0; i < pv_keys_count(self); i++) {
        pv_push(entries, pv_value_at(self, i));
    }
    return entries;
}

void bents_del_entries(PV *self) {
    PV *keys = pv_keys(self);
    for (size_t i = 0; i < pv_count(keys); i++) {
        hdelete(self, pv_at(keys, i));
    }
}

void bents_add_entry(PV *self, PV *key, PV *entry) {
    hset(self, key, entry);
}

void bents_del_entry(PV *self, PV *citekey) {
    hdelete(self, citekey);
}
