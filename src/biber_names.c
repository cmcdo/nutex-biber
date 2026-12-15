/* nutex-biber, a C port of Biber 2.21 for NuTeX: Artistic License 2.0 (LICENSE), with the notices in NOTICE.
 * Ported from Biber 2.21's lib/Biber/Entry/Names.pm and lib/Biber/Entry/Name.pm. */
/* Biber::Entry::Names (Biber 2.21, lib/Biber/Entry/Names.pm) and Biber::Entry::Name (lib/Biber/Entry/Name.pm), ported over
 * PVs. See biber_names.h.
 *
 * Both modules have `no autovivification`: reads of nested hashes create nothing (pv_get).
 *
 * Perl hash order:
 * - Name->new copies the per-name options in the order of `keys $CONFIG_SCOPEOPT_BIBLATEX{NAME}`; only the copy's key order
 *   depends on it, which nothing observes.
 * - Name->new makes rawstring by joining the nameparts in hash order. Biber only compares rawstring with the others string
 *   ("others"), which a name with more than one part never equals in any order, so the datamodel's order here is as good.
 * - name_to_bbl writes the per-name options (the NAME scope options with backendout that the name sets) in hash order: when a
 *   name sets two or more of them, Biber's own order is random from run to run. Here it is the order of the .bcf's option
 *   scope (the order of the keys of bconst_CONFIG_SCOPEOPT_BIBLATEX{NAME}).
 *
 * Not ported: name_to_biblatexml, name_part_to_bltxml, name_to_bibjson, name_part_to_bibjson, name_to_bblxml (the biblatexml,
 * bibjson and bblxml outputs), dump. */
#include "biber_core.h"

#include <stdbool.h>
#include <stddef.h>
#include <string.h>

/* ---- ids ---- */

static unsigned long long id_counter = 0;

void bnames_init_globals(void) {
    id_counter = 0;
}

/* Data::Uniqid::suniqid: a new id, unique in the run, in base 62 as Data::Uniqid writes its ids. */
static PV *suniqid(void) {
    static const char digits[] = "0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ";
    char buffer[32];
    size_t n = 0;
    id_counter++;
    unsigned long long v = id_counter;
    while (v > 0 && n < sizeof buffer) {
        buffer[n] = digits[v % 62];
        n++;
        v /= 62;
    }
    char out[34];
    out[0] = 'n';
    for (size_t i = 0; i < n; i++) {
        out[1 + i] = buffer[n - 1 - i];
    }
    return pv_strn(out, n + 1);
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

static PV *or_empty(PV *v) {
    if (pv_true(v)) {
        return v;
    }
    return K("");
}

static PV *valued(PV *v) {
    if (v == NULL) {
        return pv_undef();
    }
    return v;
}

/* An index into an array with Perl's negative indices: -1 when it is out of range. */
static long long perl_index(const PV *array, long long i) {
    long long count = (long long)pv_count(array);
    if (i < 0) {
        i += count;
    }
    if (i < 0 || i >= count) {
        return -1;
    }
    return i;
}

static PV *perl_at(const PV *array, long long i) {
    long long at = perl_index(array, i);
    if (at < 0) {
        return pv_undef();
    }
    return pv_at(array, (size_t)at);
}

static PV *namelist(PV *self) {
    PV *list = pv_get(self, "namelist");
    if (!pv_is_array(list)) {
        /* push/splice on $self->{namelist} would create it */
        list = pv_array();
        pv_set(self, "namelist", list);
    }
    return list;
}

/* ---- Biber::Entry::Names ---- */

PV *bnames_new(PV *params) {
    PV *self = pv_hash();
    pv_set(self, "namelist", pv_array());
    pv_set(self, "id", suniqid());
    for (size_t i = 0; i < pv_keys_count(params); i++) {
        pv_set(self, pv_key_at(params, i), pv_value_at(params, i));
    }
    return pv_bless(self, "Biber::Entry::Names");
}

PV *bnames_get_id(PV *self) {
    return pv_get(self, "id");
}

void bnames_set_id(PV *self, PV *value) {
    pv_set(self, "id", valued(value));
}

PV *bnames_get_type(PV *self) {
    return pv_get(self, "type");
}

void bnames_set_type(PV *self, PV *value) {
    pv_set(self, "type", valued(value));
}

PV *bnames_get_option(PV *self, PV *option) {
    return hget(self, option);
}

void bnames_set_option(PV *self, PV *option, PV *value) {
    hset(self, option, valued(value));
}

PV *bnames_notnull(PV *self) {
    return perl_bool(pv_count(pv_get(self, "namelist")) > 0);
}

PV *bnames_names(PV *self) {
    return pv_get(self, "namelist");
}

void bnames_add_name(PV *self, PV *name_obj) {
    PV *list = namelist(self);
    pv_push(list, name_obj);
    bename_set_index(name_obj, pv_int((long long)pv_count(list)));
}

void bnames_replace_name(PV *self, PV *name_obj, PV *position) {
    PV *list = namelist(self);
    long long i = pv_iv(position) - 1;
    /* Biber sets the index 0-based here (add_name sets it 1-based) */
    bename_set_index(name_obj, pv_int(i));
    if (i < 0) {
        long long at = perl_index(list, i);
        if (at < 0) {
            pl_die("Names.pm:84", "Modification of non-creatable array value attempted, subscript %lld", i);
        }
        i = at;
    }
    pv_set_at(list, (size_t)i, name_obj);
}

void bnames_splice(PV *self, PV *names, PV *position) {
    PV *list = namelist(self);
    long long offset = pv_iv(position) - 1;
    long long count = (long long)pv_count(list);
    if (offset < 0) {
        offset += count;
        if (offset < 0) {
            pl_die("Names.pm:97", "Modification of non-creatable array value attempted, subscript %lld", pv_iv(position) - 1);
        }
    }
    if (offset > count) {
        offset = count;  /* splice() offset past end of array */
    }
    size_t length = 1;
    if ((size_t)offset + length > (size_t)count) {
        length = (size_t)count - (size_t)offset;
    }
    PV *tail = pv_array();
    for (size_t i = (size_t)offset + length; i < (size_t)count; i++) {
        pv_push(tail, pv_at(list, i));
    }
    while (pv_count(list) > (size_t)offset) {
        pv_pop(list);
    }
    PV *items = pv_get(names, "namelist");
    for (size_t i = 0; i < pv_count(items); i++) {
        pv_push(list, pv_at(items, i));
    }
    for (size_t i = 0; i < pv_count(tail); i++) {
        pv_push(list, pv_at(tail, i));
    }
    /* now re-index all names in list: Biber's loop runs to $i < $#namelist, missing the last name, and indexes 0-based */
    size_t total = pv_count(list);
    for (size_t i = 0; i + 1 < total; i++) {
        bename_set_index(pv_at(list, i), pv_int((long long)i));
    }
}

void bnames_set_morenames(PV *self) {
    pv_set(self, "morenames", K("1"));
}

PV *bnames_get_morenames(PV *self) {
    return perl_bool(pv_true(pv_get(self, "morenames")));
}

PV *bnames_count(PV *self) {
    return pv_int((long long)pv_count(pv_get(self, "namelist")));
}

PV *bnames_is_nth_name(PV *self, PV *n) {
    /* name n is 1-based, don't go into negative indices */
    long long i = 0;
    if (pv_num(n) != 0) {
        i = pv_iv(n) - 1;
    }
    return perl_at(pv_get(self, "namelist"), i);
}

PV *bnames_nth_name(PV *self, PV *n) {
    PV *list = pv_get(self, "namelist");
    long long size = (long long)pv_count(list);
    long long i = 0;
    if (pv_num(n) > (double)size) {
        i = size - 1;
    }
    else {
        i = pv_iv(n) - 1;
    }
    return perl_at(list, i);
}

PV *bnames_first_n_names(PV *self, PV *n) {
    PV *list = pv_get(self, "namelist");
    long long size = (long long)pv_count(list);
    /* [ @namelist[0 .. ($n > $size ? $size-1 : $n-1)] ]: the range's ends are integers (truncated) */
    long long last = 0;
    if (pv_num(n) > (double)size) {
        last = size - 1;
    }
    else {
        last = (long long)(pv_num(n) - 1);
    }
    PV *result = pv_array();
    for (long long i = 0; i <= last; i++) {
        pv_push(result, perl_at(list, i));
    }
    return result;
}

void bnames_del_last_name(PV *self) {
    PV *list = pv_get(self, "namelist");
    if (pv_count(list) > 0) {
        pv_pop(list);
    }
}

PV *bnames_last_name(PV *self) {
    return perl_at(pv_get(self, "namelist"), -1);
}

PV *bnames_get_xdata(PV *self) {
    return or_empty(pv_get(self, "xdata"));
}

/* ---- Biber::Entry::Name ---- */

PV *bename_new(PV *params) {
    PV *dm = bcfg_get_dm();
    if (pv_keys_count(params) == 0) {
        PV *name = pv_hash();
        pv_set(name, "id", suniqid());
        return pv_bless(name, "Biber::Entry::Name");
    }
    PV *name = pv_hash();
    /* Name is an XDATA reference */
    PV *xdata = pv_get(params, "xdata");
    if (pv_true(xdata)) {
        pv_set(name, "xdata", xdata);
        pv_set(name, "id", suniqid());
        return pv_bless(name, "Biber::Entry::Name");
    }
    /* keys $CONFIG_SCOPEOPT_BIBLATEX{NAME}->%* (Perl: hash order), 'gender', 'useprefix', 'strip' */
    PV *attrs = pv_keys(pv_get(bconst_CONFIG_SCOPEOPT_BIBLATEX, "NAME"));
    pv_push(attrs, K("gender"));
    pv_push(attrs, K("useprefix"));
    pv_push(attrs, K("strip"));
    for (size_t i = 0; i < pv_count(attrs); i++) {
        PV *attr = pv_at(attrs, i);
        if (hexists(params, attr)) {
            hset(name, attr, hget(params, attr));
        }
    }
    PV *nps = bdm_get_constant_value(dm, K("nameparts"));
    for (size_t i = 0; i < pv_count(nps); i++) {
        PV *np = pv_at(nps, i);
        if (hexists(params, np)) {
            PV *nameparts = pv_get(name, "nameparts");
            if (!pv_is_hash(nameparts)) {
                nameparts = pv_hash();
                pv_set(name, "nameparts", nameparts);
            }
            hset(nameparts, np, hget(params, np));
        }
    }
    /* Add any user-defined hashid */
    PV *hid = pv_get(params, "hashid");
    if (pv_true(hid)) {
        pv_set(name, "hashid", hid);
    }
    /* join('', map {$name->{nameparts}{$_}{string} // ''} keys $name->{nameparts}->%*): see the head of the file */
    PV *parts = pv_array();
    PV *nameparts = pv_get(name, "nameparts");
    for (size_t i = 0; i < pv_keys_count(nameparts); i++) {
        PV *s = pv_get(pv_value_at(nameparts, i), "string");
        if (pv_defined(s)) {
            pv_push(parts, s);
        }
        else {
            pv_push(parts, K(""));
        }
    }
    pv_set(name, "rawstring", pl_join("", parts));
    pv_set(name, "id", suniqid());
    return pv_bless(name, "Biber::Entry::Name");
}

PV *bename_get_gender(PV *self) {
    return pv_get(self, "gender");
}

void bename_set_gender(PV *self, PV *value) {
    pv_set(self, "gender", valued(value));
}

PV *bename_get_hash(PV *self) {
    return pv_get(self, "hash");
}

void bename_set_hash(PV *self, PV *value) {
    pv_set(self, "hash", valued(value));
}

PV *bename_get_index(PV *self) {
    return pv_get(self, "index");
}

void bename_set_index(PV *self, PV *value) {
    pv_set(self, "index", valued(value));
}

PV *bename_get_id(PV *self) {
    return pv_get(self, "id");
}

void bename_set_id(PV *self, PV *value) {
    pv_set(self, "id", valued(value));
}

PV *bename_get_rawstring(PV *self) {
    return pv_get(self, "rawstring");
}

void bename_set_rawstring(PV *self, PV *value) {
    pv_set(self, "rawstring", valued(value));
}

PV *bename_get_option(PV *self, PV *option) {
    return hget(self, option);
}

void bename_set_option(PV *self, PV *option, PV *value) {
    hset(self, option, valued(value));
}

PV *bename_notnull(PV *self) {
    return perl_bool(pv_keys_count(self) > 0);
}

PV *bename_was_stripped(PV *self, PV *part) {
    if (pv_exists(self, "strip")) {
        return hget(pv_get(self, "strip"), part);
    }
    return pv_undef();
}

PV *bename_get_xdata(PV *self) {
    return or_empty(pv_get(self, "xdata"));
}

PV *bename_get_nameparts(PV *self) {
    /* keys: Perl hash order */
    return pv_keys(pv_get(self, "nameparts"));
}

/* fc($s) for the template comparisons */
static bool fc_eq(PV *a, PV *b) {
    return pl_eq(pl_fc(a), pl_fc(b));
}

PV *bename_get_hash_namepart(PV *self, PV *namepart, PV *nhtemplate) {
    for (size_t i = 0; i < pv_count(nhtemplate); i++) {
        PV *np = pv_at(nhtemplate, i);
        if (!fc_eq(pv_get(np, "namepart"), namepart)) {
            continue;
        }
        PV *scope = pl_fc(pv_get(np, "hashscope"));
        PV *part = hget(pv_get(self, "nameparts"), namepart);
        if (pv_eq(scope, "init")) {
            PV *initial = pv_get(part, "initial");
            if (pv_true(initial)) {
                return pl_join("", initial);
            }
            return K("");
        }
        if (pv_eq(scope, "full")) {
            return or_empty(pv_get(part, "string"));
        }
    }
    return K("");
}

PV *bename_get_hashid(PV *self, PV *namepart) {
    (void)namepart;
    return pv_get(self, "hashid");
}

PV *bename_get_namepart(PV *self, PV *namepart) {
    /* prevent warnings when concatenating arbitrary nameparts */
    return or_empty(pv_get(hget(pv_get(self, "nameparts"), namepart), "string"));
}

static PV *namepart_slot(PV *self, PV *namepart) {
    PV *nameparts = pv_get(self, "nameparts");
    if (!pv_is_hash(nameparts)) {
        nameparts = pv_hash();
        pv_set(self, "nameparts", nameparts);
    }
    PV *slot = hget(nameparts, namepart);
    if (!pv_is_hash(slot)) {
        slot = pv_hash();
        hset(nameparts, namepart, slot);
    }
    return slot;
}

void bename_set_namepart(PV *self, PV *namepart, PV *val) {
    pv_set(namepart_slot(self, namepart), "string", valued(val));
}

PV *bename_get_namepart_initial(PV *self, PV *namepart) {
    return or_empty(pv_get(hget(pv_get(self, "nameparts"), namepart), "initial"));
}

void bename_set_namepart_initial(PV *self, PV *namepart, PV *val) {
    pv_set(namepart_slot(self, namepart), "initial", valued(val));
}

/* The per-name options with backendout that the name sets, "option=value" (Name.pm:466). */
static void per_name_options(PV *self, PV *pno) {
    PV *options = pv_keys(pv_get(bconst_CONFIG_SCOPEOPT_BIBLATEX, "NAME"));  /* Perl: hash order, see the head */
    PV *outputs = pv_get(bconst_CONFIG_BIBLATEX_OPTIONS, "NAME");
    for (size_t i = 0; i < pv_count(options); i++) {
        PV *no = pv_at(options, i);
        PV *nov = bename_get_option(self, no);
        if (!pv_defined(nov)) {
            continue;
        }
        if (pv_true(pv_get(hget(outputs, no), "OUTPUT"))) {
            pv_push(pno, pv_fmt("%s=%s", pv_s(no), pv_s(butil_map_boolean(no, nov, K("tostring")))));
        }
    }
}

PV *bename_name_to_bbl(PV *self, PV *un) {
    PV *dm = bcfg_get_dm();
    PV *pno = pv_array();          /* per-name options */
    PV *namestrings = pv_array();
    PV *nid = pv_get(self, "id");
    PV *nps = bdm_get_constant_value(dm, K("nameparts"));
    bool uniquename = !pv_eq(un, "false");
    for (size_t i = 0; i < pv_count(nps); i++) {
        PV *np = pv_at(nps, i);
        PV *npc = bename_get_namepart(self, np);
        PV *npci = K("");
        if (pv_true(npc)) {
            if (pv_true(bename_was_stripped(self, np))) {
                npc = butil_add_outer(npc);
            }
            else {
                /* Don't insert name seps in protected names */
                npc = butil_join_name(npc);
            }
            PV *initials = bename_get_namepart_initial(self, np);
            if (!pv_is_array(initials)) {
                /* @{''} under strict refs */
                pl_die("Name.pm:448", "Can't use string (\"%s\") as an ARRAY ref while \"strict refs\" in use",
                       pv_s(initials));
            }
            npci = pv_fmt("%s\\bibinitperiod", pv_s(pl_join("\\bibinitperiod\\bibinitdelim ", initials)));
            npci = pl_subst(npci, "\\p{Pd}", "\\\\bibinithyphendelim ", "gxms", NULL);
        }
        /* Some of the subs above can result in these being undef so make sure there is an empty string instead */
        if (!pv_defined(npc)) {
            npc = K("");
        }
        if (!pv_defined(npci)) {
            npci = K("");
        }
        if (pv_true(npc)) {
            pv_push(namestrings, pv_fmt("           %s={%s}", pv_s(np), pv_s(npc)));
            pv_push(namestrings, pv_fmt("           %si={%s}", pv_s(np), pv_s(npci)));
            /* Only if uniquename is true */
            if (uniquename) {
                pv_push(namestrings, pv_fmt("           <BDS>UNP-%s-%s</BDS>", pv_s(np), pv_s(nid)));
            }
        }
    }
    /* Generate uniquename if uniquename is requested */
    if (uniquename) {
        pv_push(pno, pv_fmt("<BDS>UNS-%s</BDS>", pv_s(nid)));
        pv_push(pno, pv_fmt("<BDS>UNP-%s</BDS>", pv_s(nid)));
    }
    /* Add per-name options */
    per_name_options(self, pno);
    /* Add the name hash to the options */
    pv_push(pno, pv_fmt("<BDS>%s-PERNAMEHASH</BDS>", pv_s(nid)));

    BStr out = {0};
    bstr_adds(&out, "        {{");
    bstr_adds(&out, pv_s(pl_join(",", pno)));
    bstr_adds(&out, "}{%\n");
    PV *joined = pl_join(",\n", namestrings);
    bstr_add(&out, pv_s(joined), pv_len(joined));
    bstr_adds(&out, "}}%\n");
    PV *result = pv_strn(bstr_cstr(&out), out.length);
    bstr_free(&out);
    return result;
}

PV *bename_name_to_bibtex(PV *self) {
    PV *xdata = bename_get_xdata(self);
    if (pv_true(xdata)) {
        return xdata;
    }
    static const char *const order[] = {"prefix", "family", "suffix", "given"};
    PV *parts[4];
    for (size_t i = 0; i < 4; i++) {
        PV *np = pv_str(order[i]);
        PV *part = bename_get_namepart(self, np);
        if (pv_true(part)) {
            part = pl_subst(part, "~", " ", "g", NULL);
            if (pv_true(bename_was_stripped(self, np))) {
                part = butil_add_outer(part);
            }
        }
        parts[i] = part;
    }
    BStr out = {0};
    if (pv_true(parts[0])) {
        bstr_adds(&out, pv_s(parts[0]));
        bstr_adds(&out, " ");
    }
    if (pv_true(parts[1])) {
        bstr_adds(&out, pv_s(parts[1]));
    }
    if (pv_true(parts[2])) {
        bstr_adds(&out, ", ");
        bstr_adds(&out, pv_s(parts[2]));
    }
    if (pv_true(parts[3])) {
        bstr_adds(&out, ", ");
        bstr_adds(&out, pv_s(parts[3]));
    }
    PV *result = pv_strn(bstr_cstr(&out), out.length);
    bstr_free(&out);
    return result;
}

PV *bename_name_to_xname(PV *self) {
    PV *dm = bcfg_get_dm();
    PV *namestring = pv_array();
    PV *xns = bcfg_getoption(K("output_xnamesep"));
    PV *nps = bdm_get_constant_value(dm, K("nameparts"));
    pv_sort(nps, pv_cmp_str, NULL);
    for (size_t i = 0; i < pv_count(nps); i++) {
        PV *np = pv_at(nps, i);
        PV *part = bename_get_namepart(self, np);
        if (pv_true(part)) {
            part = pl_subst(part, "~", " ", "g", NULL);
            pv_push(namestring, pv_fmt("%s%s%s", pv_s(np), pv_s(xns), pv_s(part)));
        }
    }
    /* Name scope useprefix */
    PV *useprefix = bename_get_option(self, K("useprefix"));
    if (pv_defined(useprefix)) {
        pv_push(namestring,
                pv_fmt("useprefix%s%s", pv_s(xns), pv_s(butil_map_boolean(K("useprefix"), useprefix, K("tostring")))));
    }
    /* Name scope sortingnamekeytemplatename */
    PV *snks = bename_get_option(self, K("sortingnamekeytemplatename"));
    if (pv_true(snks)) {
        pv_push(namestring, pv_fmt("sortingnamekeytemplatename%s%s", pv_s(xns), pv_s(snks)));
    }
    return pl_join(", ", namestring);
}
