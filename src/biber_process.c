/* nutex-biber, a C port of Biber 2.21 for NuTeX: Artistic License 2.0 (LICENSE), with the notices in NOTICE.
 * Ported from Biber 2.21's lib/Biber.pm. */
/* Biber (Biber.pm 1178-3084): the processing passes over the entries of a section, from process_setup to process_presort.
 * A close port of Biber 2.21's Perl: the same order of operations, the same quirks (each is commented). process_setup_tool
 * (tool mode) is not ported. */
#include "biber_core.h"

#include <stddef.h>
#include <string.h>

/* ---- helpers ---- */

/* $self->sections->get_section($self->get_current_section) */
static PV *current_section(PV *self) {
    PV *secnum = bb_get_current_section(self);
    return bsecs_get_section(bb_sections(self), secnum);
}

/* `foreach my $citekey ($section->get_citekeys)`: Perl loops over the list as it was when the loop began, so a copy. */
static PV *citekeys_snapshot(PV *section) {
    return pv_array_copy(bsec_get_citekeys(section));
}

/* $section->bibentry($key)->method: Perl dies when there is no such entry ("Can't call method ... on an undefined value");
 * the port ends the run the same way rather than crash. */
static PV *entry_or_die(PV *section, PV *key, const char *method, const char *where) {
    PV *be = bsec_bibentry(section, key);
    if (!pv_defined(be) || !pv_is_hash(be)) {
        pl_die(where, "Can't call method \"%s\" on an undefined value (entry '%s')", method, pv_s(key));
    }
    return be;
}

/* Biber::Config->getoption('output_format') eq 'dot': the graph output is not ported. */
static bool output_is_dot(void) {
    return pv_eq(bcfg_getoption(K("output_format")), "dot");
}

/* Every check of Biber::Config->getoption('tool') in these passes returns early in tool mode; tool mode is not ported. */
static void refuse_tool_mode(void) {
    if (pv_true(bcfg_getoption(K("tool")))) {
        pl_not_implemented("Biber's tool mode (--tool)");
    }
}

/* first {fc($s) eq fc($_)} $list->@*: true when an element matches (the elements are field names, never "" or "0"). An undef
 * list is empty (Perl autovivifies it in a sub's argument list). */
static bool first_fc_eq(PV *s, PV *list) {
    PV *fs = pl_fc(s);
    size_t count = pv_count(list);
    for (size_t i = 0; i < count; i++) {
        PV *item = pv_at(list, i);
        if (pl_eq(fs, pl_fc(item))) {
            return pv_true(item);
        }
    }
    return false;
}

/* $obj->get_use<namepart>: an accessor Biber makes for each option of the scope (NAMELIST for Names, NAME for Name) that the
 * .bcf declares. Perl dies when there is no such accessor; so does the port. */
static PV *use_accessor(PV *obj, const char *scope, const char *class_name, PV *npn) {
    PV *opt = pv_fmt("use%s", pv_s(npn));
    PV *scopeopts = pv_get(bconst_CONFIG_SCOPEOPT_BIBLATEX, scope);
    if (!pv_exists(scopeopts, pv_s(opt))) {
        pl_die("Biber.pm:1815", "Can't locate object method \"get_%s\" via package \"%s\"", pv_s(opt), class_name);
    }
    return pv_get(obj, pv_s(opt));
}

/* $be->get_${fieldc}_info for a field name matching /^label.+/: Biber::Entry has these four. */
static PV *label_info(PV *be, PV *fieldc) {
    if (pv_eq(fieldc, "labelname")) {
        return bent_get_labelname_info(be);
    }
    if (pv_eq(fieldc, "labelnamefh")) {
        return bent_get_labelnamefh_info(be);
    }
    if (pv_eq(fieldc, "labeltitle")) {
        return bent_get_labeltitle_info(be);
    }
    if (pv_eq(fieldc, "labeldate")) {
        return bent_get_labeldate_info(be);
    }
    pl_die("Biber.pm:2296", "Can't locate object method \"get_%s_info\" via package \"Biber::Entry\"", pv_s(fieldc));
}

/* $be->get_field($f) where $f may be undef or a reference (labeldate info is a hash): no such field. */
static PV *get_field_any(PV *be, PV *field) {
    if (!pv_is_str(field)) {
        return pv_undef();
    }
    return bent_get_field(be, field);
}

static bool ends_with(PV *s, const char *suffix) {
    size_t n = pv_len(s);
    size_t m = strlen(suffix);
    if (n < m) {
        return false;
    }
    return memcmp(pv_s(s) + n - m, suffix, m) == 0;
}

static bool starts_with_more(PV *s, const char *prefix) {
    size_t n = pv_len(s);
    size_t m = strlen(prefix);
    if (n <= m) {
        return false;
    }
    return memcmp(pv_s(s), prefix, m) == 0;
}

/* ---- the passes ---- */

void bb_process_setup(PV *self) {
    PV *sections = bsecs_get_sections(bb_sections(self));

    /* Tool mode's bibtex output deletes every section but 99999; neither is ported. */
    if (pv_eq(bcfg_getoption(K("output_format")), "bibtex")) {
        pl_not_implemented("the bibtex output format");
    }

    /* A default entry list with global sorting for each refsection. */
    size_t count = pv_count(sections);
    for (size_t i = 0; i < count; i++) {
        PV *section = pv_at(sections, i);
        PV *secnum = pv_get(section, "number");
        if (pv_true(bdls_has_lists_of_type_for_section(bb_datalists(self), secnum, K("entry")))) {
            continue;
        }
        PV *stn = bcfg_getblxoption(NULL, K("sortingtemplatename"), NULL, NULL);
        PV *params = pv_hash();
        pv_set(params, "sortingtemplatename", stn);
        pv_set(params, "sortingnamekeytemplatename", K("global"));
        pv_set(params, "uniquenametemplatename", K("global"));
        pv_set(params, "labelalphanametemplatename", K("global"));
        pv_set(params, "namehashtemplatename", K("global"));
        pv_set(params, "labelprefix", K(""));
        pv_set(params, "name", pv_fmt("%s/global//global/global/global", pv_s(stn)));
        PV *datalist = bdl_new(params);
        bdl_set_type(datalist, K("entry"));
        bdl_set_section(datalist, secnum);
        bdls_add_list(bb_datalists(self), datalist);
        PV *templates = bcfg_getblxoption(NULL, K("sortingtemplate"), NULL, NULL);
        PV *template = pv_get(templates, pv_s(bdl_get_sortingtemplatename(datalist)));
        bdl_set_sortinit_collator(datalist, pl_ucollate_locale_level1(pv_get(template, "locale")));
    }

    bcfg_set_dm(bdm_new(bcfg_getblxoption(NULL, K("datamodel"), NULL, NULL)));

    bb__resolve_datafieldsets();

    /* Force output_safechars when the output is ASCII and the input is not. */
    if (pl_match(bcfg_getoption(K("output_encoding")), "(?:x-)?ascii", "xmsi") &&
        !pl_match(bcfg_getoption(K("input_encoding")), "(?:x-)?ascii", "xmsi")) {
        bcfg_setoption(K("output_safechars"), K("1"));
    }
}

void bb__resolve_datafieldsets(void) {
    PV *dm = bcfg_get_dm();
    /* Perl: `each %DATAFIELD_SETS` (hash order); each set is resolved on its own, so the order does not matter. */
    size_t nsets = pv_keys_count(bconst_DATAFIELD_SETS);
    for (size_t i = 0; i < nsets; i++) {
        const char *key = pv_key_at(bconst_DATAFIELD_SETS, i);
        PV *value = pv_value_at(bconst_DATAFIELD_SETS, i);
        /* `my $fs;` stays undef unless a push runs: `push $fs->@*, LIST` autovivifies $fs even for an empty LIST. */
        PV *fs = pv_undef();
        size_t count = pv_count(value);
        for (size_t j = 0; j < count; j++) {
            PV *m = pv_at(value, j);
            PV *got = NULL;
            bool pushes = true;
            if (strcmp(pv_ref(m), "HASH") == 0) {
                PV *fieldtype = pv_get(m, "fieldtype");
                PV *datatype = pv_get(m, "datatype");
                if (pv_true(fieldtype) && pv_true(datatype)) {
                    got = bdm_get_fields_of_type(dm, fieldtype, datatype, NULL);
                }
                else if (pv_true(fieldtype)) {
                    got = bdm_get_fields_of_fieldtype(dm, fieldtype);
                }
                else if (pv_true(datatype)) {
                    got = bdm_get_fields_of_datatype(dm, datatype);
                }
                else {
                    pushes = false;
                }
            }
            if (!pushes) {
                continue;
            }
            if (!pv_is_array(fs)) {
                fs = pv_array();
            }
            if (got == NULL) {
                pv_push(fs, m);
                continue;
            }
            size_t ngot = pv_count(got);
            for (size_t k = 0; k < ngot; k++) {
                pv_push(fs, pv_at(got, k));
            }
        }
        pv_set(bconst_DATAFIELD_SETS, key, fs);
    }
}

void bb_resolve_alias_refs(PV *self) {
    PV *section = current_section(self);

    refuse_tool_mode();

    PV *citekeys = citekeys_snapshot(section);
    size_t count = pv_count(citekeys);
    for (size_t i = 0; i < count; i++) {
        PV *citekey = pv_at(citekeys, i);
        PV *be = entry_or_die(section, citekey, "get_field", "Biber.pm:1293");

        /* XREF */
        PV *refkey = bent_get_field(be, K("xref"));
        if (pv_true(refkey)) {
            PV *realkey = bsec_get_citekey_alias(section, refkey);
            if (pv_true(realkey)) {
                bent_set_datafield(be, K("xref"), realkey);
            }
        }
        /* CROSSREF */
        refkey = bent_get_field(be, K("crossref"));
        if (pv_true(refkey)) {
            PV *realkey = bsec_get_citekey_alias(section, refkey);
            if (pv_true(realkey)) {
                bent_set_datafield(be, K("crossref"), realkey);
            }
        }
        /* XDATA */
        PV *xdata = bent_get_xdata_refs(be);
        if (!pv_true(xdata)) {
            continue;
        }
        /* Perl quirk: `my $resolved_keys` is declared outside the loop over the references, so every whole-entry reference
         * after the first gets the keys of the ones before it too, and they all share one array. Reproduced. */
        PV *resolved_keys = pv_undef();
        size_t nrefs = pv_count(xdata);
        for (size_t j = 0; j < nrefs; j++) {
            PV *xdataref = pv_at(xdata, j);
            PV *entries = pv_get(xdataref, "xdataentries");
            if (!pv_defined(pv_get(xdataref, "xdatafield"))) {
                /* XDATA ref to a whole entry: can be several keys */
                size_t nentries = pv_count(entries);
                for (size_t k = 0; k < nentries; k++) {
                    PV *key = pv_at(entries, k);
                    PV *alias = bsec_get_citekey_alias(section, key);
                    if (pv_defined(alias)) {
                        key = alias;
                    }
                    /* the foreach variable aliases the element: Perl changes the array in place */
                    pv_set_at(entries, k, key);
                    if (!pv_is_array(resolved_keys)) {
                        resolved_keys = pv_array();
                    }
                    pv_push(resolved_keys, key);
                }
                pv_set(xdataref, "xdataentries", resolved_keys);
            }
            else {
                /* granular XDATA ref: one entry key */
                PV *key = pv_at(entries, 0);
                PV *alias = bsec_get_citekey_alias(section, key);
                if (pv_defined(alias)) {
                    key = alias;
                }
                PV *one = pv_array();
                pv_push(one, key);
                pv_set(xdataref, "xdataentries", one);
            }
        }
    }
}

void bb_process_citekey_aliases(PV *self) {
    PV *section = current_section(self);
    PV *citekeys = citekeys_snapshot(section);
    size_t count = pv_count(citekeys);
    for (size_t i = 0; i < count; i++) {
        PV *citekey = pv_at(citekeys, i);
        if (pv_true(bsec_get_citekey_alias(section, citekey))) {
            bsec_del_citekey(section, citekey);
        }
    }
}

void bb_instantiate_dynamic(PV *self) {
    PV *secnum = bb_get_current_section(self);
    PV *section = current_section(self);

    /* Perl: `keys $self->{dkeys}->%*` (hash order). Each set is made on its own; the order only matters for the order of
     * Biber::Entries' hash, itself unordered. */
    PV *dsets = bsec_dynamic_set_keys(section);
    size_t nsets = pv_count(dsets);
    for (size_t i = 0; i < nsets; i++) {
        PV *dset = pv_at(dsets, i);
        PV *members = bsec_get_dynamic_set(section, dset);

        /* Resolve any aliases in the members */
        PV *realmems = pv_array();
        size_t nmembers = pv_count(members);
        for (size_t j = 0; j < nmembers; j++) {
            PV *mem = pv_at(members, j);
            PV *alias = bsec_get_citekey_alias(section, mem);
            if (pv_defined(alias)) {
                pv_push(realmems, alias);
            }
            else {
                pv_push(realmems, mem);
            }
        }
        members = realmems;
        bsec_set_dynamic_set(section, dset, pv_array_copy(realmems));

        PV *be = bent_new(NULL);
        bent_set_field(be, K("entrytype"), K("set"));
        bent_set_field(be, K("entryset"), pv_array_copy(members));
        bent_set_field(be, K("citekey"), dset);
        bent_set_field(be, K("datatype"), K("dynamic"));
        bents_add_entry(bsec_bibentries(section), dset, be);

        /* my $minorder = min grep {defined} map {get_keyorder} @members; (numeric min; undef when none) */
        PV *minorder = pv_undef();
        nmembers = pv_count(members);
        for (size_t j = 0; j < nmembers; j++) {
            PV *order = bcfg_get_keyorder(secnum, pv_at(members, j));
            if (!pv_defined(order)) {
                continue;
            }
            if (!pv_defined(minorder) || pv_num(order) < pv_num(minorder)) {
                minorder = order;
            }
        }

        for (size_t j = 0; j < nmembers; j++) {
            PV *m = pv_at(members, j);
            if (output_is_dot()) {
                pl_not_implemented("the dot output format");
            }
            /* Instantiate any related entry clones we need from dynamic set members */
            bent_relclone(entry_or_die(section, m, "relclone", "Biber.pm:1407"));
            /* A set has the least order of any cited member (for sorting=none) */
            if (pv_true(minorder)) {
                bcfg_set_keyorder(secnum, dset, minorder);
            }
        }
    }

    /* Related entry clones from regular entries */
    PV *citekeys = citekeys_snapshot(section);
    size_t count = pv_count(citekeys);
    for (size_t i = 0; i < count; i++) {
        bent_relclone(entry_or_die(section, pv_at(citekeys, i), "relclone", "Biber.pm:1421"));
    }
}

void bb_resolve_xdata(PV *self) {
    PV *section = current_section(self);

    refuse_tool_mode();

    /* Not over citekeys: XDATA entries are not cited but may be in the section. Perl: `values %$entries` (hash order); the
     * order can only change the order of warnings. */
    PV *entries = bents_entries(bsec_bibentries(section));
    size_t count = pv_count(entries);
    for (size_t i = 0; i < count; i++) {
        PV *be = pv_at(entries, i);
        if (pv_eq(bent_get_field(be, K("entrytype")), "xdata")) {
            continue;
        }
        PV *xdata = bent_get_xdata_refs(be);
        if (!pv_true(xdata)) {
            continue;
        }
        bent_resolve_xdata(be, xdata);
    }
}

void bb_cite_setmembers(PV *self) {
    PV *section = current_section(self);
    PV *citekeys = citekeys_snapshot(section);
    size_t count = pv_count(citekeys);
    for (size_t i = 0; i < count; i++) {
        PV *citekey = pv_at(citekeys, i);
        PV *be = entry_or_die(section, citekey, "get_field", "Biber.pm:1480");

        if (!pv_eq(bent_get_field(be, K("entrytype")), "set") || !pv_true(bent_get_field(be, K("entryset")))) {
            continue;
        }
        PV *inset_keys = bent_get_field(be, K("entryset"));

        /* Ignore empty sets (they likely held only keys that do not exist and were removed) */
        if (pv_count(inset_keys) == 0) {
            continue;
        }

        PV *realmems = pv_array();
        size_t nkeys = pv_count(inset_keys);
        for (size_t j = 0; j < nkeys; j++) {
            PV *mem = pv_at(inset_keys, j);
            PV *alias = bsec_get_citekey_alias(section, mem);
            if (pv_defined(alias)) {
                pv_push(realmems, alias);
            }
            else {
                pv_push(realmems, mem);
            }
        }
        inset_keys = realmems;
        bent_set_datafield(be, K("entryset"), inset_keys);

        nkeys = pv_count(inset_keys);
        for (size_t j = 0; j < nkeys; j++) {
            PV *one = pv_array();
            pv_push(one, pv_at(inset_keys, j));
            bsec_add_citekeys(section, one);
            if (output_is_dot()) {
                pl_not_implemented("the dot output format");
            }
        }

        /* Set parents inherit the first member's data for sorting and labelling defaults. Perl passes $section too, which
         * set_inherit_from does not take. */
        PV *first = bsec_bibentry(section, pv_at(inset_keys, 0));
        if (!pv_defined(first)) {
            pl_die("Entry.pm:679", "Can't call method \"datafields\" on an undefined value (set member '%s')",
                   pv_s(pv_at(inset_keys, 0)));
        }
        bent_set_inherit_from(be, first);

        /* the old pre-Biber way */
        if (pv_true(bent_get_field(be, K("crossref")))) {
            biber_warn(pv_fmt("Field 'crossref' is no longer needed in set entries in Biber - ignoring in entry '%s'",
                              pv_s(citekey)),
                       be);
            bent_del_field(be, K("crossref"));
        }
    }
}

void bb_preprocess_sets(PV *self) {
    PV *section = current_section(self);

    refuse_tool_mode();

    PV *citekeys = citekeys_snapshot(section);
    size_t count = pv_count(citekeys);
    for (size_t i = 0; i < count; i++) {
        PV *citekey = pv_at(citekeys, i);
        PV *be = entry_or_die(section, citekey, "get_field", "Biber.pm:1550");

        if (!pv_eq(bent_get_field(be, K("entrytype")), "set")) {
            continue;
        }
        PV *entrysetkeys = bent_get_field(be, K("entryset"));
        if (!pv_true(entrysetkeys)) {
            biber_warn(pv_fmt("Set entry '%s' has no entryset field, ignoring", pv_s(citekey)), be);
            continue;
        }
        size_t nmembers = pv_count(entrysetkeys);
        for (size_t j = 0; j < nmembers; j++) {
            PV *member = pv_at(entrysetkeys, j);
            bsec_set_set_pc(section, citekey, member);
            bsec_set_set_cp(section, member, citekey);
            /* Related entry clones from static set members */
            bent_relclone(entry_or_die(section, member, "relclone", "Biber.pm:1561"));
        }
    }
}

void bb_calculate_interentry(PV *self) {
    PV *section = current_section(self);
    PV *citekeys = citekeys_snapshot(section);
    size_t count = pv_count(citekeys);
    for (size_t i = 0; i < count; i++) {
        PV *citekey = pv_at(citekeys, i);
        PV *be = entry_or_die(section, citekey, "get_field", "Biber.pm:1597");

        /* Count the cross/xrefs of cited entries only */
        PV *refkey = bent_get_field(be, K("crossref"));
        if (pv_true(refkey)) {
            /* Don't increment if the crossref doesn't exist */
            if (pv_true(bsec_bibentry(section, refkey))) {
                bcfg_incr_crossrefkey(refkey);
            }
        }

        refkey = bent_get_field(be, K("xref"));
        if (pv_true(refkey)) {
            bcfg_incr_xrefkey(refkey);
        }

        if (output_is_dot() && pv_true(bent_get_field(be, K("xref")))) {
            pl_not_implemented("the dot output format");
        }
    }

    /* Crossrefs cited or crossref'ed at least mincrossrefs times are included. Perl: `keys %crossrefkeys` (hash order): it
     * decides the order in which these keys are added to the citekeys. */
    PV *keys = bcfg_get_crossrefkeys();
    size_t nkeys = pv_count(keys);
    for (size_t i = 0; i < nkeys; i++) {
        PV *k = pv_at(keys, i);
        if (pv_num(bcfg_get_crossrefkey(k)) >= pv_num(bcfg_getoption(K("mincrossrefs")))) {
            /* Don't add this flag if the entry is also cited directly */
            if (!pv_true(bsec_has_citekey(section, k))) {
                bent_set_field(entry_or_die(section, k, "set_field", "Biber.pm:1625"), K("crossrefsource"), K("1"));
            }
            PV *one = pv_array();
            pv_push(one, k);
            bsec_add_citekeys(section, one);
        }
    }

    /* The same for xrefs and minxrefs (hash order too). */
    keys = bcfg_get_xrefkeys();
    nkeys = pv_count(keys);
    for (size_t i = 0; i < nkeys; i++) {
        PV *k = pv_at(keys, i);
        if (pv_num(bcfg_get_xrefkey(k)) >= pv_num(bcfg_getoption(K("minxrefs")))) {
            if (!pv_true(bsec_has_citekey(section, k))) {
                /* Perl dies here when the xref'ed entry does not exist: the count is not guarded as crossref's is */
                bent_set_field(entry_or_die(section, k, "set_field", "Biber.pm:1640"), K("xrefsource"), K("1"));
            }
            PV *one = pv_array();
            pv_push(one, k);
            bsec_add_citekeys(section, one);
        }
    }
}

void bb_process_interentry(PV *self) {
    PV *section = current_section(self);

    refuse_tool_mode();

    /* After the implicit inclusion of calculate_interentry, so that cascading xref->crossref works */
    PV *citekeys = citekeys_snapshot(section);
    size_t count = pv_count(citekeys);
    for (size_t i = 0; i < count; i++) {
        PV *citekey = pv_at(citekeys, i);
        PV *be = entry_or_die(section, citekey, "get_field", "Biber.pm:1673");

        PV *cr = bent_get_field(be, K("crossref"));
        if (!pv_true(cr)) {
            continue;
        }
        /* Skip inheritance if we've already done it */
        if (pv_true(bcfg_get_inheritance(K("crossref"), cr, bent_get_field(be, K("citekey"))))) {
            continue;
        }
        PV *parent = bsec_bibentry(section, cr);
        if (!pv_true(parent)) {
            biber_warn(pv_fmt("Cannot inherit from crossref key '%s' - does it exist?", pv_s(cr)), be);
        }
        else {
            bent_inherit_from(be, parent);
        }
    }
}

/* $dmwe->($msg, $be): biber_warn, or with dieondatamodel biber_error. Perl quirk: biber_error's second parameter is $nodie,
 * and the entry passed there is true, so even with dieondatamodel the run does not stop here. */
static void dm_warn_or_error(bool die_on_dm, PV *msg, PV *be) {
    if (die_on_dm) {
        biber_error(msg, pv_true(be));
    }
    else {
        biber_warn(msg, be);
    }
}

static void dm_warn_all(bool die_on_dm, PV *warnings, PV *be) {
    size_t count = pv_count(warnings);
    for (size_t i = 0; i < count; i++) {
        dm_warn_or_error(die_on_dm, pv_at(warnings, i), be);
    }
}

void bb_validate_datamodel(PV *self) {
    PV *section = current_section(self);
    PV *dm = bcfg_get_dm();

    if (!pv_true(bcfg_getoption(K("validate_datamodel")))) {
        return;
    }
    pl_info("Biber.pm:1709", "Datamodel validation starting");
    bool die_on_dm = pv_true(bcfg_getoption(K("dieondatamodel")));
    PV *citekeys = citekeys_snapshot(section);
    size_t count = pv_count(citekeys);
    for (size_t i = 0; i < count; i++) {
        PV *be = entry_or_die(section, pv_at(citekeys, i), "get_field", "Biber.pm:1713");
        PV *bee = bent_get_field(be, K("entrytype"));
        PV *citekey = bent_get_field(be, K("citekey"));
        PV *et = bent_get_field(be, K("entrytype"));
        PV *ds = bsec_get_keytods(section, citekey);

        /* default entrytype to MISC type if not a known type */
        if (!pv_true(bdm_is_entrytype(dm, et))) {
            dm_warn_or_error(die_on_dm,
                             pv_fmt("Datamodel: %s entry '%s' (%s): Invalid entry type '%s' - defaulting to 'misc'",
                                    pv_s(bee), pv_s(citekey), pv_s(ds), pv_s(bent_get_field(be, K("entrytype")))),
                             be);
            bent_set_field(be, K("entrytype"), K("misc"));
            et = K("misc");
        }

        /* Are all fields valid fields? XDATA and SET are generic containers for any field. */
        if (!pv_eq(et, "xdata") && !pv_eq(et, "set")) {
            PV *fields = bent_datafields(be);
            size_t nfields = pv_count(fields);
            for (size_t j = 0; j < nfields; j++) {
                PV *ef = pv_at(fields, j);
                if (!pv_true(bdm_is_field_for_entrytype(dm, et, ef))) {
                    dm_warn_or_error(die_on_dm,
                                     pv_fmt("Datamodel: %s entry '%s' (%s): Invalid field '%s' for entrytype '%s'",
                                            pv_s(bee), pv_s(citekey), pv_s(ds), pv_s(ef), pv_s(et)),
                                     be);
                }
            }
        }

        dm_warn_all(die_on_dm, bdm_check_mandatory_constraints(dm, be), be);
        dm_warn_all(die_on_dm, bdm_check_conditional_constraints(dm, be), be);
        dm_warn_all(die_on_dm, bdm_check_datatypes(dm, be), be);
        dm_warn_all(die_on_dm, bdm_check_data_constraints(dm, be), be);
    }
    pl_info("Biber.pm:1759", "Datamodel validation complete");
}

/* The use<namepart> check of process_namedis: the option, overridden per namelist then per name. */
static bool namepart_use_ok(PV *np, PV *npn, PV *secnum, PV *bee, PV *citekey, PV *nl, PV *n) {
    if (!pv_true(pv_get(np, "use"))) {
        return true;
    }
    PV *useok = bcfg_getblxoption(secnum, pv_fmt("use%s", pv_s(npn)), bee, citekey);
    PV *nlval = use_accessor(nl, "NAMELIST", "Biber::Entry::Names", npn);
    if (pv_defined(nlval)) {
        useok = nlval;
    }
    PV *nval = use_accessor(n, "NAME", "Biber::Entry::Name", npn);
    if (pv_defined(nval)) {
        useok = nval;
    }
    return pv_true(useok);
}

static PV *pair(PV *a, PV *b) {
    PV *p = pv_array();
    pv_push(p, a);
    pv_push(p, b);
    return p;
}

PV *bb_process_namedis(PV *self, PV *citekey, PV *dlist) {
    PV *secnum = bb_get_current_section(self);
    PV *section = current_section(self);
    PV *dmh = bcfg_get_dm_helpers();

    PV *untname = bdl_get_uniquenametemplatename(dlist);

    PV *be = entry_or_die(section, citekey, "get_field", "Biber.pm:1783");
    PV *bee = bent_get_field(be, K("entrytype"));

    PV *un = bcfg_getblxoption(secnum, K("uniquename"), bee, citekey);
    PV *ul = bcfg_getblxoption(secnum, K("uniquelist"), bee, citekey);

    /* Can be per-entry */
    PV *entry_untname = bcfg_getblxoption(secnum, K("uniquenametemplatename"), NULL, citekey);
    if (pv_defined(entry_untname)) {
        untname = entry_untname;
    }

    PV *namedis = pv_undef();

    PV *namelists = pv_get(dmh, "namelistsall");
    size_t nlists = pv_count(namelists);
    for (size_t li = 0; li < nlists; li++) {
        PV *pn = pv_at(namelists, li);
        PV *nl = bent_get_field(be, pn);
        if (!pv_true(nl)) {
            continue;
        }
        PV *nlid = pv_get(nl, "id");

        /* per-namelist uniquenametemplatename, uniquelist, uniquename */
        if (pv_defined(pv_get(nl, "uniquenametemplatename"))) {
            untname = pv_get(nl, "uniquenametemplatename");
        }
        if (pv_defined(pv_get(nl, "uniquelist"))) {
            ul = pv_get(nl, "uniquelist");
        }
        if (pv_defined(pv_get(nl, "uniquename"))) {
            un = pv_get(nl, "uniquename");
        }

        PV *names = bnames_names(nl);
        size_t nnames = pv_count(names);
        for (size_t ni = 0; ni < nnames; ni++) {
            PV *n = pv_at(names, ni);
            PV *nid = pv_get(n, "id");

            BStr namestring = {0};
            PV *namestrings = pv_array();
            PV *namedisschema = pv_array();

            /* per-name uniquenametemplatename */
            if (pv_defined(pv_get(n, "uniquenametemplatename"))) {
                untname = pv_get(n, "uniquenametemplatename");
            }

            /* No template would loop forever in the disambiguation code */
            PV *templates = bcfg_getblxoption(NULL, K("uniquenametemplate"), NULL, NULL);
            if (!pv_true(pv_get(templates, pv_s(untname)))) {
                biber_error(pv_fmt("No uniquenametemplate called '%s' found, cannot continue.", pv_s(untname)), false);
                /* Only reached with nodieonerror: Perl then goes on, and its `foreach` over the missing template
                 * autovivifies it as an empty list. */
                if (!pv_is_array(pv_get(templates, pv_s(untname)))) {
                    pv_set(templates, pv_s(untname), pv_array());
                }
            }
            PV *template = pv_get(templates, pv_s(untname));

            /* per-name uniquename */
            if (pv_defined(pv_get(n, "uniquename"))) {
                un = pv_get(n, "uniquename");
            }

            PV *nameun = un;

            /* First the base part ... */
            BStr base = {0};
            PV *baseparts = pv_undef();
            size_t nparts = pv_count(template);
            for (size_t pi = 0; pi < nparts; pi++) {
                PV *np = pv_at(template, pi);
                if (!pv_true(pv_get(np, "base"))) {
                    continue;
                }
                PV *npn = pv_get(np, "namepart");
                PV *p = bename_get_namepart(n, npn);
                if (!pv_true(p)) {
                    continue;
                }
                if (!namepart_use_ok(np, npn, secnum, bee, citekey, nl, n)) {
                    continue;
                }
                bstr_add(&base, pv_s(p), pv_len(p));
                if (!pv_is_array(baseparts)) {
                    baseparts = pv_array();
                }
                pv_push(baseparts, npn);
            }

            bstr_add(&namestring, bstr_cstr(&base), base.length);
            pv_push(namestrings, pv_strn(bstr_cstr(&base), base.length));
            bstr_free(&base);
            if (pv_defined(baseparts)) {
                pv_push(namedisschema, pair(K("base"), baseparts));
            }

            /* ... then the non-base parts, each adding to the last disambiguation level */
            for (size_t pi = 0; pi < nparts; pi++) {
                PV *np = pv_at(template, pi);
                if (pv_true(pv_get(np, "base"))) {
                    continue;
                }
                PV *disambiguation = pv_get(np, "disambiguation");
                if (pv_defined(disambiguation) && pv_eq(disambiguation, "none")) {
                    continue;
                }

                PV *npn = pv_get(np, "namepart");

                PV *level = disambiguation;
                if (!pv_defined(level)) {
                    const char *unkey = "false";
                    if (pv_defined(un)) {
                        unkey = pv_s(un);
                    }
                    level = pv_get(bconst_UNIQUENAME_CONTEXTS, unkey);
                }
                PV *lastns = pv_last(namestrings);

                PV *p = bename_get_namepart(n, npn);
                if (!pv_true(p)) {
                    continue;
                }
                PV *pinits = bename_get_namepart_initial(n, npn);
                if (!namepart_use_ok(np, npn, secnum, bee, citekey, nl, n)) {
                    continue;
                }

                bstr_add(&namestring, pv_s(p), pv_len(p));

                PV *flevel = pl_fc(level);
                if (pv_eq(flevel, "full")) {
                    /* only full disambiguation */
                    pv_push(namestrings, pl_concat(lastns, p));
                    pv_push(namedisschema, pair(npn, K("fullonly")));
                }
                if (pv_eq(flevel, "initorfull")) {
                    pv_push(namestrings, pl_concat(lastns, pl_join("", pinits)));
                    pv_push(namedisschema, pair(npn, K("init")));
                    pv_push(namestrings, pl_concat(lastns, p));
                    pv_push(namedisschema, pair(npn, K("full")));
                }
                else if (pv_eq(flevel, "init")) {
                    pv_push(namestrings, pl_concat(lastns, pl_join("", pinits)));
                    pv_push(namedisschema, pair(npn, K("init")));
                }
            }

            PV *nltype = pv_get(nl, "type");
            PV *stripped = pv_array();
            size_t nstrings = pv_count(namestrings);
            for (size_t si = 0; si < nstrings; si++) {
                pv_push(stripped, butil_strip_nonamestring(pv_at(namestrings, si), nltype));
            }

            /* namelistul: the effective uniquelist at the level of the list holding the name */
            PV *info = pv_hash();
            pv_set(info, "nameun", nameun);
            pv_set(info, "namelistul", ul);
            pv_set(info, "namestring",
                   butil_strip_nonamestring(pv_strn(bstr_cstr(&namestring), namestring.length), nltype));
            pv_set(info, "namestrings", stripped);
            pv_set(info, "namedisschema", namedisschema);
            bstr_free(&namestring);

            if (!pv_is_hash(namedis)) {
                namedis = pv_hash();
            }
            pv_set(pv_vivify(namedis, pv_s(nlid), NULL), pv_s(nid), info);
        }
    }

    return namedis;
}

void bb_postprocess_sets(PV *self) {
    PV *section = current_section(self);
    PV *citekeys = citekeys_snapshot(section);
    size_t count = pv_count(citekeys);
    for (size_t i = 0; i < count; i++) {
        bb_process_sets(self, pv_at(citekeys, i));
    }
}

void bb_process_entries_static(PV *self) {
    PV *section = current_section(self);
    PV *citekeys = citekeys_snapshot(section);
    size_t count = pv_count(citekeys);
    for (size_t i = 0; i < count; i++) {
        PV *citekey = pv_at(citekeys, i);
        bb_process_nocite(self, citekey);
        bb_process_labelname(self, citekey);
        bb_process_labeldate(self, citekey);
        bb_process_labeltitle(self, citekey);
        bb_process_presort(self, citekey);
    }
}

void bb_process_entries_pre(PV *self, PV *dlist) {
    PV *section = current_section(self);
    PV *citekeys = citekeys_snapshot(section);
    size_t count = pv_count(citekeys);
    for (size_t i = 0; i < count; i++) {
        PV *citekey = pv_at(citekeys, i);
        PV *namedis = bb_process_namedis(self, citekey, dlist);

        /* Perl: `keys %$namedis` (hash order); set_namedis stores by id, so the order does not matter. */
        size_t nlists = pv_keys_count(namedis);
        for (size_t li = 0; li < nlists; li++) {
            const char *nlid = pv_key_at(namedis, li);
            PV *byname = pv_value_at(namedis, li);
            size_t nnames = pv_keys_count(byname);
            for (size_t ni = 0; ni < nnames; ni++) {
                const char *nid = pv_key_at(byname, ni);
                PV *info = pv_value_at(byname, ni);
                /* Only skip when both effective uniquelist and uniquename are 'false' */
                if (pv_eq(pv_get(info, "nameun"), "false") && pv_eq(pv_get(info, "namelistul"), "false")) {
                    continue;
                }
                bdl_set_namedis(dlist, pv_str(nlid), pv_str(nid), pv_get(info, "namestring"), pv_get(info, "namestrings"),
                                pv_get(info, "namedisschema"));
            }
        }
    }
}

void bb_process_entries_post(PV *self, PV *dlist) {
    PV *section = current_section(self);
    PV *citekeys = citekeys_snapshot(section);
    size_t count = pv_count(citekeys);
    for (size_t i = 0; i < count; i++) {
        PV *citekey = pv_at(citekeys, i);
        bb_process_fullhash(self, citekey, dlist);
        bb_process_labelalpha(self, citekey, dlist);
        bb_process_extraalpha(self, citekey, dlist);
        bb_process_extradate(self, citekey, dlist);
        bb_process_extraname(self, citekey, dlist);
        bb_process_extratitle(self, citekey, dlist);
        bb_process_extratitleyear(self, citekey, dlist);
        bb_process_workuniqueness(self, citekey, dlist);
        bb_process_namehash(self, citekey, dlist);
        bb_process_pername_hashes(self, citekey, dlist);
        bb_process_uniqueprimaryauthor(self, citekey, dlist);
    }
}

void bb_process_entries_final(PV *self, PV *dlist) {
    PV *section = current_section(self);
    PV *citekeys = citekeys_snapshot(section);
    size_t count = pv_count(citekeys);
    for (size_t i = 0; i < count; i++) {
        PV *citekey = pv_at(citekeys, i);
        bb_generate_singletitle(self, citekey, dlist);
        bb_generate_uniquetitle(self, citekey, dlist);
        bb_generate_uniquebaretitle(self, citekey, dlist);
        bb_generate_uniquework(self, citekey, dlist);
        bb_generate_uniquepa(self, citekey, dlist);
    }
}

void bb_process_uniqueprimaryauthor(PV *self, PV *citekey, PV *dlist) {
    PV *section = current_section(self);
    PV *be = entry_or_die(section, citekey, "get_field", "Biber.pm:2145");
    PV *bee = bent_get_field(be, K("entrytype"));

    PV *lni = bent_get_labelname_info(be);
    if (!pv_true(lni)) {
        return;
    }
    if (!pv_true(bcfg_getblxoption(NULL, K("uniqueprimaryauthor"), bee, citekey))) {
        return;
    }
    PV *nl = bent_get_field(be, lni);
    if (!pv_is_hash(nl)) {
        pl_die("Biber.pm:2160", "Can't call method \"get_id\" on an undefined value (entry '%s')", pv_s(citekey));
    }
    PV *namedis = bb_process_namedis(self, citekey, dlist);
    PV *first_name = bnames_nth_name(nl, K("1"));
    PV *info = pv_get(pv_get(namedis, pv_s(pv_get(nl, "id"))), pv_s(pv_get(first_name, "id")));
    PV *nds = pv_get(info, "namedisschema");
    PV *nss = pv_get(info, "namestrings");
    PV *pabase = pv_undef();

    size_t count = pv_count(nds);
    for (size_t i = 0; i < count; i++) {
        PV *se = pv_at(nds, i);
        if (pv_eq(pv_at(se, 0), "base")) {
            pabase = pv_at(nss, i);
        }
    }

    bdl_set_entryfield(dlist, citekey, K("seenprimaryauthor"), pabase);
    bdl_incr_seenpa(dlist, pabase, pv_get(first_name, "hash"));
}

void bb_process_workuniqueness(PV *self, PV *citekey, PV *dlist) {
    PV *section = current_section(self);
    PV *be = entry_or_die(section, citekey, "get_field", "Biber.pm:2185");
    PV *bee = bent_get_field(be, K("entrytype"));

    PV *identifier = NULL;
    PV *lni = bent_get_labelname_info(be);
    PV *lti = bent_get_labeltitle_info(be);

    /* ignore settings from inheritance data? */
    PV *ignore = bcfg_get_uniq_ignore(citekey);

    /* A data clone with skipbib set records no uniqueness information */
    PV *options = bent_get_field(be, K("options"));
    if (pv_true(options)) {
        if (pv_array_has_str(options, "skipbib")) {
            return;
        }
    }

    /* singletitle: fullhash, as this is not a test of visible information only */
    if (pv_true(lni) && pv_true(bcfg_getblxoption(NULL, K("singletitle"), bee, citekey))) {
        identifier = bb__getfullhash(self, citekey, bent_get_field(be, lni), dlist);
        /* When both labelname and labeltitle were inherited, singletitle can still be true */
        PV *ign = pv_get(ignore, "singletitle");
        bool skip = pv_true(lni) && first_fc_eq(lni, ign) && pv_true(lti) && first_fc_eq(lti, ign);
        if (!skip) {
            bdl_incr_seenname(dlist, identifier);
        }
        bdl_set_entryfield(dlist, citekey, K("seenname"), identifier);
    }

    /* uniquetitle */
    if (pv_true(lti) && pv_true(bcfg_getblxoption(NULL, K("uniquetitle"), bee, citekey))) {
        identifier = bent_get_field(be, lti);
        if (!first_fc_eq(lti, pv_get(ignore, "uniquetitle"))) {
            bdl_incr_seentitle(dlist, identifier);
        }
        bdl_set_entryfield(dlist, citekey, K("seentitle"), identifier);
    }

    /* uniquebaretitle: labeltitle and no labelname */
    if (pv_true(lti) && !pv_true(lni) && pv_true(bcfg_getblxoption(NULL, K("uniquebaretitle"), bee, citekey))) {
        identifier = bent_get_field(be, lti);
        if (!first_fc_eq(lti, pv_get(ignore, "uniquebaretitle"))) {
            bdl_incr_seenbaretitle(dlist, identifier);
        }
        bdl_set_entryfield(dlist, citekey, K("seenbaretitle"), identifier);
    }

    /* uniquework */
    if (pv_true(lni) && pv_true(lti) && pv_true(bcfg_getblxoption(NULL, K("uniquework"), bee, citekey))) {
        identifier = pl_concat(bb__getfullhash(self, citekey, bent_get_field(be, lni), dlist), bent_get_field(be, lti));
        PV *ign = pv_get(ignore, "uniquework");
        bool skip = first_fc_eq(lni, ign) && first_fc_eq(lti, ign);
        if (!skip) {
            bdl_incr_seenwork(dlist, identifier);
        }
        bdl_set_entryfield(dlist, citekey, K("seenwork"), identifier);
    }
}

void bb_process_extradate(PV *self, PV *citekey, PV *dlist) {
    PV *secnum = bb_get_current_section(self);
    PV *section = current_section(self);
    PV *be = entry_or_die(section, citekey, "get_field", "Biber.pm:2271");
    PV *bee = bent_get_field(be, K("entrytype"));
    PV *dm = bcfg_get_dm();

    if (!pv_true(bcfg_getblxoption(NULL, K("labeldateparts"), bee, citekey))) {
        return;
    }
    if (pv_true(bcfg_getblxoption(secnum, K("skiplab"), bee, citekey))) {
        return;
    }

    PV *contexthash = K("");
    PV *edc = bcfg_getblxoption(NULL, K("extradatecontext"), NULL, NULL);
    size_t nfields = pv_count(edc);
    for (size_t i = 0; i < nfields; i++) {
        PV *fieldc = pv_get(pv_at(edc, i), "content");
        if (starts_with_more(fieldc, "label")) {
            /* m/^label.+/ (no /s: a newline after "label" would not match; field names have none) */
            fieldc = label_info(be, fieldc);
        }
        PV *fv = get_field_any(be, fieldc);
        if (!pv_true(fv)) {
            continue;
        }
        if (pv_true(bdm_field_is_datatype(dm, K("name"), fieldc))) {
            contexthash = bb__getnamehash_u(self, citekey, fv, dlist);
        }
        else if (pv_true(bdm_field_is_fieldtype(dm, K("list"), fieldc))) {
            contexthash = pl_md5_hex(pl_nfc(butil_normalise_string_hash(pl_join("", fv))));
        }
        else {
            contexthash = pl_md5_hex(pl_nfc(butil_normalise_string_hash(fv)));
        }
        break;
    }

    BStr datestring = {0};
    PV *edspec = bcfg_getblxoption(NULL, K("extradatespec"), NULL, NULL);
    PV *edscope = pv_undef();
    /* Each scope: the first field found in it */
    size_t nscopes = pv_count(edspec);
    for (size_t i = 0; i < nscopes; i++) {
        PV *scope = pv_at(edspec, i);
        size_t n = pv_count(scope);
        for (size_t j = 0; j < n; j++) {
            PV *field = pv_at(scope, j);
            PV *value = bent_get_field(be, field);
            if (pv_defined(value)) {
                bstr_add(&datestring, pv_s(value), pv_len(value));
                edscope = field;
                break;
            }
        }
    }
    PV *datestring_pv = pv_strn(bstr_cstr(&datestring), datestring.length);
    bstr_free(&datestring);

    PV *tracking_string = pv_fmt("%s,%s", pv_s(contexthash), pv_s(datestring_pv));

    bent_set_field(be, K("extradatescope"), edscope);
    bdl_set_entryfield(dlist, citekey, K("nametitledateparts"), tracking_string);
    bdl_incr_seen_nametitledateparts(dlist, contexthash, datestring_pv);
}

void bb_process_extraname(PV *self, PV *citekey, PV *dlist) {
    PV *secnum = bb_get_current_section(self);
    PV *section = current_section(self);
    PV *be = entry_or_die(section, citekey, "get_field", "Biber.pm:2347");
    PV *bee = bent_get_field(be, K("entrytype"));

    if (pv_true(bcfg_getblxoption(secnum, K("skiplab"), bee, citekey))) {
        return;
    }

    PV *namehash = pv_undef();
    PV *lni = bent_get_labelname_info(be);
    if (pv_true(lni)) {
        namehash = bb__getnamehash_u(self, citekey, bent_get_field(be, lni), dlist);
    }

    /* No extraname without a labelname */
    if (pv_defined(namehash)) {
        bdl_set_entryfield(dlist, citekey, K("labelnamehash"), namehash);
        bdl_incr_seen_labelname(dlist, namehash);
    }
}

void bb_process_extratitle(PV *self, PV *citekey, PV *dlist) {
    PV *secnum = bb_get_current_section(self);
    PV *section = current_section(self);
    PV *be = entry_or_die(section, citekey, "get_field", "Biber.pm:2382");
    PV *bee = bent_get_field(be, K("entrytype"));

    /* Unlike extradate, tracked even with an empty labelname */
    if (!pv_true(bcfg_getblxoption(NULL, K("labeltitle"), bee, NULL))) {
        return;
    }
    if (pv_true(bcfg_getblxoption(secnum, K("skiplab"), bee, citekey))) {
        return;
    }

    PV *namehash = K("");
    PV *lni = bent_get_labelname_info(be);
    if (pv_true(lni)) {
        namehash = bb__getnamehash_u(self, citekey, bent_get_field(be, lni), dlist);
    }

    PV *lti = bent_get_labeltitle_info(be);
    PV *title_string = get_field_any(be, lti);
    if (!pv_defined(title_string)) {
        title_string = K("");
    }

    PV *nametitle_string = pv_fmt("%s,%s", pv_s(namehash), pv_s(title_string));
    bdl_set_entryfield(dlist, citekey, K("nametitle"), nametitle_string);
    bdl_incr_seen_nametitle(dlist, namehash, title_string);
}

void bb_process_extratitleyear(PV *self, PV *citekey, PV *dlist) {
    PV *secnum = bb_get_current_section(self);
    PV *section = current_section(self);
    PV *be = entry_or_die(section, citekey, "get_field", "Biber.pm:2436");
    PV *bee = bent_get_field(be, K("entrytype"));

    if (!pv_true(bcfg_getblxoption(NULL, K("labeltitleyear"), bee, citekey))) {
        return;
    }
    if (pv_true(bcfg_getblxoption(secnum, K("skiplab"), bee, citekey))) {
        return;
    }

    PV *lti = bent_get_labeltitle_info(be);
    PV *title_string = get_field_any(be, lti);
    if (!pv_defined(title_string)) {
        title_string = K("");
    }

    /* labelyear can be a range */
    PV *year_string = bent_get_field(be, K("labelyear"));
    if (!pv_true(year_string)) {
        year_string = bent_get_field(be, K("year"));
    }
    if (!pv_true(year_string)) {
        year_string = K("");
    }

    PV *titleyear_string = pv_fmt("%s,%s", pv_s(title_string), pv_s(year_string));
    bdl_set_entryfield(dlist, citekey, K("titleyear"), titleyear_string);
    bdl_incr_seen_titleyear(dlist, title_string, year_string);
}

/* [ 'skipbib', 'skiplab', 'skipbiblist', 'uniquename=false', 'uniquelist=false' ]: a new array each time, since
 * process_entry_options edits its elements in place. */
static PV *dataonly_options(void) {
    PV *options = pv_array();
    pv_push(options, pv_str("skipbib"));
    pv_push(options, pv_str("skiplab"));
    pv_push(options, pv_str("skipbiblist"));
    pv_push(options, pv_str("uniquename=false"));
    pv_push(options, pv_str("uniquelist=false"));
    return options;
}

void bb_process_sets(PV *self, PV *citekey) {
    PV *secnum = bb_get_current_section(self);
    PV *section = current_section(self);
    /* Perl: get_set_children is `keys %{...}` (hash order); each member is handled on its own. */
    PV *entrysetkeys = bsec_get_set_children(section, citekey);
    if (pv_count(entrysetkeys) > 0) {
        /* The Biber parts of the virtual "dataonly" options for members, and their "entryset" field */
        size_t count = pv_count(entrysetkeys);
        for (size_t i = 0; i < count; i++) {
            PV *member = pv_at(entrysetkeys, i);
            PV *me = bsec_bibentry(section, member);
            butil_process_entry_options(member, dataonly_options(), secnum);

            /* get_datafield, not get_field: we add a derived 'entryset' below and a member of several sets would trip */
            if (!pv_defined(me) || !pv_is_hash(me)) {
                pl_die("Biber.pm:2615", "Can't call method \"get_datafield\" on an undefined value (entry '%s')",
                       pv_s(member));
            }
            if (pv_true(bent_get_datafield(me, K("entryset")))) {
                biber_warn(pv_fmt("Field 'entryset' is no longer needed in set member entries in Biber - ignoring in entry "
                                  "'%s'",
                                  pv_s(member)),
                           me);
                bent_del_field(me, K("entryset"));
            }
            /* This ends up as \inset{} in the bbl */
            PV *parent = pv_array();
            pv_push(parent, citekey);
            bent_set_field(me, K("entryset"), parent);
        }
        /* (Biber's "No entryset found" warning sits here, inside the branch where the list is not empty: unreachable.) */
    }
    else {
        /* Members not yet seen as such through their set */
        if (pv_count(bsec_get_set_parents(section, citekey)) > 0) {
            butil_process_entry_options(citekey, dataonly_options(), secnum);
        }
    }
}

void bb_process_nocite(PV *self, PV *citekey) {
    PV *section = current_section(self);
    PV *be = entry_or_die(section, citekey, "set_field", "Biber.pm:2660");
    /* Specifically nocited, or \nocite{*} and not specifically cited */
    if (pv_true(bsec_is_nocite(section, citekey)) ||
        (pv_true(bsec_is_allkeys_nocite(section)) && !pv_true(bsec_is_specificcitekey(section, citekey)))) {
        bent_set_field(be, K("nocite"), K("1"));
    }
}

void bb_process_labelname(PV *self, PV *citekey) {
    PV *secnum = bb_get_current_section(self);
    PV *section = current_section(self);
    PV *be = entry_or_die(section, citekey, "get_field", "Biber.pm:2677");
    PV *bee = bent_get_field(be, K("entrytype"));
    PV *lnamespec = bcfg_getblxoption(NULL, K("labelnamespec"), bee, NULL);
    PV *dmh = bcfg_get_dm_helpers();
    PV *namelistsall = pv_get(dmh, "namelistsall");

    /* First the normal labelname */
    size_t count = pv_count(lnamespec);
    for (size_t i = 0; i < count; i++) {
        PV *ln = pv_get(pv_at(lnamespec, i), "content");
        PV *lnameopt = ln;
        /* /\Ashort(\X+)\z/xms */
        if (starts_with_more(ln, "short")) {
            lnameopt = pv_strn(pv_s(ln) + 5, pv_len(ln) - 5);
        }

        if (!pv_array_has_str(namelistsall, pv_s(ln))) {
            biber_warn(pv_fmt("Labelname candidate '%s' is not a name field - skipping", pv_s(ln)), NULL);
            continue;
        }

        /* A biblatex option controlling the use of this labelname */
        PV *useopt = pv_fmt("use%s", pv_s(lnameopt));
        if (pv_true(pv_get(bconst_CONFIG_OPTSCOPE_BIBLATEX, pv_s(useopt))) &&
            !pv_true(bcfg_getblxoption(secnum, useopt, bee, citekey))) {
            continue;
        }

        if (pv_true(bent_get_field(be, ln))) {
            bent_set_labelname_info(be, ln);
            break;
        }
    }

    /* Again for the fullhash labelname, which ignores SHORT* fields */
    for (size_t i = 0; i < count; i++) {
        PV *ln = pv_get(pv_at(lnamespec, i), "content");
        /* /\Ashort(.+)\z/xms */
        if (starts_with_more(ln, "short")) {
            continue;
        }

        /* Already warned about above */
        if (!pv_array_has_str(namelistsall, pv_s(ln))) {
            continue;
        }

        PV *useopt = pv_fmt("use%s", pv_s(ln));
        if (pv_true(pv_get(bconst_CONFIG_OPTSCOPE_BIBLATEX, pv_s(useopt))) &&
            !pv_true(bcfg_getblxoption(secnum, useopt, bee, citekey))) {
            continue;
        }

        if (pv_true(bent_get_field(be, ln))) {
            bent_set_labelnamefh_info(be, ln);
            break;
        }
    }
}

/* labelX gets "\bibdatedash " and the end value when the end differs from the start. */
static void label_range(PV *be, const char *label, PV *startfield, PV *endfield) {
    PV *end = bent_get_field(be, endfield);
    if (!pv_true(end)) {
        return;
    }
    PV *start = get_field_any(be, startfield);
    if (pl_eq(start, end)) {
        return;
    }
    PV *current = bent_get_field(be, pv_str(label));
    bent_set_field(be, pv_str(label), pv_fmt("%s\\bibdatedash %s", pv_s(current), pv_s(end)));
}

void bb_process_labeldate(PV *self, PV *citekey) {
    PV *section = current_section(self);
    PV *be = entry_or_die(section, citekey, "get_field", "Biber.pm:2777");
    PV *bee = bent_get_field(be, K("entrytype"));
    PV *dm = bcfg_get_dm();

    if (!pv_true(bcfg_getblxoption(NULL, K("labeldateparts"), bee, citekey))) {
        return;
    }

    PV *ldatespec = bcfg_getblxoption(NULL, K("labeldatespec"), bee, NULL);
    size_t count = pv_count(ldatespec);
    for (size_t i = 0; i < count; i++) {
        PV *lds = pv_at(ldatespec, i);
        PV *pseudodate = pv_undef();
        PV *ld = pv_get(lds, "content");
        PV *type = pv_get(lds, "type");
        if (pv_eq(type, "field")) {
            PV *ldy = ld;
            PV *ldey = pv_undef();
            PV *ldm = pv_undef();
            PV *ldd = pv_undef();
            PV *ldhour = pv_undef();
            PV *ldmin = pv_undef();
            PV *ldsec = pv_undef();
            PV *ldtz = pv_undef();
            PV *datetype = K("");

            /* This loses the distinction between DATE and YEAR fields, as wanted */
            if (pv_true(bdm_field_is_datatype(dm, K("date"), ld))) {
                /* $ld =~ s/date\z//xmsr */
                if (ends_with(ld, "date")) {
                    datetype = pv_strn(pv_s(ld), pv_len(ld) - 4);
                }
                else {
                    datetype = ld;
                }
                ldy = pv_fmt("%syear", pv_s(datetype));
                ldey = pv_fmt("%sendyear", pv_s(datetype));
                ldm = pv_fmt("%smonth", pv_s(datetype));
                ldd = pv_fmt("%sday", pv_s(datetype));
                ldhour = pv_fmt("%shour", pv_s(datetype));
                ldmin = pv_fmt("%sminute", pv_s(datetype));
                ldsec = pv_fmt("%ssecond", pv_s(datetype));
                ldtz = pv_fmt("%stimezone", pv_s(datetype));
            }
            else {
                /* a split date field that is not ISO8601-2: a pseudo-year */
                pseudodate = K("1");
            }

            /* A labeldate always has a year or an endyear */
            if (pv_defined(bent_get_field(be, ldy)) || pv_defined(get_field_any(be, ldey))) {
                PV *df = pv_hash();
                pv_set(df, "year", ldy);
                pv_set(df, "month", ldm);
                pv_set(df, "day", ldd);
                pv_set(df, "hour", ldhour);
                pv_set(df, "minute", ldmin);
                pv_set(df, "second", ldsec);
                pv_set(df, "timezone", ldtz);
                pv_set(df, "pseudodate", pseudodate);
                if (pv_true(pseudodate)) {
                    pv_set(df, "source", ldy);
                }
                else {
                    pv_set(df, "source", datetype);
                }
                PV *info = pv_hash();
                pv_set(info, "field", df);
                bent_set_labeldate_info(be, info);
                break;
            }
        }
        else if (pv_eq(type, "string")) {
            /* labelyear fallback string */
            PV *info = pv_hash();
            pv_set(info, "string", ld);
            bent_set_labeldate_info(be, info);
            break;
        }
    }

    /* Construct label* (may be unset because of skiplab) */
    PV *ldi = bent_get_labeldate_info(be);
    if (!pv_true(ldi)) {
        return;
    }
    PV *df = pv_get(ldi, "field");
    if (pv_true(df)) {
        PV *pseudodate = pv_get(df, "pseudodate");
        bent_set_field(be, K("labelyear"), bent_get_field(be, pv_get(df, "year")));
        if (pv_true(pv_get(df, "month"))) {
            bent_set_field(be, K("labelmonth"), bent_get_field(be, pv_get(df, "month")));
        }
        if (pv_true(pv_get(df, "day"))) {
            bent_set_field(be, K("labelday"), bent_get_field(be, pv_get(df, "day")));
        }
        if (pv_true(pv_get(df, "hour"))) {
            bent_set_field(be, K("labelhour"), bent_get_field(be, pv_get(df, "hour")));
        }
        if (pv_true(pv_get(df, "minute"))) {
            bent_set_field(be, K("labelminute"), bent_get_field(be, pv_get(df, "minute")));
        }
        if (pv_true(pv_get(df, "second"))) {
            bent_set_field(be, K("labelsecond"), bent_get_field(be, pv_get(df, "second")));
        }
        if (pv_true(pv_get(df, "timezone"))) {
            bent_set_field(be, K("labeltimezone"), bent_get_field(be, pv_get(df, "timezone")));
        }
        bent_set_field(be, K("labeldatesource"), pv_get(df, "source"));

        /* my ($ytype) = $df->{year} =~ /\A(\X*)year\z/xms; ... // '' */
        PV *yearfield = pv_get(df, "year");
        PV *ytype = K("");
        if (ends_with(yearfield, "year")) {
            ytype = pv_strn(pv_s(yearfield), pv_len(yearfield) - 4);
        }

        /* labelyear from the start and end years; endyear ignored when equal to year */
        PV *endyearfield = pv_fmt("%sendyear", pv_s(ytype));
        if (pv_true(bent_field_exists(be, endyearfield))) {
            PV *year = bent_get_field(be, yearfield);
            PV *endyear = bent_get_field(be, endyearfield);
            if (!pl_eq(year, endyear)) {
                PV *labelyear = bent_get_field(be, K("labelyear"));
                bent_set_field(be, K("labelyear"), pv_fmt("%s\\bibdatedash %s", pv_s(labelyear), pv_s(endyear)));
            }
        }

        if (!pv_true(pseudodate)) {
            label_range(be, "labelmonth", pv_get(df, "month"), pv_fmt("%sendmonth", pv_s(ytype)));
            label_range(be, "labelday", pv_get(df, "day"), pv_fmt("%sendday", pv_s(ytype)));
            label_range(be, "labelhour", pv_get(df, "hour"), pv_fmt("%sendhour", pv_s(ytype)));
            label_range(be, "labelminute", pv_get(df, "minute"), pv_fmt("%sendminute", pv_s(ytype)));
            label_range(be, "labelsecond", pv_get(df, "second"), pv_fmt("%sendsecond", pv_s(ytype)));
        }
        return;
    }
    PV *ys = pv_get(ldi, "string");
    if (pv_true(ys)) {
        /* labeldatesource from a fallback string */
        bent_set_field(be, K("labeldatesource"), ys);
    }
}

void bb_process_labeltitle(PV *self, PV *citekey) {
    PV *section = current_section(self);
    PV *be = entry_or_die(section, citekey, "get_field", "Biber.pm:2903");
    PV *bee = bent_get_field(be, K("entrytype"));

    PV *ltitlespec = bcfg_getblxoption(NULL, K("labeltitlespec"), bee, NULL);
    size_t count = pv_count(ltitlespec);
    for (size_t i = 0; i < count; i++) {
        PV *ltn = pv_get(pv_at(ltitlespec, i), "content");
        PV *lt = bent_get_field(be, ltn);
        if (pv_true(lt)) {
            bent_set_labeltitle_info(be, ltn);
            bent_set_field(be, K("labeltitle"), lt);
            break;
        }
    }
}

void bb_process_fullhash(PV *self, PV *citekey, PV *dlist) {
    PV *section = current_section(self);
    PV *be = entry_or_die(section, citekey, "get_labelnamefh_info", "Biber.pm:2930");
    PV *dmh = bcfg_get_dm_helpers();

    /* From the labelname, ignoring SHORT* fields and max/mincitenames */
    PV *lnfhi = bent_get_labelnamefh_info(be);
    if (pv_true(lnfhi)) {
        PV *lnfh = bent_get_field(be, lnfhi);
        if (pv_true(lnfh)) {
            bdl_set_entryfield(dlist, citekey, K("fullhash"), bb__getfullhash(self, citekey, lnfh, dlist));
            bdl_set_entryfield(dlist, citekey, K("fullhashraw"), bb__getfullhashraw(self, citekey, lnfh, dlist));
        }
    }

    /* Every name field */
    PV *namelists = pv_get(dmh, "namelistsall");
    size_t count = pv_count(namelists);
    for (size_t i = 0; i < count; i++) {
        PV *n = pv_at(namelists, i);
        PV *nv = bent_get_field(be, n);
        if (!pv_true(nv)) {
            continue;
        }
        bdl_set_entryfield(dlist, citekey, pv_fmt("%sfullhash", pv_s(n)), bb__getfullhash(self, citekey, nv, dlist));
        bdl_set_entryfield(dlist, citekey, pv_fmt("%sfullhashraw", pv_s(n)),
                           bb__getfullhashraw(self, citekey, nv, dlist));
    }
}

void bb_process_namehash(PV *self, PV *citekey, PV *dlist) {
    PV *section = current_section(self);
    PV *be = entry_or_die(section, citekey, "get_labelname_info", "Biber.pm:2964");
    PV *dmh = bcfg_get_dm_helpers();

    /* From the labelname */
    PV *lni = bent_get_labelname_info(be);
    if (pv_true(lni)) {
        PV *ln = bent_get_field(be, lni);
        if (pv_true(ln)) {
            bdl_set_entryfield(dlist, citekey, K("namehash"), bb__getnamehash(self, citekey, ln, dlist, NULL));
            bdl_set_entryfield(dlist, citekey, K("bibnamehash"), bb__getnamehash(self, citekey, ln, dlist, K("1")));
        }
    }

    /* Every name field */
    PV *namelists = pv_get(dmh, "namelistsall");
    size_t count = pv_count(namelists);
    for (size_t i = 0; i < count; i++) {
        PV *n = pv_at(namelists, i);
        PV *nv = bent_get_field(be, n);
        if (!pv_true(nv)) {
            continue;
        }
        bdl_set_entryfield(dlist, citekey, pv_fmt("%snamehash", pv_s(n)),
                           bb__getnamehash(self, citekey, nv, dlist, NULL));
        bdl_set_entryfield(dlist, citekey, pv_fmt("%sbibnamehash", pv_s(n)),
                           bb__getnamehash(self, citekey, nv, dlist, K("1")));
    }
}

void bb_process_pername_hashes(PV *self, PV *citekey, PV *dlist) {
    PV *section = current_section(self);
    PV *be = entry_or_die(section, citekey, "get_field", "Biber.pm:2997");
    PV *dmh = bcfg_get_dm_helpers();

    PV *namelists = pv_get(dmh, "namelistsall");
    size_t count = pv_count(namelists);
    for (size_t i = 0; i < count; i++) {
        PV *nl = bent_get_field(be, pv_at(namelists, i));
        if (!pv_true(nl)) {
            continue;
        }
        PV *names = bnames_names(nl);
        size_t nnames = pv_count(names);
        for (size_t j = 0; j < nnames; j++) {
            PV *n = pv_at(names, j);
            PV *pnhash = bb__genpnhash(self, citekey, nl, n, dlist);
            pv_set(n, "hash", pnhash);
            bdl_set_namehash(dlist, pv_get(nl, "id"), pv_get(n, "id"), pnhash);
        }
    }
}

/* $count < $min ? $count : $min */
static PV *cap_min(PV *count, PV *min) {
    if (pv_num(count) < pv_num(min)) {
        return count;
    }
    return min;
}

/* $count > $max ? ($dlist->get_uniquelist($nlid) // $l_min) : $count */
static PV *visible_with_uniquelist(PV *count, PV *max, PV *l_min, PV *dlist, PV *nlid) {
    if (pv_num(count) > pv_num(max)) {
        PV *ul = bdl_get_uniquelist(dlist, nlid);
        if (pv_defined(ul)) {
            return ul;
        }
        return l_min;
    }
    return count;
}

void bb_process_visible_names(PV *self, PV *dlist) {
    PV *secnum = bb_get_current_section(self);
    PV *section = current_section(self);
    PV *dmh = bcfg_get_dm_helpers();

    PV *citekeys = citekeys_snapshot(section);
    size_t nkeys = pv_count(citekeys);
    for (size_t ki = 0; ki < nkeys; ki++) {
        PV *citekey = pv_at(citekeys, ki);
        PV *be = entry_or_die(section, citekey, "get_field", "Biber.pm:3033");
        PV *bee = bent_get_field(be, K("entrytype"));

        PV *maxcn = bcfg_getblxoption(secnum, K("maxcitenames"), bee, citekey);
        PV *mincn = bcfg_getblxoption(secnum, K("mincitenames"), bee, citekey);
        PV *maxbn = bcfg_getblxoption(secnum, K("maxbibnames"), bee, citekey);
        PV *minbn = bcfg_getblxoption(secnum, K("minbibnames"), bee, citekey);
        PV *maxsn = bcfg_getblxoption(secnum, K("maxsortnames"), bee, citekey);
        PV *minsn = bcfg_getblxoption(secnum, K("minsortnames"), bee, citekey);
        PV *maxan = bcfg_getblxoption(secnum, K("maxalphanames"), bee, citekey);
        PV *minan = bcfg_getblxoption(secnum, K("minalphanames"), bee, citekey);

        PV *namelists = pv_get(dmh, "namelistsall");
        size_t nlists = pv_count(namelists);
        for (size_t li = 0; li < nlists; li++) {
            PV *n = pv_at(namelists, li);
            PV *nl = bent_get_field(be, n);
            if (!pv_true(nl)) {
                continue;
            }

            PV *count = pv_int((long long)pv_iv(bnames_count(nl)));
            PV *nlid = pv_get(nl, "id");

            /* Cap min*names at the count, so that loops to the visibility stay within the list */
            PV *l_mincn = cap_min(count, mincn);
            PV *l_minbn = cap_min(count, minbn);
            PV *l_minsn = cap_min(count, minsn);
            PV *l_minan = cap_min(count, minan);

            /* max/minalphanames ignores uniquelist */
            PV *visible_names_alpha = count;
            if (pv_num(count) > pv_num(maxan)) {
                visible_names_alpha = l_minan;
            }

            PV *visible_names_cite = visible_with_uniquelist(count, maxcn, l_mincn, dlist, nlid);

            /* pluralothers: "et al" must replace more than one name */
            if (pv_true(bcfg_getblxoption(NULL, K("pluralothers"), NULL, NULL)) &&
                pv_num(count) - pv_num(visible_names_cite) == 1) {
                visible_names_cite = count;
            }

            PV *visible_names_bib = visible_with_uniquelist(count, maxbn, l_minbn, dlist, nlid);
            PV *visible_names_sort = visible_with_uniquelist(count, maxsn, l_minsn, dlist, nlid);

            bdl_set_visible_cite(dlist, nlid, visible_names_cite);
            bdl_set_visible_bib(dlist, nlid, visible_names_bib);
            bdl_set_visible_sort(dlist, nlid, visible_names_sort);
            bdl_set_visible_alpha(dlist, nlid, visible_names_alpha);
        }
    }
}

void bb_process_labelalpha(PV *self, PV *citekey, PV *dlist) {
    PV *secnum = bb_get_current_section(self);
    PV *section = current_section(self);
    PV *be = entry_or_die(section, citekey, "get_field", "Biber.pm:3025");
    PV *bee = bent_get_field(be, K("entrytype"));
    /* No label when skiplab is set */
    if (pv_true(bcfg_getblxoption(secnum, K("skiplab"), bee, citekey))) {
        return;
    }
    if (pv_true(bcfg_getblxoption(NULL, K("labelalpha"), bee, citekey))) {
        PV *labels = bb__genlabel(self, citekey, dlist);
        bdl_set_entryfield(dlist, citekey, K("labelalpha"), pv_at(labels, 0));
        bdl_set_entryfield(dlist, citekey, K("sortlabelalpha"), pv_at(labels, 1));
    }
}

void bb_process_extraalpha(PV *self, PV *citekey, PV *dlist) {
    PV *section = current_section(self);
    PV *be = entry_or_die(section, citekey, "get_field", "Biber.pm:3048");
    PV *bee = bent_get_field(be, K("entrytype"));
    if (pv_true(bcfg_getblxoption(NULL, K("labelalpha"), bee, citekey))) {
        PV *la = bdl_get_entryfield(dlist, citekey, K("labelalpha"));
        if (pv_true(la)) {
            bdl_incr_la_disambiguation(dlist, la);
        }
    }
}

void bb_process_presort(PV *self, PV *citekey) {
    PV *secnum = bb_get_current_section(self);
    PV *section = current_section(self);
    PV *be = entry_or_die(section, citekey, "get_field", "Biber.pm:3075");
    /* presort is treated as an option: it can be set per type and globally too */
    PV *ps = bent_get_field(be, K("presort"));
    if (pv_true(ps)) {
        bcfg_setblxoption(secnum, K("presort"), ps, K("ENTRY"), citekey);
    }
}
