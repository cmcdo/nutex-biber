/* nutex-biber, a C port of Biber 2.21 for NuTeX: Artistic License 2.0 (LICENSE), with the notices in NOTICE.
 * Ported from Biber 2.21's lib/Biber/DataModel.pm. */
/* Biber::DataModel (Biber 2.21, lib/Biber/DataModel.pm), ported over PVs. See biber_dm.h.
 *
 * DataModel.pm has `no autovivification`: its reads of nested hashes create nothing, which pv_get gives. Its pushes and list
 * assignments do create (autovivification is only off for fetches), and so do the vivify helpers here.
 *
 * Perl hash order: the constructor builds hashes (fieldsbyname, fieldsbytype, ..., entrytypesbyname, constants) that are only
 * looked up by key, except through constants(), fieldtypes(), datatypes() and entrytypes(), which return `keys`: Biber's order
 * there is random; here it is the order of the .bcf. Biber uses them only for the schema generators (not ported) and nowhere in
 * a .bbl run. Every list the rest of Biber iterates over (the helpers, get_fields_of_*) is sorted, as in Biber.
 *
 * Not ported: generate_bltxml_schema and generate_bblxml_schema (biblatexml input and bblxml output only) and dump. */
#include "biber_core.h"

#include <stdbool.h>
#include <stddef.h>
#include <string.h>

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

static bool hexists(const PV *hash, const PV *key) {
    return pv_existsn(hash, pv_s(key), pv_len(key));
}

/* $hash->{$key} made a hash when it is not one (autovivification on store). */
static PV *viv_hash(PV *hash, const char *key) {
    PV *next = pv_get(hash, key);
    if (!pv_is_hash(next)) {
        next = pv_hash();
        pv_set(hash, key, next);
    }
    return next;
}

/* $hash->{$key} made an array when it is not one (push $hash->{$key}->@*). */
static PV *viv_array(PV *hash, const char *key) {
    PV *next = pv_get(hash, key);
    if (!pv_is_array(next)) {
        next = pv_array();
        pv_set(hash, key, next);
    }
    return next;
}

/* fc($a) eq fc($b) */
static bool fc_eq(PV *a, PV *b) {
    return pl_eq(pl_fc(a), pl_fc(b));
}

/* Perl's /date$/: "date" at the end, or before a final newline. */
static bool ends_with_date(const PV *s) {
    const char *p = pv_s(s);
    size_t n = pv_len(s);
    if (n > 0 && p[n - 1] == '\n') {
        n--;
    }
    if (n < 4) {
        return false;
    }
    return memcmp(p + n - 4, "date", 4) == 0;
}

/* A sorted copy of an array of strings (Perl's default sort). */
static PV *sorted_copy(const PV *array) {
    PV *copy = pv_array_copy(array);
    pv_sort(copy, pv_cmp_str, NULL);
    return copy;
}

/* grep {$_ ne $s} @$array, in place (`@$array = grep ...`). */
static void remove_str(PV *array, const PV *s) {
    PV *kept = pv_array();
    for (size_t i = 0; i < pv_count(array); i++) {
        PV *item = pv_at(array, i);
        if (!pl_eq(item, (PV *)s)) {
            pv_push(kept, item);
        }
    }
    while (pv_count(array) > 0) {
        pv_pop(array);
    }
    for (size_t i = 0; i < pv_count(kept); i++) {
        pv_push(array, pv_at(kept, i));
    }
}

/* first {$s eq $_} @$array, as a truth value (first returns the element itself, so a false element does not count). */
static bool first_eq(const PV *array, const PV *s) {
    for (size_t i = 0; i < pv_count(array); i++) {
        PV *item = pv_at(array, i);
        /* A reference stringifies as "ARRAY(0x...)", equal to no field name. */
        if (pv_is_array(item) || pv_is_hash(item)) {
            continue;
        }
        if (pl_eq((PV *)s, item)) {
            return pv_true(item);
        }
    }
    return false;
}

/* The datamodel's lists of elements: XML::LibXML::Simple gives an array for the forced names. Anything else (a .bcf element
 * that is absent) is an empty list. */
static size_t list_count(const PV *v) {
    return pv_count(v);
}

void bdm_init_globals(void) {
}

/* ---- Biber::DataModel::new ---- */

/* The user datamodel merge (tool mode and user .conf files; Biber.pm passes one datamodel in a normal run, so this only runs
 * when the lead's caller passes two). */
static void merge_user_datamodel(PV *dm, PV *udm) {
    /* Constants */
    PV *uconstants = pv_get(pv_get(udm, "constants"), "constant");
    for (size_t i = 0; i < list_count(uconstants); i++) {
        PV *uc = pv_at(uconstants, i);
        PV *dconstants = viv_array(viv_hash(dm, "constants"), "constant");
        bool found = false;
        for (size_t j = 0; j < pv_count(dconstants); j++) {
            if (fc_eq(pv_get(pv_at(dconstants, j), "name"), pv_get(uc, "name"))) {
                pv_set_at(dconstants, j, uc);
                found = true;
                break;
            }
        }
        if (!found) {
            pv_push(dconstants, uc);
        }
    }

    /* Constraints */
    PV *uconstraints = pv_get(pv_at(pv_get(udm, "constraints"), 0), "constraint");
    for (size_t i = 0; i < list_count(uconstraints); i++) {
        PV *constraints = pv_get(dm, "constraints");
        if (!pv_is_array(constraints)) {
            constraints = pv_array();
            pv_set(dm, "constraints", constraints);
        }
        PV *first = pv_at(constraints, 0);
        if (!pv_is_hash(first)) {
            first = pv_hash();
            pv_set_at(constraints, 0, first);
        }
        pv_push(viv_array(first, "constraint"), pv_at(uconstraints, i));
    }

    /* Entryfields */
    PV *uentryfields = pv_get(udm, "entryfields");
    for (size_t i = 0; i < list_count(uentryfields); i++) {
        PV *uef = pv_at(uentryfields, i);
        PV *et = pv_get(uef, "entrytype");
        PV *dentryfields = pv_get(dm, "entryfields");
        if (pv_true(et)) {
            size_t found = (size_t)-1;
            for (size_t j = 0; j < pv_count(dentryfields); j++) {
                PV *content = pv_get(pv_at(pv_get(pv_at(dentryfields, j), "entrytype"), 0), "content");
                if (pv_true(content) && fc_eq(content, pv_get(pv_at(et, 0), "content"))) {
                    found = j;
                    break;
                }
            }
            if (found != (size_t)-1) {
                /* Push fields onto existing type */
                PV *target = viv_array(pv_at(dentryfields, found), "field");
                PV *ufields = pv_get(uef, "field");
                for (size_t k = 0; k < pv_count(ufields); k++) {
                    pv_push(target, pv_at(ufields, k));
                }
            }
            else {
                /* Unknown type, create new array member */
                if (!pv_is_array(dentryfields)) {
                    dentryfields = pv_array();
                    pv_set(dm, "entryfields", dentryfields);
                }
                pv_push(dentryfields, uef);
            }
        }
        else {
            /* general fields for all entrytypes */
            for (size_t j = 0; j < pv_count(dentryfields); j++) {
                if (!pv_exists(pv_at(dentryfields, j), "entrytype")) {
                    PV *target = viv_array(pv_at(dentryfields, j), "field");
                    PV *ufields = pv_get(uef, "field");
                    for (size_t k = 0; k < pv_count(ufields); k++) {
                        pv_push(target, pv_at(ufields, k));
                    }
                    break;
                }
            }
        }
    }

    /* Entrytypes */
    PV *uentrytypes = pv_get(pv_get(udm, "entrytypes"), "entrytype");
    for (size_t i = 0; i < list_count(uentrytypes); i++) {
        pv_push(viv_array(viv_hash(dm, "entrytypes"), "entrytype"), pv_at(uentrytypes, i));
    }

    /* Fields */
    PV *ufields = pv_get(pv_get(udm, "fields"), "field");
    for (size_t i = 0; i < list_count(ufields); i++) {
        PV *f = pv_at(ufields, i);
        PV *dfields = viv_array(viv_hash(dm, "fields"), "field");
        bool found = false;
        for (size_t j = 0; j < pv_count(dfields); j++) {
            if (fc_eq(pv_get(pv_at(dfields, j), "content"), pv_get(f, "content"))) {
                pv_set_at(dfields, j, f);
                found = true;
                break;
            }
        }
        if (!found) {
            pv_push(dfields, f);
        }
    }

    /* Multiscriptfields */
    PV *umsfields = pv_get(pv_get(udm, "multiscriptfields"), "field");
    for (size_t i = 0; i < list_count(umsfields); i++) {
        pv_push(viv_array(viv_hash(dm, "multiscriptfields"), "field"), pv_at(umsfields, i));
    }
}

/* The mandatory, conditional and data constraints of constraint section `cd` for entry type `es` (new, DataModel.pm:229). */
static void add_constraints(PV *self, PV *es, PV *cd) {
    PV *constraints = pv_get(cd, "constraint");
    for (size_t i = 0; i < list_count(constraints); i++) {
        PV *c = pv_at(constraints, i);
        PV *type = pv_get(c, "type");
        if (pv_eq(type, "mandatory")) {
            /* field */
            PV *fields = pv_get(c, "field");
            for (size_t j = 0; j < list_count(fields); j++) {
                PV *f = pv_at(fields, j);
                PV *content = pv_get(f, "content");
                PV *current = pv_get(pv_get(hget(pv_get(self, "entrytypesbyname"), es), "constraints"), "mandatory");
                if (!first_eq(current, content)) {
                    PV *etentry = viv_hash(viv_hash(self, "entrytypesbyname"), pv_s(es));
                    pv_push(viv_array(viv_hash(etentry, "constraints"), "mandatory"), content);
                }
            }
            /* xor set of fields: [ XOR, field1, field2, ... , fieldn ] */
            PV *fxors = pv_get(c, "fieldxor");
            for (size_t j = 0; j < list_count(fxors); j++) {
                PV *xorset = pv_array();
                PV *xfields = pv_get(pv_at(fxors, j), "field");
                for (size_t k = 0; k < list_count(xfields); k++) {
                    pv_push(xorset, pv_get(pv_at(xfields, k), "content"));
                }
                pv_unshift(xorset, K("XOR"));
                PV *etentry = viv_hash(viv_hash(self, "entrytypesbyname"), pv_s(es));
                pv_push(viv_array(viv_hash(etentry, "constraints"), "mandatory"), xorset);
            }
            /* or set of fields: [ OR, field1, field2, ... , fieldn ] */
            PV *fors = pv_get(c, "fieldor");
            for (size_t j = 0; j < list_count(fors); j++) {
                PV *orset = pv_array();
                PV *ofields = pv_get(pv_at(fors, j), "field");
                for (size_t k = 0; k < list_count(ofields); k++) {
                    pv_push(orset, pv_get(pv_at(ofields, k), "content"));
                }
                pv_unshift(orset, K("OR"));
                PV *etentry = viv_hash(viv_hash(self, "entrytypesbyname"), pv_s(es));
                pv_push(viv_array(viv_hash(etentry, "constraints"), "mandatory"), orset);
            }
        }
        else if (pv_eq(type, "conditional")) {
            /* [ ANTECEDENT_QUANTIFIER [ ANTECEDENT LIST ] CONSEQUENT_QUANTIFIER [ CONSEQUENT LIST ] ] */
            PV *cond = pv_array();
            PV *antecedent = pv_get(c, "antecedent");
            PV *consequent = pv_get(c, "consequent");
            PV *afields = pv_array();
            PV *alist = pv_get(antecedent, "field");
            for (size_t k = 0; k < list_count(alist); k++) {
                pv_push(afields, pv_get(pv_at(alist, k), "content"));
            }
            PV *cfields = pv_array();
            PV *clist = pv_get(consequent, "field");
            for (size_t k = 0; k < list_count(clist); k++) {
                pv_push(cfields, pv_get(pv_at(clist, k), "content"));
            }
            pv_set_at(cond, 0, pv_get(antecedent, "quant"));
            pv_set_at(cond, 1, afields);
            pv_set_at(cond, 2, pv_get(consequent, "quant"));
            pv_set_at(cond, 3, cfields);
            PV *etentry = viv_hash(viv_hash(self, "entrytypesbyname"), pv_s(es));
            pv_push(viv_array(viv_hash(etentry, "constraints"), "conditional"), cond);
        }
        else if (pv_eq(type, "data")) {
            PV *data = pv_hash();
            PV *dfields = pv_array();
            PV *flist = pv_get(c, "field");
            for (size_t k = 0; k < list_count(flist); k++) {
                pv_push(dfields, pv_get(pv_at(flist, k), "content"));
            }
            pv_set(data, "fields", dfields);
            pv_set(data, "datatype", pv_get(c, "datatype"));
            pv_set(data, "rangemin", pv_get(c, "rangemin"));
            pv_set(data, "rangemax", pv_get(c, "rangemax"));
            pv_set(data, "pattern", pv_get(c, "pattern"));
            PV *etentry = viv_hash(viv_hash(self, "entrytypesbyname"), pv_s(es));
            pv_push(viv_array(viv_hash(etentry, "constraints"), "data"), data);
        }
    }
}

/* Does element `section` (an entryfields or constraints section) apply to entry type `es`: it has no entrytype or names it. */
static bool section_applies(const PV *section, const PV *es) {
    if (!pv_exists(section, "entrytype")) {
        return true;
    }
    PV *types = pv_get(section, "entrytype");
    for (size_t i = 0; i < pv_count(types); i++) {
        if (pl_eq(pv_get(pv_at(types, i), "content"), (PV *)es)) {
            return true;
        }
    }
    return false;
}

/* grep filters for the helpers */
typedef enum {
    HELPER_KEEP_ALL,
    HELPER_NOT_SKIPOUT,
    HELPER_LISTS,
    HELPER_FIELDS
} HelperFilter;

static bool helper_keep(PV *self, PV *f, HelperFilter filter) {
    switch (filter) {
    case HELPER_KEEP_ALL:
        return true;
    case HELPER_NOT_SKIPOUT:
        return !pv_true(bdm_field_is_skipout(self, f));
    case HELPER_LISTS:
        return !pv_true(bdm_field_is_datatype(self, K("name"), f)) && !pv_true(bdm_field_is_skipout(self, f)) &&
               !pv_true(bdm_field_is_datatype(self, K("verbatim"), f)) && !pv_true(bdm_field_is_datatype(self, K("uri"), f));
    case HELPER_FIELDS:
        return !pv_true(bdm_field_is_skipout(self, f)) && !pl_eq(bdm_get_fieldformat(self, f), K("xsv"));
    }
    return true;
}

/* [sort grep {...} @$fields] */
static PV *helper_list(PV *self, PV *fields, HelperFilter filter) {
    PV *kept = pv_array();
    for (size_t i = 0; i < pv_count(fields); i++) {
        PV *f = pv_at(fields, i);
        if (helper_keep(self, f, filter)) {
            pv_push(kept, f);
        }
    }
    pv_sort(kept, pv_cmp_str, NULL);
    return kept;
}

static PV *str_array2(PV *a, PV *b) {
    PV *array = pv_array();
    pv_push(array, a);
    pv_push(array, b);
    return array;
}

PV *bdm_new(PV *dms) {
    PV *self = pv_bless(pv_hash(), "Biber::DataModel");

    /* Merge global and any user data model */
    PV *dm = pv_at(dms, 0);

    /* If requested, throw away default data model and use user-defined */
    if (pv_true(bcfg_getoption(K("no_default_datamodel")))) {
        dm = pv_at(dms, 1);
    }
    else {
        /* we want to add/modify the default datamodel using the user-supplied subset */
        PV *udm = pv_at(dms, 1);
        if (pv_true(udm)) {
            if (!pv_is_hash(dm)) {
                pl_die("DataModel.pm:53", "Can't use an undefined value as a HASH reference (no default datamodel)");
            }
            merge_user_datamodel(dm, udm);
        }
    }
    if (!pv_is_hash(dm)) {
        /* Perl dies dereferencing undef under strict refs further on; a .bcf always has a datamodel. */
        pl_die("DataModel.pm:115", "Can't use an undefined value as a HASH reference (no datamodel in the control file)");
    }

    PV *entrytypes = pv_get(pv_get(dm, "entrytypes"), "entrytype");
    PV *fields = pv_get(pv_get(dm, "fields"), "field");

    /* First, we normalise all entrytypes and fields to case-folded form for internal comparisons but we save a map of
     * case-folded variants to actual names so that we can recover the information later for output */
    for (size_t i = 0; i < list_count(entrytypes); i++) {
        PV *et = pv_at(entrytypes, i);
        PV *content = pv_get(et, "content");
        PV *folded = pl_fc(content);
        pv_set(viv_hash(viv_hash(self, "casemap"), "foldtoorig"), pv_s(folded), content);
        pv_set(et, "content", folded);
    }
    for (size_t i = 0; i < list_count(fields); i++) {
        PV *f = pv_at(fields, i);
        PV *content = pv_get(f, "content");
        PV *folded = pl_fc(content);
        pv_set(viv_hash(viv_hash(self, "casemap"), "foldtoorig"), pv_s(folded), content);
        pv_set(f, "content", folded);
    }

    /* Early check for fatal datamodel errors. Make sure dates are named *date. A lot of code relies on this. */
    for (size_t i = 0; i < list_count(fields); i++) {
        PV *date = pv_at(fields, i);
        if (!pv_eq(pv_get(date, "datatype"), "date")) {
            continue;
        }
        if (!ends_with_date(pv_get(date, "content"))) {
            biber_error(pv_fmt("Fatal datamodel error: date field '%s' must end with string 'date'",
                               pv_s(pv_get(date, "content"))), false);
        }
    }

    /* Multiscript enabled fields. Biber keys this hash by the element itself, a hash ({content => ...}) that stringifies as
     * "HASH(0x...)"; is_multiscript never finds anything in it (see there), so only the keys' existence matters. */
    PV *msfields = pv_get(pv_get(dm, "multiscriptfields"), "field");
    for (size_t i = 0; i < list_count(msfields); i++) {
        PV *f = pv_at(msfields, i);
        PV *key = NULL;
        if (pv_is_hash(f)) {
            key = pv_fmt("HASH(%p)", (void *)f);
        }
        else {
            key = f;
        }
        pv_set(viv_hash(self, "multiscriptfields"), pv_s(key), K("1"));
    }

    /* Pull out legal entrytypes, fields and constraints and make lookup hash for quick tests later */
    for (size_t i = 0; i < list_count(fields); i++) {
        PV *f = pv_at(fields, i);
        PV *content = pv_get(f, "content");
        PV *fieldtype = pv_get(f, "fieldtype");
        PV *datatype = pv_get(f, "datatype");
        PV *format = pv_get(f, "format");

        /* In case of conflicts, we need to remove the previous definitions since later overrides earlier */
        PV *previous = hget(pv_get(self, "fieldsbyname"), content);
        if (pv_true(previous)) {
            const char *pft = pv_s(pv_get(previous, "fieldtype"));
            const char *pdt = pv_s(pv_get(previous, "datatype"));
            const char *pfmt = pv_s(pv_get(previous, "format"));
            /* Biber tests the new field's format but removes from the previous one's list; the list assignment creates that
             * list when it did not exist (it shows in is_fields_of_type). */
            if (pv_true(format)) {
                PV *byformat = pv_vivify(self, "fieldsbytype", pft, pdt, NULL);
                remove_str(viv_array(byformat, pfmt), content);
            }
            remove_str(viv_array(pv_vivify(self, "fieldsbytype", pft, pdt, NULL), "*"), content);
            remove_str(viv_array(viv_hash(self, "fieldsbyfieldtype"), pft), content);
            remove_str(viv_array(viv_hash(self, "fieldsbydatatype"), pdt), content);
            remove_str(viv_array(viv_hash(self, "fieldsbyformat"), pfmt), content);
            pv_delete(pv_get(self, "fieldsbyname"), pv_s(content));
        }

        PV *formatname = format;
        if (!pv_true(format)) {
            formatname = K("default");
        }
        PV *byname = pv_hash();
        pv_set(byname, "fieldtype", fieldtype);
        pv_set(byname, "datatype", datatype);
        pv_set(byname, "format", formatname);
        pv_set(viv_hash(self, "fieldsbyname"), pv_s(content), byname);

        PV *bytype = pv_vivify(self, "fieldsbytype", pv_s(fieldtype), pv_s(datatype), NULL);
        if (pv_true(format)) {
            pv_push(viv_array(bytype, pv_s(format)), content);
        }
        pv_push(viv_array(bytype, "*"), content);
        pv_push(viv_array(viv_hash(self, "fieldsbyfieldtype"), pv_s(fieldtype)), content);
        pv_push(viv_array(viv_hash(self, "fieldsbydatatype"), pv_s(datatype)), content);
        pv_push(viv_array(viv_hash(self, "fieldsbyformat"), pv_s(formatname)), content);

        /* check null_ok (Biber tests the attribute's truth: "false" counts as true) */
        if (pv_true(pv_get(f, "nullok"))) {
            pv_set(byname, "nullok", K("1"));
        }
        /* check skips - fields we don't want to output to .bbl */
        if (pv_true(pv_get(f, "skip_output"))) {
            pv_set(byname, "skipout", K("1"));
        }
    }

    PV *constants = pv_get(pv_get(dm, "constants"), "constant");
    for (size_t i = 0; i < list_count(constants); i++) {
        PV *constant = pv_at(constants, i);
        PV *entry = viv_hash(viv_hash(self, "constants"), pv_s(pv_get(constant, "name")));
        pv_set(entry, "type", pv_get(constant, "type"));
        pv_set(entry, "value", pv_get(constant, "content"));
    }

    PV *entryfields = pv_get(dm, "entryfields");
    PV *constraintsections = pv_get(dm, "constraints");
    for (size_t i = 0; i < list_count(entrytypes); i++) {
        PV *et = pv_at(entrytypes, i);
        PV *es = pv_get(et, "content");

        /* Skip output flag for certain entrytypes */
        if (pv_true(pv_get(et, "skip_output"))) {
            pv_set(viv_hash(viv_hash(self, "entrytypesbyname"), pv_s(es)), "skipout", K("1"));
        }
        /* fields for entrytypes */
        for (size_t j = 0; j < list_count(entryfields); j++) {
            PV *ef = pv_at(entryfields, j);
            /* Found a section describing legal fields for entrytype */
            if (section_applies(ef, es)) {
                PV *eflist = pv_get(ef, "field");
                for (size_t k = 0; k < list_count(eflist); k++) {
                    PV *legal = viv_hash(viv_hash(viv_hash(self, "entrytypesbyname"), pv_s(es)), "legal_fields");
                    pv_set(legal, pv_s(pv_get(pv_at(eflist, k), "content")), K("1"));
                }
            }
        }

        /* constraints */
        for (size_t j = 0; j < list_count(constraintsections); j++) {
            PV *cd = pv_at(constraintsections, j);
            /* Found a section describing constraints for entrytype */
            if (section_applies(cd, es)) {
                add_constraints(self, es, cd);
            }
        }
    }

    /* Calculate and store some convenient lists of DM fields. */
    PV *helpers = pv_hash();
    pv_set(helpers, "namelistsall", helper_list(self, bdm_get_fields_of_type(self, K("list"), K("name"), NULL), HELPER_KEEP_ALL));
    pv_set(helpers, "namelists", helper_list(self, bdm_get_fields_of_type(self, K("list"), K("name"), NULL), HELPER_NOT_SKIPOUT));
    pv_set(helpers, "lists", helper_list(self, bdm_get_fields_of_fieldtype(self, K("list")), HELPER_LISTS));
    PV *fielddatatypes = pv_array();
    pv_push(fielddatatypes, K("entrykey"));
    pv_push(fielddatatypes, K("key"));
    pv_push(fielddatatypes, K("integer"));
    pv_push(fielddatatypes, K("datepart"));
    pv_push(fielddatatypes, K("literal"));
    pv_push(fielddatatypes, K("code"));
    pv_set(helpers, "fields", helper_list(self, bdm_get_fields_of_type(self, K("field"), fielddatatypes, NULL), HELPER_FIELDS));
    pv_set(helpers, "datefields", helper_list(self, bdm_get_fields_of_type(self, K("field"), K("date"), NULL), HELPER_KEEP_ALL));
    pv_set(helpers, "dateparts", helper_list(self, bdm_get_fields_of_type(self, K("field"), K("datepart"), NULL), HELPER_KEEP_ALL));
    pv_set(helpers, "xsv", helper_list(self, bdm_get_fields_of_fieldformat(self, K("xsv")), HELPER_NOT_SKIPOUT));
    pv_set(helpers, "ranges", helper_list(self, bdm_get_fields_of_datatype(self, K("range")), HELPER_NOT_SKIPOUT));
    pv_set(helpers, "uris", helper_list(self, bdm_get_fields_of_type(self, K("field"), K("uri"), NULL), HELPER_NOT_SKIPOUT));
    pv_set(helpers, "urils", helper_list(self, bdm_get_fields_of_type(self, K("list"), K("uri"), NULL), HELPER_NOT_SKIPOUT));
    pv_set(helpers, "verbs", helper_list(self, bdm_get_fields_of_datatype(self, str_array2(K("verbatim"), K("uri"))),
                                         HELPER_NOT_SKIPOUT));
    pv_set(helpers, "vfields", helper_list(self, bdm_get_fields_of_type(self, K("field"), str_array2(K("verbatim"), K("uri")), NULL),
                                           HELPER_NOT_SKIPOUT));
    pv_set(helpers, "vlists", helper_list(self, bdm_get_fields_of_type(self, K("list"), str_array2(K("verbatim"), K("uri")), NULL),
                                          HELPER_NOT_SKIPOUT));
    pv_set(helpers, "integers", helper_list(self, bdm_get_fields_of_datatype(self, str_array2(K("datepart"), K("integer"))),
                                            HELPER_KEEP_ALL));
    pv_set(self, "helpers", helpers);

    /* $self->{sortdataschema} is a closure in Biber: bdm_sortdataschema here. */
    return self;
}

PV *bdm_sortdataschema(PV *self, PV *f) {
    /* first {$f eq $_} ('intciteorder', 'citeorder', 'citecount', integers) */
    if (pv_eq(f, "intciteorder") || pv_eq(f, "citeorder") || pv_eq(f, "citecount")) {
        return K("int");
    }
    if (first_eq(pv_get(pv_get(self, "helpers"), "integers"), f)) {
        return K("int");
    }
    return K("str");
}

PV *bdm_get_outcase(PV *self, PV *string) {
    return hget(pv_get(pv_get(self, "casemap"), "foldtoorig"), string);
}

PV *bdm_constants(PV *self) {
    /* Perl: hash order */
    return pv_keys(pv_get(self, "constants"));
}

PV *bdm_get_constant_type(PV *self, PV *name) {
    return pv_get(hget(pv_get(self, "constants"), name), "type");
}

PV *bdm_get_constant_value(PV *self, PV *name) {
    PV *constant = hget(pv_get(self, "constants"), name);
    PV *type = pv_get(constant, "type");
    if (pv_eq(type, "list")) {
        return pl_split("\\s*,\\s*", "", pv_get(constant, "value"), 0);
    }
    PV *result = pv_array();
    if (pv_eq(type, "string")) {
        pv_push(result, pv_get(constant, "value"));
        return result;
    }
    /* Neither: the sub falls off its end and returns the value of the last test, the false "" (a list of one element). */
    pv_push(result, K(""));
    return result;
}

PV *bdm_is_multiscript(PV *self, PV *field) {
    /* Biber: `my ($self, $field) = shift;` assigns only $self, so $field is undef and the lookup is of the key "". */
    (void)field;
    return perl_bool(pv_true(pv_get(pv_get(self, "multiscriptfields"), "")));
}

PV *bdm_fieldtypes(PV *self) {
    /* Perl: hash order */
    return pv_keys(pv_get(self, "fieldsbyfieldtype"));
}

PV *bdm_datatypes(PV *self) {
    /* Perl: hash order */
    return pv_keys(pv_get(self, "fieldsbydatatype"));
}

PV *bdm_is_field(PV *self, PV *field) {
    PV *ann = pv_get(bconst_CONFIG_META_MARKERS, "annotation");
    PV *nam = pv_get(bconst_CONFIG_META_MARKERS, "namedannotation");
    /* Ignore any annotation marker and optional annotation name: m/^(.+)(?:$ann)(?:$nam.+)?$/ */
    PV *pattern = pv_fmt("^(.+)(?:%s)(?:%s.+)?$", pv_s(ann), pv_s(nam));
    PV *captures = pl_match_captures_pv(field, pattern, "");
    if (captures != NULL) {
        return perl_bool(pv_true(hget(pv_get(self, "fieldsbyname"), pv_at(captures, 1))));
    }
    return perl_bool(pv_true(hget(pv_get(self, "fieldsbyname"), field)));
}

PV *bdm_entrytypes(PV *self) {
    /* Perl: hash order */
    return pv_keys(pv_get(self, "entrytypesbyname"));
}

PV *bdm_is_entrytype(PV *self, PV *type) {
    return perl_bool(pv_true(hget(pv_get(self, "entrytypesbyname"), type)));
}

PV *bdm_is_field_for_entrytype(PV *self, PV *type, PV *field) {
    PV *legal = pv_get(hget(pv_get(self, "entrytypesbyname"), type), "legal_fields");
    return perl_bool(pv_true(hget(legal, field)));
}

PV *bdm_entrytype_is_skipout(PV *self, PV *type) {
    PV *v = pv_get(hget(pv_get(self, "entrytypesbyname"), type), "skipout");
    if (pv_defined(v)) {
        return v;
    }
    return K("0");
}

PV *bdm_get_fields_of_fieldtype(PV *self, PV *fieldtype) {
    PV *f = hget(pv_get(self, "fieldsbyfieldtype"), fieldtype);
    if (pv_true(f)) {
        return sorted_copy(f);
    }
    return pv_array();
}

PV *bdm_get_fields_of_fieldformat(PV *self, PV *format) {
    PV *f = hget(pv_get(self, "fieldsbyformat"), format);
    if (pv_true(f)) {
        return sorted_copy(f);
    }
    return pv_array();
}

static void push_all(PV *to, const PV *from) {
    for (size_t i = 0; i < pv_count(from); i++) {
        pv_push(to, pv_at(from, i));
    }
}

PV *bdm_get_fields_of_datatype(PV *self, PV *datatype) {
    PV *f = pv_array();
    PV *bydatatype = pv_get(self, "fieldsbydatatype");
    /* datatype can be array ref of datatypes - makes some calls cleaner */
    if (pv_is_array(datatype)) {
        for (size_t i = 0; i < pv_count(datatype); i++) {
            PV *fs = hget(bydatatype, pv_at(datatype, i));
            if (pv_true(fs)) {
                push_all(f, fs);
            }
        }
    }
    else {
        PV *fs = hget(bydatatype, datatype);
        if (pv_true(fs)) {
            push_all(f, fs);
        }
    }
    pv_sort(f, pv_cmp_str, NULL);
    return f;
}

PV *bdm_get_fields_of_type(PV *self, PV *fieldtype, PV *datatype, PV *format) {
    PV *f = pv_array();
    if (!pv_defined(format)) {
        format = K("*");
    }
    PV *byfieldtype = hget(pv_get(self, "fieldsbytype"), fieldtype);
    /* datatype can be array ref of datatypes - makes some calls cleaner */
    if (pv_is_array(datatype)) {
        for (size_t i = 0; i < pv_count(datatype); i++) {
            PV *fs = hget(hget(byfieldtype, pv_at(datatype, i)), format);
            if (pv_true(fs)) {
                push_all(f, fs);
            }
        }
    }
    else {
        PV *fs = hget(hget(byfieldtype, datatype), format);
        if (pv_true(fs)) {
            push_all(f, fs);
        }
    }
    pv_sort(f, pv_cmp_str, NULL);
    return f;
}

PV *bdm_is_fields_of_type(PV *self, PV *fieldtype, PV *datatype, PV *format) {
    PV *byfieldtype = hget(pv_get(self, "fieldsbytype"), fieldtype);
    if (pv_true(format)) {
        return perl_bool(hexists(hget(byfieldtype, datatype), format));
    }
    return perl_bool(hexists(byfieldtype, datatype));
}

PV *bdm_get_fieldtype(PV *self, PV *field) {
    return pv_get(hget(pv_get(self, "fieldsbyname"), field), "fieldtype");
}

PV *bdm_get_datatype(PV *self, PV *field) {
    return pv_get(hget(pv_get(self, "fieldsbyname"), field), "datatype");
}

PV *bdm_get_fieldformat(PV *self, PV *field) {
    return pv_get(hget(pv_get(self, "fieldsbyname"), field), "format");
}

PV *bdm_get_dm_for_field(PV *self, PV *field) {
    PV *byname = hget(pv_get(self, "fieldsbyname"), field);
    PV *result = pv_hash();
    pv_set(result, "fieldtype", pv_get(byname, "fieldtype"));
    pv_set(result, "datatype", pv_get(byname, "datatype"));
    pv_set(result, "format", pv_get(byname, "format"));
    return result;
}

PV *bdm_field_is_fieldtype(PV *self, PV *fieldtype, PV *field) {
    return perl_bool(pl_eq(bdm_get_fieldtype(self, field), fieldtype));
}

PV *bdm_field_is_datatype(PV *self, PV *datatype, PV *field) {
    return perl_bool(pl_eq(bdm_get_datatype(self, field), datatype));
}

PV *bdm_field_is_type(PV *self, PV *fieldtype, PV *datatype, PV *field) {
    PV *byname = hget(pv_get(self, "fieldsbyname"), field);
    if (pv_true(byname) && pl_eq(pv_get(byname, "fieldtype"), fieldtype) && pl_eq(pv_get(byname, "datatype"), datatype)) {
        return K("1");
    }
    return K("0");
}

PV *bdm_field_is_nullok(PV *self, PV *field) {
    PV *v = pv_get(hget(pv_get(self, "fieldsbyname"), field), "nullok");
    if (pv_defined(v)) {
        return v;
    }
    return K("0");
}

PV *bdm_field_is_skipout(PV *self, PV *field) {
    PV *v = pv_get(hget(pv_get(self, "fieldsbyname"), field), "skipout");
    if (pv_defined(v)) {
        return v;
    }
    return K("0");
}

/* ---- the checks ---- */

typedef struct {
    PV *et;
    PV *key;
    PV *ds;
} CheckContext;

static CheckContext check_context(PV *be) {
    CheckContext c;
    PV *secnum = bb_get_current_section(bb_MASTER);
    PV *section = bsecs_get_section(bb_sections(bb_MASTER), secnum);
    c.et = bent_get_field(be, K("entrytype"));
    c.key = bent_get_field(be, K("citekey"));
    c.ds = bsec_get_keytods(section, c.key);
    return c;
}

/* "Datamodel: $et entry '$key' ($ds): " */
static PV *warning_prefix(const CheckContext *c) {
    return pv_fmt("Datamodel: %s entry '%s' (%s): ", pv_s(c->et), pv_s(c->key), pv_s(c->ds));
}

static PV *join_list(const PV *array, size_t from) {
    PV *part = pv_array();
    for (size_t i = from; i < pv_count(array); i++) {
        pv_push(part, pv_at(array, i));
    }
    return pl_join(", ", part);
}

PV *bdm_check_mandatory_constraints(PV *self, PV *be) {
    CheckContext c = check_context(be);
    PV *warnings = pv_array();
    PV *prefix = warning_prefix(&c);
    /* ["title", ["OR", "url", "doi", "eprint"]] */
    PV *mandatory = pv_get(pv_get(hget(pv_get(self, "entrytypesbyname"), c.et), "constraints"), "mandatory");
    for (size_t i = 0; i < pv_count(mandatory); i++) {
        PV *cn = pv_at(mandatory, i);
        if (pv_is_array(cn)) {
            PV *fs = join_list(cn, 1);  /* Lose the first element which is the 'XOR' or 'OR' */
            if (pv_eq(pv_at(cn, 0), "XOR")) {
                /* Exactly one of a set is mandatory */
                bool flag = false;
                bool xorflag = false;
                for (size_t j = 1; j < pv_count(cn); j++) {
                    PV *of = pv_at(cn, j);
                    /* ignore date field if it has been split into parts */
                    if (pv_true(bent_field_exists(be, of)) &&
                        !(pv_eq(of, "date") && pv_true(bent_get_field(be, K("datesplit"))))) {
                        if (xorflag) {
                            pv_push(warnings, pv_fmt("%sMandatory fields - only one of '%s' must be defined - ignoring field '%s'",
                                                     pv_s(prefix), pv_s(fs), pv_s(of)));
                            bent_del_field(be, of);
                        }
                        flag = true;
                        xorflag = true;
                    }
                }
                if (!flag) {
                    pv_push(warnings, pv_fmt("%sMissing mandatory field - one of '%s' must be defined", pv_s(prefix), pv_s(fs)));
                }
            }
            else if (pv_eq(pv_at(cn, 0), "OR")) {
                /* One or more of a set is mandatory */
                bool flag = false;
                for (size_t j = 1; j < pv_count(cn); j++) {
                    if (pv_true(bent_field_exists(be, pv_at(cn, j)))) {
                        flag = true;
                        break;
                    }
                }
                if (!flag) {
                    pv_push(warnings, pv_fmt("%sMissing mandatory field - one of '%s' must be defined", pv_s(prefix), pv_s(fs)));
                }
            }
        }
        else {
            /* Simple mandatory field */
            if (!pv_true(bent_field_exists(be, cn))) {
                pv_push(warnings, pv_fmt("%sMissing mandatory field '%s'", pv_s(prefix), pv_s(cn)));
            }
        }
    }
    return warnings;
}

static PV *existing_fields(PV *be, const PV *fields) {
    PV *actual = pv_array();
    for (size_t i = 0; i < pv_count(fields); i++) {
        PV *f = pv_at(fields, i);
        if (pv_true(bent_field_exists(be, f))) {
            pv_push(actual, f);
        }
    }
    return actual;
}

PV *bdm_check_conditional_constraints(PV *self, PV *be) {
    CheckContext c = check_context(be);
    PV *warnings = pv_array();
    PV *prefix = warning_prefix(&c);
    PV *conditional = pv_get(pv_get(hget(pv_get(self, "entrytypesbyname"), c.et), "constraints"), "conditional");
    for (size_t i = 0; i < pv_count(conditional); i++) {
        PV *cn = pv_at(conditional, i);
        PV *aq = pv_at(cn, 0);   /* Antecedent quantifier */
        PV *afs = pv_at(cn, 1);  /* Antecedent fields */
        PV *cq = pv_at(cn, 2);   /* Consequent quantifier */
        PV *cfs = pv_at(cn, 3);  /* Consequent fields */
        PV *actual_afs = existing_fields(be, afs);  /* antecedent fields in entry */
        /* check antecedent */
        if (pv_eq(aq, "all")) {
            if (pv_count(afs) != pv_count(actual_afs)) {
                continue;  /* ALL -> ? not satisfied */
            }
        }
        else if (pv_eq(aq, "none")) {
            if (pv_count(actual_afs) > 0) {
                continue;  /* NONE -> ? not satisfied */
            }
        }
        else if (pv_eq(aq, "one")) {
            if (pv_count(actual_afs) == 0) {
                continue;  /* ONE -> ? not satisfied */
            }
        }

        /* check consequent */
        PV *actual_cfs = existing_fields(be, cfs);
        if (pv_eq(cq, "all")) {
            if (pv_count(cfs) != pv_count(actual_cfs)) {
                pv_push(warnings, pv_fmt("%sConstraint violation - %s of fields (%s) must exist when %s of fields (%s) exist",
                                         pv_s(prefix), pv_s(cq), pv_s(pl_join(", ", cfs)), pv_s(aq), pv_s(pl_join(", ", afs))));
            }
        }
        else if (pv_eq(cq, "none")) {
            if (pv_count(actual_cfs) > 0) {
                pv_push(warnings,
                        pv_fmt("%sConstraint violation - %s of fields (%s) must exist when %s of fields (%s) exist. Ignoring them.",
                               pv_s(prefix), pv_s(cq), pv_s(pl_join(", ", actual_cfs)), pv_s(aq), pv_s(pl_join(", ", afs))));
                /* delete the offending fields */
                for (size_t j = 0; j < pv_count(actual_cfs); j++) {
                    bent_del_field(be, pv_at(actual_cfs, j));
                }
            }
        }
        else if (pv_eq(cq, "one")) {
            if (pv_count(actual_cfs) == 0) {
                pv_push(warnings, pv_fmt("%sConstraint violation - %s of fields (%s) must exist when %s of fields (%s) exist",
                                         pv_s(prefix), pv_s(cq), pv_s(pl_join(", ", cfs)), pv_s(aq), pv_s(pl_join(", ", afs))));
            }
        }
    }
    return warnings;
}

/* The ISBN, ISSN and ISMN checks: each value of the field (a list field's items) against $DM_DATATYPES{...}. */
static void check_codes(PV *self, PV *be, PV *cn, PV *prefix, PV *warnings, PV *(*check)(PV *v, PV *f),
                        const char *what) {
    PV *fields = pv_get(cn, "fields");
    for (size_t j = 0; j < pv_count(fields); j++) {
        PV *f = pv_at(fields, j);
        PV *fv = bent_get_field(be, f);
        if (!pv_true(fv)) {
            continue;
        }
        /* Treat as a list field just in case someone has made it so in a custom datamodel */
        PV *values = fv;
        if (!pv_eq(bdm_get_fieldtype(self, f), "list")) {
            values = pv_array();
            pv_push(values, fv);
        }
        for (size_t k = 0; k < pv_count(values); k++) {
            /* Biber passes ($_, $f) to the ISBN check and ($_) to the ISSN and ISMN checks, which read $_: the value. */
            if (!pv_true(check(pv_at(values, k), f))) {
                pv_push(warnings, pv_fmt("%sInvalid %s in value of field '%s'", pv_s(prefix), what, pv_s(f)));
            }
        }
    }
}

PV *bdm_check_data_constraints(PV *self, PV *be) {
    CheckContext c = check_context(be);
    PV *warnings = pv_array();
    PV *prefix = warning_prefix(&c);
    PV *data = pv_get(pv_get(hget(pv_get(self, "entrytypesbyname"), c.et), "constraints"), "data");
    for (size_t i = 0; i < pv_count(data); i++) {
        PV *cn = pv_at(data, i);
        /* This is the datatype of the constraint, not the field! */
        PV *datatype = pv_get(cn, "datatype");
        if (pv_eq(datatype, "isbn")) {
            check_codes(self, be, cn, prefix, warnings, bconst_dm_datatype_isbn, "ISBN");
        }
        else if (pv_eq(datatype, "issn")) {
            check_codes(self, be, cn, prefix, warnings, bconst_dm_datatype_issn, "ISSN");
        }
        else if (pv_eq(datatype, "ismn")) {
            check_codes(self, be, cn, prefix, warnings, bconst_dm_datatype_ismn, "ISMN");
        }
        else if (pv_eq(datatype, "integer") || pv_eq(datatype, "datepart")) {
            PV *fields = pv_get(cn, "fields");
            for (size_t j = 0; j < pv_count(fields); j++) {
                PV *f = pv_at(fields, j);
                PV *fv = bent_get_field(be, f);
                if (!pv_true(fv)) {
                    continue;
                }
                PV *fmin = pv_get(cn, "rangemin");
                if (pv_true(fmin)) {
                    if (!(pv_num(fv) >= pv_num(fmin))) {
                        pv_push(warnings, pv_fmt("%sInvalid value of field '%s' must be '>=%s' - ignoring field", pv_s(prefix),
                                                 pv_s(f), pv_s(fmin)));
                        bent_del_field(be, f);
                        continue;
                    }
                }
                PV *fmax = pv_get(cn, "rangemax");
                if (pv_true(fmax)) {
                    if (!(pv_num(fv) <= pv_num(fmax))) {
                        pv_push(warnings, pv_fmt("%sInvalid value of field '%s' must be '<=%s' - ignoring field", pv_s(prefix),
                                                 pv_s(f), pv_s(fmax)));
                        bent_del_field(be, f);
                        continue;
                    }
                }
            }
        }
        else if (pv_eq(datatype, "pattern")) {
            PV *patt = pv_get(cn, "pattern");
            if (!pv_true(patt)) {
                pv_push(warnings, K("Datamodel: Pattern constraint has no pattern!"));
            }
            PV *fields = pv_get(cn, "fields");
            for (size_t j = 0; j < pv_count(fields); j++) {
                PV *f = pv_at(fields, j);
                PV *fv = bent_get_field(be, f);
                if (!pv_true(fv)) {
                    continue;
                }
                /* imatch in boolean context: a match */
                if (pv_count(butil_imatch(fv, patt, NULL, NULL)) == 0) {
                    pv_push(warnings, pv_fmt("%sInvalid value (pattern match fails) for field '%s'", pv_s(prefix), pv_s(f)));
                }
            }
        }
    }
    return warnings;
}

PV *bdm_check_datatypes(PV *self, PV *be) {
    CheckContext c = check_context(be);
    PV *warnings = pv_array();
    PV *prefix = warning_prefix(&c);
    PV *fields = bent_fields(be);
    for (size_t i = 0; i < pv_count(fields); i++) {
        PV *f = pv_at(fields, i);
        PV *fv = bent_get_field(be, f);
        PV *fdt = bdm_get_datatype(self, f);
        PV *fft = bdm_get_fieldtype(self, f);
        PV *ffmt = bdm_get_fieldformat(self, f);
        /* skip special fields which are not in the datamodel such as: citekey, entrykey, rawdata, datatype */
        if (!pv_defined(fdt)) {
            continue;
        }
        PV *dt = K("default");
        if (pv_exists(bconst_DM_DATATYPES, pv_s(fdt))) {
            dt = fdt;
        }
        if ((pv_eq(fft, "list") && !pv_eq(fdt, "name")) || pv_eq(ffmt, "xsv")) {
            dt = K("list");
        }

        /* Fields which are allowed to be null and are indeed null are fine. These can mess up further tests so weed them out
         * now. ($fv eq '' with a list or name object compares its "ARRAY(..)" form, never empty.) */
        if (pv_true(bdm_field_is_nullok(self, f)) && pv_is_str(fv) && pv_len(fv) == 0) {
            continue;
        }
        if (pv_true(bdm_field_is_nullok(self, f)) && !pv_defined(fv)) {
            continue;
        }

        if (!pv_true(bconst_dm_datatype_call(dt, fv, f))) {
            pv_push(warnings, pv_fmt("%sInvalid value of field '%s' must be datatype '%s' - ignoring field", pv_s(prefix),
                                     pv_s(f), pv_s(fdt)));
            bent_del_field(be, f);
        }
    }
    return warnings;
}
