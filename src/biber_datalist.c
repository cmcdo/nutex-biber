/* nutex-biber, a C port of Biber 2.21 for NuTeX: Artistic License 2.0 (LICENSE), with the notices in NOTICE.
 * Ported from Biber 2.21's lib/Biber/DataList.pm. */
/* Biber::DataList (Biber/DataList.pm of Biber 2.21), ported over PVs. See biber_datalist.h.
 *
 * The per-list state lives under $self->{state} as in Biber. Perl autovivifies the hashes of a path on assignment; reads here
 * do not create anything, which no reader can tell apart (no code iterates over the levels a read would have created). A
 * path through a value that is not a hash dies as Perl does under "strict refs". */
#include "biber_core.h"

#include <stdbool.h>
#include <stddef.h>
#include <string.h>


/* U+10FFFD, Biber's separator for name lists used as hash keys. */
#define BDL_SEP "\xF4\x8F\xBF\xBD"
#define BDL_SEP_LENGTH 4

/* Data::Compare recurses through our small trees (name disambiguation schemas, name lists); deeper is not Biber's data. */
#define BDL_COMPARE_DEPTH_LIMIT 64

/* ---- hashes as Perl uses them here ---- */

/* A value to store: NULL (undef given as a C null) becomes undef. */
static PV *or_undef(PV *v) {
    if (v == NULL) {
        return pv_undef();
    }
    return v;
}

/* The value of $h->{$k}, where $h is a value met on a path: undef stays undef (an rvalue does not autovivify), a hash is
 * read, anything else dies as Perl does with "strict refs". */
static PV *path_hash(PV *v, const char *where) {
    if (v == NULL || v->kind == PV_UNDEF) {
        return NULL;
    }
    if (v->kind == PV_HASH) {
        return v;
    }
    if (v->kind == PV_STR) {
        pl_die(where, "Can't use string (\"%s\") as a HASH ref while \"strict refs\" in use", pv_s(v));
    }
    pl_die(where, "Not a HASH reference");
}

static PV *hget(PV *h, PV *k, const char *where) {
    PV *hash = path_hash(h, where);
    if (hash == NULL) {
        return pv_undef();
    }
    return pv_getn(hash, pv_s(k), pv_len(k));
}

static PV *hgets(PV *h, const char *k, const char *where) {
    PV *hash = path_hash(h, where);
    if (hash == NULL) {
        return pv_undef();
    }
    return pv_get(hash, k);
}

/* $h->{$k} as a hash, made when undef (autovivification on assignment). */
static PV *hviv(PV *h, PV *k, const char *where) {
    PV *v = pv_getn(h, pv_s(k), pv_len(k));
    if (v == NULL || v->kind == PV_UNDEF) {
        PV *fresh = pv_hash();
        pv_setn(h, pv_s(k), pv_len(k), fresh);
        return fresh;
    }
    return path_hash(v, where);
}

static PV *hvivs(PV *h, const char *k, const char *where) {
    PV *v = pv_get(h, k);
    if (v == NULL || v->kind == PV_UNDEF) {
        PV *fresh = pv_hash();
        pv_set(h, k, fresh);
        return fresh;
    }
    return path_hash(v, where);
}

/* A count slot's numeric value. A reference numifies to its address in Perl, always far above any count: such a slot only
 * arises when a name list's key collides with a hash level ("final", a year), and only its being > 1 matters then. */
static long long count_value(PV *v) {
    if (v != NULL && (v->kind == PV_HASH || v->kind == PV_ARRAY || v->kind == PV_PTR)) {
        return 1000000000LL;
    }
    return pv_iv(v);
}

/* ++$h->{$k}: returns the new value. */
static PV *hincr(PV *h, PV *k) {
    PV *old = pv_getn(h, pv_s(k), pv_len(k));
    PV *now = pv_int(count_value(old) + 1);
    pv_setn(h, pv_s(k), pv_len(k), now);
    return now;
}

/* scalar keys %$h, for a value met on a path (undef has none). */
static PV *hcount(PV *h, const char *where) {
    PV *hash = path_hash(h, where);
    if (hash == NULL) {
        return pv_int(0);
    }
    return pv_int((long long)pv_keys_count(hash));
}

static PV *state(PV *self) {
    return hvivs(self, "state", "DataList.pm");
}

/* join("\x{10FFFD}", @$list): undef elements join as "". */
static PV *join_sep(PV *list) {
    BStr b = {0};
    size_t n = pv_count(list);
    for (size_t i = 0; i < n; ++i) {
        if (i > 0) {
            bstr_add(&b, BDL_SEP, BDL_SEP_LENGTH);
        }
        PV *item = pv_at(list, i);
        bstr_add(&b, pv_s(item), pv_len(item));
    }
    PV *out = pv_strn(bstr_cstr(&b), b.length);
    bstr_free(&b);
    return out;
}

/* split("\x{10FFFD}", $s): Perl's split, keeping leading empty fields and dropping trailing ones. */
static PV *split_sep(PV *s) {
    PV *out = pv_array();
    const char *bytes = pv_s(s);
    size_t n = pv_len(s);
    size_t start = 0;
    size_t i = 0;
    while (i + BDL_SEP_LENGTH <= n) {
        if (memcmp(bytes + i, BDL_SEP, BDL_SEP_LENGTH) == 0) {
            pv_push(out, pv_strn(bytes + start, i - start));
            i += BDL_SEP_LENGTH;
            start = i;
        } else {
            i += 1;
        }
    }
    pv_push(out, pv_strn(bytes + start, n - start));
    while (pv_count(out) > 0 && pv_len(pv_last(out)) == 0) {
        pv_pop(out);
    }
    return out;
}

/* $self->{state}{namelistdata}{$nlid}{$nid}{$field}, read. */
static PV *nld_get(PV *self, PV *nlid, PV *nid, const char *field) {
    PV *st = hgets(self, "state", "DataList.pm");
    PV *nld = hgets(st, "namelistdata", "DataList.pm");
    PV *l = hget(nld, nlid, "DataList.pm");
    PV *n = hget(l, nid, "DataList.pm");
    return hgets(n, field, "DataList.pm");
}

/* The hash $self->{state}{namelistdata}{$nlid}{$nid}, made as needed. */
static PV *nld_name(PV *self, PV *nlid, PV *nid) {
    PV *nld = hvivs(state(self), "namelistdata", "DataList.pm");
    PV *l = hviv(nld, nlid, "DataList.pm");
    return hviv(l, nid, "DataList.pm");
}

/* The hash $self->{state}{namelistdata}{$nlid}, made as needed. */
static PV *nld_list(PV *self, PV *nlid) {
    PV *nld = hvivs(state(self), "namelistdata", "DataList.pm");
    return hviv(nld, nlid, "DataList.pm");
}

/* ---- Data::Compare ---- */

static bool compare_rec(PV *a, PV *b, int depth) {
    if (depth > BDL_COMPARE_DEPTH_LIMIT) {
        pl_die("DataList.pm", "Data::Compare: structure nested deeper than %d levels", BDL_COMPARE_DEPTH_LIMIT);
    }
    bool a_ref = a != NULL && (a->kind == PV_ARRAY || a->kind == PV_HASH || a->kind == PV_PTR);
    bool b_ref = b != NULL && (b->kind == PV_ARRAY || b->kind == PV_HASH || b->kind == PV_PTR);
    if (!a_ref && !b_ref) {
        if (pv_defined(a) && pv_defined(b)) {
            if (pv_len(a) != pv_len(b)) {
                return false;
            }
            return memcmp(pv_s(a), pv_s(b), pv_len(a)) == 0;
        }
        return !(pv_defined(a) || pv_defined(b));
    }
    if (strcmp(pv_ref(a), pv_ref(b)) != 0 || !a_ref || !b_ref) {
        return false;
    }
    if (a == b) {
        return true;
    }
    if (a->kind == PV_PTR) {
        /* Same type of C object: equal only when it is the same object (handled above) or the same pointer. */
        return a->u.ptr.pointer == b->u.ptr.pointer;
    }
    if (a->kind == PV_ARRAY) {
        if (pv_count(a) != pv_count(b)) {
            return false;
        }
        bool equal = true;
        for (size_t i = 0; i < pv_count(a); ++i) {
            if (!compare_rec(pv_at(a, i), pv_at(b, i), depth + 1)) {
                equal = false;
            }
        }
        return equal;
    }
    /* hashes (blessed ones compare as their contents) */
    if (pv_keys_count(a) != pv_keys_count(b)) {
        return false;
    }
    for (size_t i = 0; i < pv_keys_count(a); ++i) {
        const char *k = pv_key_at(a, i);
        size_t kn = a->u.hash.pairs[i].key_length;
        if (!pv_existsn(b, k, kn)) {
            return false;
        }
        if (!compare_rec(pv_value_at(a, i), pv_getn(b, k, kn), depth + 1)) {
            return false;
        }
    }
    return true;
}

PV *bdl_compare(PV *a, PV *b) {
    if (compare_rec(a, b, 0)) {
        return K("1");
    }
    return K("0");
}

/* ---- the subs of Biber::DataList, in order ---- */

void bdl_init_globals(void) {
}

PV *bdl_new(PV *params) {
    PV *self = pv_hash();
    if (pv_is_hash(params)) {
        for (size_t i = 0; i < pv_keys_count(params); ++i) {
            pv_setn(self, pv_key_at(params, i), params->u.hash.pairs[i].key_length, pv_value_at(params, i));
        }
    }
    return pv_bless(self, "Biber::DataList");
}

void bdl_set_section(PV *self, PV *section) {
    pv_set(self, "section", pl_lc(section));
}

PV *bdl_get_section(PV *self) {
    return pv_get(self, "section");
}

void bdl_reset_state(PV *self) {
    pv_set(self, "state", pv_hash());
}

void bdl_incr_seenpa(PV *self, PV *base, PV *hash) {
    PV *seenpa = hvivs(state(self), "seenpa", "DataList.pm:78");
    PV *b = hviv(seenpa, base, "DataList.pm:78");
    pv_setn(b, pv_s(hash), pv_len(hash), K("1"));
}

PV *bdl_get_seenpa(PV *self, PV *base) {
    PV *seenpa = hgets(pv_get(self, "state"), "seenpa", "DataList.pm:92");
    return hcount(hget(seenpa, base, "DataList.pm:92"), "DataList.pm:92");
}

void bdl_reset_entryfields(PV *self) {
    pv_set(state(self), "fields", pv_hash());
}

PV *bdl_get_entryfield(PV *self, PV *citekey, PV *f) {
    PV *fields = hgets(pv_get(self, "state"), "fields", "DataList.pm:116");
    return hget(hget(fields, citekey, "DataList.pm:116"), f, "DataList.pm:116");
}

void bdl_set_entryfield(PV *self, PV *citekey, PV *f, PV *v) {
    PV *fields = hvivs(state(self), "fields", "DataList.pm:127");
    PV *k = hviv(fields, citekey, "DataList.pm:127");
    pv_setn(k, pv_s(f), pv_len(f), or_undef(v));
}

void bdl_add_uniquenamecount(PV *self, PV *name, PV *namecontext, PV *key) {
    PV *c = hvivs(state(self), "uniquenamecount", "DataList.pm:140");
    PV *n = hviv(c, name, "DataList.pm:140");
    PV *x = hviv(n, namecontext, "DataList.pm:140");
    hincr(x, key);
}

void bdl_add_uniquenamecount_all(PV *self, PV *name, PV *namecontext, PV *key) {
    PV *c = hvivs(state(self), "uniquenamecount_all", "DataList.pm:153");
    PV *n = hviv(c, name, "DataList.pm:153");
    PV *x = hviv(n, namecontext, "DataList.pm:153");
    hincr(x, key);
}

PV *bdl_get_uniquelistcount(PV *self, PV *namelist) {
    PV *c = hgets(pv_get(self, "state"), "uniquelistcount", "DataList.pm:166");
    PV *g = hgets(c, "global", "DataList.pm:166");
    return hget(g, join_sep(namelist), "DataList.pm:166");
}

void bdl_add_uniquelistcount(PV *self, PV *namelist) {
    PV *c = hvivs(state(self), "uniquelistcount", "DataList.pm:177");
    PV *g = hvivs(c, "global", "DataList.pm:177");
    hincr(g, join_sep(namelist));
}

void bdl_add_uniquelistcount_final(PV *self, PV *namelist, PV *labelyear) {
    PV *c = hvivs(state(self), "uniquelistcount", "DataList.pm:190");
    PV *g = hvivs(c, "global", "DataList.pm:190");
    PV *final = hvivs(g, "final", "DataList.pm:190");
    PV *joined = join_sep(namelist);
    hincr(final, joined);
    if (pv_true(labelyear)) { /* uniquelist=minyear */
        PV *y = hviv(final, labelyear, "DataList.pm:192");
        hincr(y, joined);
    }
}

void bdl_add_uniquelistcount_minyear(PV *self, PV *minyearnamelist, PV *year, PV *namelist) {
    /* Allow year a default in case labelyear is undef */
    PV *y = year;
    if (!pv_defined(y)) {
        y = K("0");
    }
    PV *c = hvivs(state(self), "uniquelistcount", "DataList.pm:208");
    PV *m = hvivs(c, "minyear", "DataList.pm:208");
    PV *l = hviv(m, join_sep(minyearnamelist), "DataList.pm:208");
    PV *yh = hviv(l, y, "DataList.pm:208");
    hincr(yh, join_sep(namelist));
}

PV *bdl_get_uniquelistcount_minyear(PV *self, PV *minyearnamelist, PV *year) {
    PV *y = year;
    if (!pv_defined(y)) {
        y = K("0");
    }
    /* keys ...->%* autovivifies the path in Perl; nothing reads those empty hashes, so this only reads. */
    PV *c = hgets(pv_get(self, "state"), "uniquelistcount", "DataList.pm:221");
    PV *m = hgets(c, "minyear", "DataList.pm:221");
    PV *l = hget(m, join_sep(minyearnamelist), "DataList.pm:221");
    return hcount(hget(l, y, "DataList.pm:221"), "DataList.pm:221");
}

PV *bdl_get_uniquelistcount_final(PV *self, PV *namelist) {
    PV *c = hgets(pv_get(self, "state"), "uniquelistcount", "DataList.pm:232");
    PV *g = hgets(c, "global", "DataList.pm:232");
    PV *final = hgets(g, "final", "DataList.pm:232");
    PV *v = hget(final, join_sep(namelist), "DataList.pm:232");
    if (!pv_defined(v)) {
        return K("0");
    }
    return v;
}

void bdl_reset_uniquelistcount(PV *self) {
    pv_set(state(self), "uniquelistcount", pv_hash());
}

void bdl_reset_uniquenamecount(PV *self) {
    PV *st = state(self);
    pv_set(st, "uniquenamecount", pv_hash());
    pv_set(st, "uniquenamecount_all", pv_hash());
}

PV *bdl_get_basenamestring(PV *self, PV *nlid, PV *nid) {
    return nld_get(self, nlid, nid, "basenamestring");
}

PV *bdl_get_namestring(PV *self, PV *nlid, PV *nid) {
    return nld_get(self, nlid, nid, "namestring");
}

PV *bdl_get_namestrings(PV *self, PV *nlid, PV *nid) {
    return nld_get(self, nlid, nid, "namestrings");
}

void bdl_set_namedis(PV *self, PV *nlid, PV *nid, PV *ns, PV *nss, PV *nds) {
    PV *n = nld_name(self, nlid, nid);
    pv_set(n, "namestring", or_undef(ns));
    pv_set(n, "namestrings", or_undef(nss));
    size_t count = pv_count(nds);
    for (size_t i = 0; i < count; ++i) {
        PV *se = pv_at(nds, i);
        /* make these explicit for faster lookup since they are static */
        if (pv_eq(pv_at(se, 0), "base")) {
            pv_set(n, "basenamestring", pv_at(nss, i));
            pv_set(n, "basenamestringparts", pv_at(se, 1));
            break;
        }
    }
    pv_set(n, "namedisschema", or_undef(nds));
}

PV *bdl_is_unbasepart(PV *self, PV *nlid, PV *nid, PV *np) {
    PV *parts = nld_get(self, nlid, nid, "basenamestringparts");
    size_t count = pv_count(parts);
    for (size_t i = 0; i < count; ++i) {
        PV *p = pv_at(parts, i);
        /* List::Util::first returns the element found: a part named "0" or "" would be false */
        if (pl_eq(p, np)) {
            if (pv_true(p)) {
                return K("1");
            }
            return K("0");
        }
    }
    return K("0");
}

PV *bdl_get_namehash(PV *self, PV *nlid, PV *nid) {
    return nld_get(self, nlid, nid, "hash");
}

void bdl_set_namehash(PV *self, PV *nlid, PV *nid, PV *s) {
    pv_set(nld_name(self, nlid, nid), "hash", or_undef(s));
}

PV *bdl_get_unmininfo(PV *self, PV *nlid, PV *nid) {
    return nld_get(self, nlid, nid, "unmininfo");
}

void bdl_set_unmininfo(PV *self, PV *nlid, PV *nid, PV *s) {
    pv_set(nld_name(self, nlid, nid), "unmininfo", or_undef(s));
}

PV *bdl_get_namedisschema(PV *self, PV *nlid, PV *nid) {
    return nld_get(self, nlid, nid, "namedisschema");
}

PV *bdl_get_unsummary(PV *self, PV *nlid, PV *nid) {
    PV *un = nld_get(self, nlid, nid, "un");
    if (!pv_defined(un)) {
        return pv_undef();
    }
    /* For a 'base' entry $un->[1] is an array (stringified, never 'none'), so the second test decides. */
    PV *u0 = pv_at(un, 0);
    PV *u1 = pv_at(un, 1);
    if ((pv_is_str(u1) && pv_eq(u1, "none")) || pv_eq(u0, "base")) {
        return K("0");
    }
    if (pv_is_str(u1) && pv_eq(u1, "init")) {
        return K("1");
    }
    if (pv_is_str(u1) && (pv_eq(u1, "full") || pv_eq(u1, "fullonly"))) {
        return K("2");
    }
    return K("0");
}

PV *bdl_get_unpart(PV *self, PV *nlid, PV *nid) {
    PV *un = nld_get(self, nlid, nid, "un");
    if (!pv_defined(un)) {
        return pv_undef();
    }
    return pv_at(un, 0);
}

PV *bdl_get_unparts(PV *self, PV *nlid, PV *nid, PV *np) {
    PV *unparts = nld_get(self, nlid, nid, "unparts");
    return hget(unparts, np, "DataList.pm:445");
}

void bdl_set_unparts(PV *self, PV *nlid, PV *nid, PV *np, PV *s) {
    PV *unparts = hvivs(nld_name(self, nlid, nid), "unparts", "DataList.pm:456");
    pv_setn(unparts, pv_s(np), pv_len(np), or_undef(s));
}

PV *bdl__get_uniquename(PV *self, PV *name, PV *namecontext) {
    PV *c = hgets(pv_get(self, "state"), "uniquenamecount", "DataList.pm:471");
    PV *x = hget(hget(c, name, "DataList.pm:471"), namecontext, "DataList.pm:471");
    PV *hash = path_hash(x, "DataList.pm:471");
    if (hash == NULL) {
        return pv_array();
    }
    return pv_keys_sorted(hash);
}

PV *bdl_get_uniquename(PV *self, PV *nlid, PV *nid) {
    return nld_get(self, nlid, nid, "un");
}

void bdl_set_uniquename(PV *self, PV *nlid, PV *nid, PV *s) {
    PV *currval = nld_get(self, nlid, nid, "un");
    /* Set modified flag to positive if we changed something */
    if (!pv_defined(currval) || !compare_rec(currval, s, 0)) {
        bdl_set_unul_changed(self, K("1"));
    }
    pv_set(nld_name(self, nlid, nid), "un", or_undef(s));
}

void bdl_reset_uniquename(PV *self, PV *nlid, PV *nid) {
    PV *n = nld_name(self, nlid, nid);
    PV *un = pv_array();
    pv_push(un, K("base"));
    pv_push(un, pv_get(n, "basenamestringparts"));
    pv_set(n, "un", un);
}

PV *bdl_get_uniquename_all(PV *self, PV *nlid, PV *nid) {
    return nld_get(self, nlid, nid, "unall");
}

void bdl_set_uniquename_all(PV *self, PV *nlid, PV *nid, PV *s) {
    pv_set(nld_name(self, nlid, nid), "unall", or_undef(s));
}

PV *bdl_count_uniquelist(PV *self, PV *namelist) {
    (void)self;
    return pv_int((long long)pv_count(namelist));
}

PV *bdl_get_uniquelist(PV *self, PV *nlid) {
    PV *st = hgets(self, "state", "DataList.pm:562");
    PV *nld = hgets(st, "namelistdata", "DataList.pm:562");
    return hgets(hget(nld, nlid, "DataList.pm:562"), "ul", "DataList.pm:562");
}

void bdl_set_uniquelist(PV *self, PV *nl, PV *namelist, PV *labelyear, PV *ul, PV *maxcn, PV *mincn) {
    PV *nlid = pv_get(nl, "id");
    long long uniquelist = (long long)pv_count(namelist);
    long long num_names = (long long)pv_count(pv_get(nl, "namelist"));
    PV *currval = bdl_get_uniquelist(self, nlid);

    /* Set modified flag to positive if we changed something */
    if (!pv_defined(currval) || pv_num(currval) != (double)uniquelist) {
        bdl_set_unul_changed(self, K("1"));
    }

    /* Special case $uniquelist <=1 is meaningless */
    if (uniquelist <= 1) {
        return;
    }

    /* Don't set uniquelist unless the list is longer than maxcitenames as it was therefore never truncated to mincitenames
     * in the first place and uniquelist is a "local mincitenames" */
    if (!((double)num_names > pv_num(maxcn))) {
        return;
    }

    /* No disambiguation needed if uniquelist is <= mincitenames, except when the list length is mincitenames */
    if ((double)uniquelist <= pv_num(mincn) && !(pv_num(mincn) == (double)num_names)) {
        return;
    }

    /* if final count > 1 (identical lists) */
    if (count_value(bdl_get_uniquelistcount_final(self, namelist)) > 1) {
        /* index where this namelist begins to differ from any other; 0 or undef: no disambiguation */
        PV *index = bdl_namelist_differs_index(self, namelist);
        if (!pv_true(index)) {
            return;
        }
        uniquelist = pv_iv(index) + 1; /* convert zero-based index into 1-based uniquelist value */
    } else if (num_names > uniquelist && !pv_true(bdl_namelist_differs_nth(self, namelist, pv_int(uniquelist), ul, labelyear))) {
        /* If there are more names than uniquelist, reduce it by one unless there is another list which differs at
         * uniquelist and is at least as long */
        uniquelist -= 1;
    }

    pv_set(nld_list(self, nlid), "ul", pv_int(uniquelist));
}

PV *bdl_get_visible_cite(PV *self, PV *nlid) {
    PV *nld = hgets(hgets(self, "state", "DataList.pm"), "namelistdata", "DataList.pm");
    return hgets(hget(nld, nlid, "DataList.pm:657"), "viscite", "DataList.pm:657");
}

void bdl_set_visible_cite(PV *self, PV *nlid, PV *s) {
    pv_set(nld_list(self, nlid), "viscite", or_undef(s));
}

PV *bdl_get_visible_bib(PV *self, PV *nlid) {
    PV *nld = hgets(hgets(self, "state", "DataList.pm"), "namelistdata", "DataList.pm");
    return hgets(hget(nld, nlid, "DataList.pm:680"), "visbib", "DataList.pm:680");
}

void bdl_set_visible_bib(PV *self, PV *nlid, PV *s) {
    pv_set(nld_list(self, nlid), "visbib", or_undef(s));
}

PV *bdl_get_visible_sort(PV *self, PV *nlid) {
    PV *nld = hgets(hgets(self, "state", "DataList.pm"), "namelistdata", "DataList.pm");
    return hgets(hget(nld, nlid, "DataList.pm:703"), "vissort", "DataList.pm:703");
}

void bdl_set_visible_sort(PV *self, PV *nlid, PV *s) {
    pv_set(nld_list(self, nlid), "vissort", or_undef(s));
}

PV *bdl_get_visible_alpha(PV *self, PV *nlid) {
    PV *nld = hgets(hgets(self, "state", "DataList.pm"), "namelistdata", "DataList.pm");
    return hgets(hget(nld, nlid, "DataList.pm:726"), "visalpha", "DataList.pm:726");
}

void bdl_set_visible_alpha(PV *self, PV *nlid, PV *s) {
    pv_set(nld_list(self, nlid), "visalpha", or_undef(s));
}

PV *bdl_get_numofuniquenames(PV *self, PV *name, PV *namecontext) {
    PV *c = hgets(pv_get(self, "state"), "uniquenamecount", "DataList.pm:749");
    return hcount(hget(hget(c, name, "DataList.pm:749"), namecontext, "DataList.pm:749"), "DataList.pm:749");
}

PV *bdl_get_numofuniquenames_all(PV *self, PV *name, PV *namecontext) {
    PV *c = hgets(pv_get(self, "state"), "uniquenamecount_all", "DataList.pm:760");
    return hcount(hget(hget(c, name, "DataList.pm:760"), namecontext, "DataList.pm:760"), "DataList.pm:760");
}

PV *bdl_get_unul_done(PV *self) {
    if (pv_true(pv_get(self, "unulchanged"))) {
        return K("0");
    }
    return K("1");
}

void bdl_set_unul_changed(PV *self, PV *val) {
    pv_set(self, "unulchanged", or_undef(val));
}

void bdl_reset_seen_extra(PV *self) {
    PV *st = state(self);
    pv_set(st, "seen_extradate", pv_hash());
    pv_set(st, "seen_extraname", pv_hash());
    pv_set(st, "seen_extratitle", pv_hash());
    pv_set(st, "seen_extratitleyear", pv_hash());
    pv_set(st, "seen_extraalpha", pv_hash());
    pv_set(st, "seen_nametitledateparts", pv_hash());
    pv_set(st, "seen_labelname", pv_hash());
    pv_set(st, "seen_nametitle", pv_hash());
    pv_set(st, "seen_titleyear", pv_hash());
}

static PV *incr_state_counter(PV *self, const char *counter, PV *k) {
    return hincr(hvivs(state(self), counter, "DataList.pm"), k);
}

/* $self->{state}{$counter}{$k} // 0 */
static PV *get_state_counter(PV *self, const char *counter, PV *k) {
    PV *v = hget(hgets(pv_get(self, "state"), counter, "DataList.pm"), k, "DataList.pm");
    if (!pv_defined(v)) {
        return K("0");
    }
    return v;
}

/* $self->{state}{$counter}{$k}, undef when absent */
static PV *get_state_value(PV *self, const char *counter, PV *k) {
    return hget(hgets(pv_get(self, "state"), counter, "DataList.pm"), k, "DataList.pm");
}

PV *bdl_incr_seen_extradate(PV *self, PV *ey) {
    return incr_state_counter(self, "seen_extradate", ey);
}

PV *bdl_incr_seen_extraname(PV *self, PV *en) {
    return incr_state_counter(self, "seen_extraname", en);
}

PV *bdl_incr_seen_labelname(PV *self, PV *ln) {
    return incr_state_counter(self, "seen_labelname", ln);
}

PV *bdl_incr_seen_extratitle(PV *self, PV *et) {
    return incr_state_counter(self, "seen_extratitle", et);
}

PV *bdl_incr_seen_extratitleyear(PV *self, PV *ety) {
    return incr_state_counter(self, "seen_extratitleyear", ety);
}

PV *bdl_incr_seen_extraalpha(PV *self, PV *ea) {
    return incr_state_counter(self, "seen_extraalpha", ea);
}

PV *bdl_get_seen_nametitledateparts(PV *self, PV *ny) {
    return get_state_counter(self, "seen_nametitledateparts", ny);
}

/* "$a,$b" with undef as "" */
static PV *comma_pair(PV *a, PV *b) {
    BStr s = {0};
    bstr_add(&s, pv_s(a), pv_len(a));
    bstr_addc(&s, ',');
    bstr_add(&s, pv_s(b), pv_len(b));
    PV *out = pv_strn(bstr_cstr(&s), s.length);
    bstr_free(&s);
    return out;
}

void bdl_incr_seen_nametitledateparts(PV *self, PV *ns, PV *ys) {
    PV *tmp = comma_pair(ns, ys);
    PV *h = hvivs(state(self), "seen_nametitledateparts", "DataList.pm:907");
    /* We can always increment this to 1 */
    if (!pv_existsn(h, pv_s(tmp), pv_len(tmp))) {
        hincr(h, tmp);
    } else {
        /* But beyond that only if we have a labelname/labeltitle in the entry */
        if (pv_true(ns)) {
            hincr(h, tmp);
        }
    }
}

PV *bdl_get_seen_labelname(PV *self, PV *ln) {
    return get_state_counter(self, "seen_labelname", ln);
}

PV *bdl_get_seen_nametitle(PV *self, PV *nt) {
    return get_state_counter(self, "seen_nametitle", nt);
}

void bdl_incr_seen_nametitle(PV *self, PV *ns, PV *ts) {
    PV *tmp = comma_pair(ns, ts);
    PV *h = hvivs(state(self), "seen_nametitle", "DataList.pm:960");
    /* We can always increment this to 1 (note: a truth test here, where nametitledateparts tests existence) */
    if (!pv_true(pv_getn(h, pv_s(tmp), pv_len(tmp)))) {
        hincr(h, tmp);
    } else {
        if (pv_true(ts)) {
            hincr(h, tmp);
        }
    }
}

PV *bdl_get_seen_titleyear(PV *self, PV *ty) {
    return get_state_counter(self, "seen_titleyear", ty);
}

void bdl_incr_seen_titleyear(PV *self, PV *ts, PV *ys) {
    PV *tmp = comma_pair(ts, ys);
    PV *h = hvivs(state(self), "seen_titleyear", "DataList.pm:1001");
    if (!pv_true(pv_getn(h, pv_s(tmp), pv_len(tmp)))) {
        hincr(h, tmp);
    } else {
        if (pv_true(ts)) {
            hincr(h, tmp);
        }
    }
}

void bdl_reset_workuniqueness(PV *self) {
    PV *st = state(self);
    pv_set(st, "seenname", pv_hash());
    pv_set(st, "seentitle", pv_hash());
    pv_set(st, "seenbaretitle", pv_hash());
    pv_set(st, "seenwork", pv_hash());
}

PV *bdl_get_seenname(PV *self, PV *identifier) {
    return get_state_value(self, "seenname", identifier);
}

void bdl_incr_seenname(PV *self, PV *identifier) {
    incr_state_counter(self, "seenname", identifier);
}

PV *bdl_get_seentitle(PV *self, PV *identifier) {
    return get_state_value(self, "seentitle", identifier);
}

void bdl_incr_seentitle(PV *self, PV *identifier) {
    incr_state_counter(self, "seentitle", identifier);
}

PV *bdl_get_seenbaretitle(PV *self, PV *identifier) {
    return get_state_value(self, "seenbaretitle", identifier);
}

void bdl_incr_seenbaretitle(PV *self, PV *identifier) {
    incr_state_counter(self, "seenbaretitle", identifier);
}

PV *bdl_get_seenwork(PV *self, PV *identifier) {
    return get_state_value(self, "seenwork", identifier);
}

void bdl_incr_seenwork(PV *self, PV *identifier) {
    incr_state_counter(self, "seenwork", identifier);
}

void bdl_incr_la_disambiguation(PV *self, PV *la) {
    incr_state_counter(self, "ladisambiguation", la);
}

PV *bdl_get_la_disambiguation(PV *self, PV *la) {
    return get_state_counter(self, "ladisambiguation", la);
}

void bdl_set_sortingtemplatename(PV *self, PV *stn) {
    pv_set(self, "sortingtemplatename", pl_lc(stn));
}

PV *bdl_get_attrs(PV *self) {
    static const char *const fields[] = {
        "sortingtemplatename", "sortingnamekeytemplatename", "labelprefix",
        "uniquenametemplatename", "labelalphanametemplatename", "namehashtemplatename",
    };
    BStr b = {0};
    for (size_t i = 0; i < sizeof fields / sizeof fields[0]; ++i) {
        if (i > 0) {
            bstr_addc(&b, '/');
        }
        PV *v = pv_get(self, fields[i]);
        bstr_add(&b, pv_s(v), pv_len(v));
    }
    PV *out = pv_strn(bstr_cstr(&b), b.length);
    bstr_free(&b);
    return out;
}

PV *bdl_get_sortingtemplatename(PV *self) {
    return pv_get(self, "sortingtemplatename");
}

void bdl_set_sortingnamekeytemplatename(PV *self, PV *snksn) {
    pv_set(self, "sortingnamekeytemplatename", pl_lc(snksn));
}

PV *bdl_get_sortingnamekeytemplatename(PV *self) {
    return pv_get(self, "sortingnamekeytemplatename");
}

void bdl_set_uniquenametemplatename(PV *self, PV *untn) {
    pv_set(self, "uniquenametemplatename", pl_lc(untn));
}

PV *bdl_get_uniquenametemplatename(PV *self) {
    return pv_get(self, "uniquenametemplatename");
}

void bdl_set_labelalphanametemplatename(PV *self, PV *latn) {
    pv_set(self, "labelalphanametemplatename", pl_lc(latn));
}

PV *bdl_get_labelalphanametemplatename(PV *self) {
    return pv_get(self, "labelalphanametemplatename");
}

void bdl_set_namehashtemplatename(PV *self, PV *nhtn) {
    pv_set(self, "namehashtemplatename", pl_lc(nhtn));
}

PV *bdl_get_namehashtemplatename(PV *self) {
    return pv_get(self, "namehashtemplatename");
}

void bdl_set_sortinit_collator(PV *self, PV *collator) {
    pv_set(self, "sortinitcollator", or_undef(collator));
}

PV *bdl_get_sortinit_collator(PV *self) {
    return pv_get(self, "sortinitcollator");
}

PV *bdl_get_labelprefix(PV *self) {
    return pv_get(self, "labelprefix");
}

void bdl_set_labelprefix(PV *self, PV *pn) {
    pv_set(self, "labelprefix", or_undef(pn));
}

void bdl_set_name(PV *self, PV *name) {
    pv_set(self, "name", or_undef(name));
}

PV *bdl_get_name(PV *self) {
    return pv_get(self, "name");
}

void bdl_set_type(PV *self, PV *type) {
    pv_set(self, "type", pl_lc(type));
}

PV *bdl_get_type(PV *self) {
    return pv_get(self, "type");
}

void bdl_set_keys(PV *self, PV *keys) {
    pv_set(self, "keys", or_undef(keys));
}

PV *bdl_get_keys(PV *self) {
    return pv_get(self, "keys");
}

PV *bdl_count_keys(PV *self) {
    return pv_int((long long)pv_count(pv_get(self, "keys")));
}

PV *bdl_get_namelistdata(PV *self) {
    return hgets(pv_get(self, "state"), "namelistdata", "DataList.pm:1428");
}

void bdl_set_namelistdata(PV *self, PV *nld) {
    pv_set(state(self), "namelistdata", or_undef(nld));
}

PV *bdl_get_labelalphadata(PV *self) {
    return hgets(pv_get(self, "state"), "labelalphadata", "DataList.pm:1450");
}

void bdl_set_labelalphadata(PV *self, PV *lad) {
    pv_set(state(self), "labelalphadata", or_undef(lad));
}

PV *bdl_get_labelalphadata_for_key(PV *self, PV *key) {
    return get_state_value(self, "labelalphadata", key);
}

/* $self->{state}{$what}{$key} = $v, unless $key is undef */
static void set_state_for_key(PV *self, const char *what, PV *key, PV *v) {
    if (!pv_defined(key)) {
        return;
    }
    PV *h = hvivs(state(self), what, "DataList.pm");
    pv_setn(h, pv_s(key), pv_len(key), or_undef(v));
}

/* $self->{state}{$what}{$key}, undef when $key is undef */
static PV *get_state_for_key(PV *self, const char *what, PV *key) {
    if (!pv_defined(key)) {
        return pv_undef();
    }
    return get_state_value(self, what, key);
}

void bdl_set_labelalphadata_for_key(PV *self, PV *key, PV *la) {
    set_state_for_key(self, "labelalphadata", key, la);
}

void bdl_set_extradatedata_for_key(PV *self, PV *key, PV *ed) {
    set_state_for_key(self, "extradatedata", key, ed);
}

void bdl_set_extranamedata_for_key(PV *self, PV *key, PV *en) {
    set_state_for_key(self, "extranamedata", key, en);
}

PV *bdl_get_extranamedata_for_key(PV *self, PV *key) {
    return get_state_for_key(self, "extranamedata", key);
}

void bdl_set_extradatedata(PV *self, PV *ed) {
    pv_set(state(self), "extradatedata", or_undef(ed));
}

PV *bdl_get_extradatedata_for_key(PV *self, PV *key) {
    return get_state_for_key(self, "extradatedata", key);
}

void bdl_set_extratitledata_for_key(PV *self, PV *key, PV *ed) {
    set_state_for_key(self, "extratitledata", key, ed);
}

void bdl_set_extratitledata(PV *self, PV *ed) {
    pv_set(state(self), "extratitledata", or_undef(ed));
}

PV *bdl_get_extratitledata_for_key(PV *self, PV *key) {
    return get_state_for_key(self, "extratitledata", key);
}

void bdl_set_extratitleyeardata_for_key(PV *self, PV *key, PV *ed) {
    set_state_for_key(self, "extratitleyeardata", key, ed);
}

void bdl_set_extratitleyeardata(PV *self, PV *ed) {
    pv_set(state(self), "extratitleyeardata", or_undef(ed));
}

PV *bdl_get_extratitleyeardata_for_key(PV *self, PV *key) {
    return get_state_for_key(self, "extratitleyeardata", key);
}

void bdl_set_extraalphadata_for_key(PV *self, PV *key, PV *ed) {
    set_state_for_key(self, "extraalphadata", key, ed);
}

void bdl_set_extraalphadata(PV *self, PV *ed) {
    pv_set(state(self), "extraalphadata", or_undef(ed));
}

PV *bdl_get_extraalphadata_for_key(PV *self, PV *key) {
    return get_state_for_key(self, "extraalphadata", key);
}

PV *bdl_get_sortdataschema(PV *self) {
    return pv_get(self, "sortdataschema");
}

void bdl_set_sortdataschema(PV *self, PV *ss) {
    pv_set(self, "sortdataschema", or_undef(ss));
}

void bdl_set_sortdata(PV *self, PV *key, PV *sd) {
    if (!pv_defined(key)) {
        return;
    }
    PV *h = hvivs(self, "sortdata", "DataList.pm:1699");
    pv_setn(h, pv_s(key), pv_len(key), or_undef(sd));
}

PV *bdl_get_sortdata_for_key(PV *self, PV *key) {
    if (!pv_defined(key)) {
        return pv_undef();
    }
    return hget(pv_get(self, "sortdata"), key, "DataList.pm:1712");
}

void bdl_set_sortinitdata_for_key(PV *self, PV *key, PV *init) {
    if (!pv_defined(key)) {
        return;
    }
    PV *h = hvivs(self, "sortinitdata", "DataList.pm:1725");
    PV *v = pv_hash();
    pv_set(v, "init", or_undef(init));
    pv_setn(h, pv_s(key), pv_len(key), v);
}

void bdl_set_sortinitdata(PV *self, PV *sid) {
    pv_set(self, "sortinitdata", or_undef(sid));
}

PV *bdl_get_sortinit_for_key(PV *self, PV *key) {
    if (!pv_defined(key)) {
        return pv_undef();
    }
    PV *k = hget(pv_get(self, "sortinitdata"), key, "DataList.pm:1750");
    return hgets(k, "init", "DataList.pm:1750");
}

void bdl_set_sortingtemplate(PV *self, PV *sortingtemplate) {
    pv_set(self, "sortingtemplate", or_undef(sortingtemplate));
}

PV *bdl_get_sortingtemplate(PV *self) {
    return pv_get(self, "sortingtemplate");
}

void bdl_add_filter(PV *self, PV *filter) {
    PV *filters = pv_get(self, "filters");
    if (!pv_is_array(filters)) {
        filters = pv_array();
        pv_set(self, "filters", filters);
    }
    pv_push(filters, or_undef(filter));
}

PV *bdl_get_filters(PV *self) {
    return pv_get(self, "filters");
}

/* ---- instantiate_entry: the substitutions of the <BDS>...</BDS> placeholders ----
 * Every pattern Biber uses here is a fixed text (the interpolated ids are base-62 and the field and part names are words),
 * so the substitutions are written out; the replacement texts are inserted as they are, as Perl's interpolated $str is. */

/* The length of the \s character (Perl's Unicode \s) starting at s[i], or 0. */
static size_t ws_at(const unsigned char *s, size_t n, size_t i) {
    if (i >= n) {
        return 0;
    }
    unsigned char c = s[i];
    if (c == ' ' || (c >= 0x09 && c <= 0x0D)) {
        return 1;
    }
    if (c == 0xC2 && i + 1 < n && (s[i + 1] == 0x85 || s[i + 1] == 0xA0)) {
        return 2; /* U+0085, U+00A0 */
    }
    if (i + 2 >= n) {
        return 0;
    }
    unsigned char c1 = s[i + 1];
    unsigned char c2 = s[i + 2];
    if (c == 0xE1 && c1 == 0x9A && c2 == 0x80) {
        return 3; /* U+1680 */
    }
    if (c == 0xE2 && c1 == 0x80 && ((c2 >= 0x80 && c2 <= 0x8A) || c2 == 0xA8 || c2 == 0xA9 || c2 == 0xAF)) {
        return 3; /* U+2000..U+200A, U+2028, U+2029, U+202F */
    }
    if (c == 0xE2 && c1 == 0x81 && c2 == 0x9F) {
        return 3; /* U+205F */
    }
    if (c == 0xE3 && c1 == 0x80 && c2 == 0x80) {
        return 3; /* U+3000 */
    }
    return 0;
}

/* The length of the \s character ending just before s[i] (no earlier than `limit`), or 0. Lead bytes of UTF-8 are never
 * continuation bytes, so looking back 1, 2 or 3 bytes for a lead byte is unambiguous. */
static size_t ws_before(const unsigned char *s, size_t n, size_t limit, size_t i) {
    for (size_t len = 1; len <= 3; ++len) {
        if (i < limit + len) {
            return 0;
        }
        size_t start = i - len;
        if (ws_at(s, n, start) == len) {
            return len;
        }
    }
    return 0;
}

/* $s =~ s|(\s+)?LIT,?|REP|g over one or two literal alternatives of the same length (LIT1|LIT2). `lead_ws`: the pattern
 * begins with \s+ (required); `comma`: it ends with ,? */
static PV *subst_literals(PV *subject, const char *lit1, const char *lit2, const char *rep, size_t rep_length, bool lead_ws,
                          bool comma) {
    const unsigned char *s = (const unsigned char *)pv_s(subject);
    size_t n = pv_len(subject);
    size_t lit_length = strlen(lit1);
    if (lit2 != NULL && strlen(lit2) != lit_length) {
        pl_die("DataList.pm", "internal error: alternatives of different lengths");
    }
    BStr out = {0};
    size_t copied = 0;   /* bytes of s copied to out */
    size_t last_end = 0; /* end of the previous match: no match starts before it */
    size_t i = 0;
    bool changed = false;
    while (i + lit_length <= n) {
        const void *found = memchr(s + i, lit1[0], n - i);
        if (found == NULL) {
            break;
        }
        size_t q = (size_t)((const unsigned char *)found - s);
        if (q + lit_length > n) {
            break;
        }
        bool hit = memcmp(s + q, lit1, lit_length) == 0;
        if (!hit && lit2 != NULL) {
            hit = memcmp(s + q, lit2, lit_length) == 0;
        }
        if (!hit) {
            i = q + 1;
            continue;
        }
        size_t start = q;
        if (lead_ws) {
            /* The leftmost match starts at the beginning of the white space run just before the literal. */
            while (true) {
                size_t len = ws_before(s, n, last_end, start);
                if (len == 0) {
                    break;
                }
                start -= len;
            }
            if (start == q) {
                i = q + 1;
                continue;
            }
        }
        size_t end = q + lit_length;
        if (comma && end < n && s[end] == ',') {
            end += 1;
        }
        bstr_add(&out, (const char *)s + copied, start - copied);
        bstr_add(&out, rep, rep_length);
        copied = end;
        last_end = end;
        i = end;
        changed = true;
    }
    if (!changed) {
        bstr_free(&out);
        return subject;
    }
    bstr_add(&out, (const char *)s + copied, n - copied);
    PV *result = pv_strn(bstr_cstr(&out), out.length);
    bstr_free(&out);
    return result;
}

static PV *subst_lit(PV *subject, PV *literal, PV *rep, bool lead_ws, bool comma) {
    const char *r = "";
    size_t rn = 0;
    if (rep != NULL) {
        r = pv_s(rep);
        rn = pv_len(rep);
    }
    if (pv_len(literal) == 0) {
        return subject;
    }
    return subst_literals(subject, pv_s(literal), NULL, r, rn, lead_ws, comma);
}

/* s|,(?:\n\s+)?\}\}|}}|gxms */
static PV *clean_dangling_commas(PV *subject) {
    const unsigned char *s = (const unsigned char *)pv_s(subject);
    size_t n = pv_len(subject);
    BStr out = {0};
    size_t copied = 0;
    size_t i = 0;
    bool changed = false;
    while (i < n) {
        if (s[i] != ',') {
            i += 1;
            continue;
        }
        size_t end = 0;
        if (i + 1 < n && s[i + 1] == '\n') {
            size_t j = i + 2;
            while (true) {
                size_t len = ws_at(s, n, j);
                if (len == 0) {
                    break;
                }
                j += len;
            }
            /* \s+ is greedy and backing off leaves white space before }}, so only the full run can match */
            if (j > i + 2 && j + 1 < n && s[j] == '}' && s[j + 1] == '}') {
                end = j + 2;
            }
        }
        if (end == 0 && i + 2 < n && s[i + 1] == '}' && s[i + 2] == '}') {
            end = i + 3;
        }
        if (end == 0) {
            i += 1;
            continue;
        }
        bstr_add(&out, (const char *)s + copied, i - copied);
        bstr_adds(&out, "}}");
        copied = end;
        i = end;
        changed = true;
    }
    if (!changed) {
        bstr_free(&out);
        return subject;
    }
    bstr_add(&out, (const char *)s + copied, n - copied);
    PV *result = pv_strn(bstr_cstr(&out), out.length);
    bstr_free(&out);
    return result;
}

/* s|^\s+<BDS>[^<]+</BDS>\n||gxms */
static PV *clean_placeholder_lines(PV *subject) {
    const unsigned char *s = (const unsigned char *)pv_s(subject);
    size_t n = pv_len(subject);
    BStr out = {0};
    size_t copied = 0;
    size_t p = 0;
    bool changed = false;
    while (p < n) {
        bool line_start = p == 0 || s[p - 1] == '\n';
        if (!line_start) {
            const void *nl = memchr(s + p, '\n', n - p);
            if (nl == NULL) {
                break;
            }
            p = (size_t)((const unsigned char *)nl - s) + 1;
            continue;
        }
        size_t j = p;
        while (true) {
            size_t len = ws_at(s, n, j);
            if (len == 0) {
                break;
            }
            j += len;
        }
        size_t end = 0;
        if (j > p && j + 5 <= n && memcmp(s + j, "<BDS>", 5) == 0) {
            size_t k = j + 5;
            size_t m = k;
            while (m < n && s[m] != '<') {
                m += 1;
            }
            if (m > k && m + 7 <= n && memcmp(s + m, "</BDS>\n", 7) == 0) {
                end = m + 7;
            }
        }
        if (end == 0) {
            /* every line start inside this white space run shares its end, so fails the same way */
            if (j > p) {
                p = j;
            } else {
                p += 1;
            }
            continue;
        }
        bstr_add(&out, (const char *)s + copied, p - copied);
        copied = end;
        p = end;
        changed = true;
    }
    if (!changed) {
        bstr_free(&out);
        return subject;
    }
    bstr_add(&out, (const char *)s + copied, n - copied);
    PV *result = pv_strn(bstr_cstr(&out), out.length);
    bstr_free(&out);
    return result;
}

/* "<BDS>" . $text . "</BDS>" */
static PV *bds(const char *a, PV *b, const char *c) {
    BStr t = {0};
    bstr_adds(&t, "<BDS>");
    bstr_adds(&t, a);
    if (b != NULL) {
        bstr_add(&t, pv_s(b), pv_len(b));
    }
    bstr_adds(&t, c);
    bstr_adds(&t, "</BDS>");
    PV *out = pv_strn(bstr_cstr(&t), t.length);
    bstr_free(&t);
    return out;
}

static PV *cat3(const char *a, PV *b, const char *c) {
    BStr t = {0};
    bstr_adds(&t, a);
    if (b != NULL) {
        bstr_add(&t, pv_s(b), pv_len(b));
    }
    bstr_adds(&t, c);
    PV *out = pv_strn(bstr_cstr(&t), t.length);
    bstr_free(&t);
    return out;
}

/* \strng{FIELD}{E} or \field{FIELD}{E} */
static PV *macro2(const char *macro, PV *field_prefix, const char *field, PV *value) {
    BStr t = {0};
    bstr_adds(&t, "\\");
    bstr_adds(&t, macro);
    bstr_adds(&t, "{");
    if (field_prefix != NULL) {
        bstr_add(&t, pv_s(field_prefix), pv_len(field_prefix));
    }
    bstr_adds(&t, field);
    bstr_adds(&t, "}{");
    bstr_add(&t, pv_s(value), pv_len(value));
    bstr_adds(&t, "}");
    PV *out = pv_strn(bstr_cstr(&t), t.length);
    bstr_free(&t);
    return out;
}

/* $nl->names->@* and $n->get_nameparts (keys of the nameparts hash: Perl's order is random, and each substitution here
 * touches only its own placeholder, so the order does not matter) */
static PV *nameparts_of(PV *n) {
    PV *parts = pv_get(n, "nameparts");
    if (!pv_is_hash(parts)) {
        return pv_array();
    }
    return pv_keys(parts);
}

PV *bdl_instantiate_entry(PV *self, PV *section, PV *entry, PV *key, PV *format) {
    PV *be = bsec_bibentry(section, key);
    if (!pv_defined(be)) {
        /* my $bee = $be->get_field('entrytype') comes before the test of $be */
        pl_die("DataList.pm:1816", "Can't call method \"get_field\" on an undefined value");
    }

    /* Perl's $entry is a reference, so it is always true when given */
    if (!pv_defined(entry)) {
        return K("");
    }

    PV *dmh = bcfg_get_dm_helpers();
    PV *namelists = pv_get(dmh, "namelists");
    PV *namelistsall = pv_get(dmh, "namelistsall");

    PV *fmt = format;
    if (!pv_defined(fmt)) {
        fmt = K("bbl");
    }

    PV *es = entry;

    if (pv_eq(fmt, "bblxml")) {
        pl_not_implemented("Biber's .bblxml output");
    }

    if (pv_eq(fmt, "bbl")) {
        /* entryset */
        PV *eset = bdl_get_entryfield(self, key, K("entryset"));
        if (pv_true(eset)) {
            PV *str = cat3("\\set{", pl_join(",", eset), "}");
            es = subst_lit(es, K("<BDS>ENTRYSET</BDS>"), str, false, false);
        }

        if (pv_true(bdl_get_entryfield(self, key, K("uniqueprimaryauthor")))) {
            es = subst_lit(es, K("<BDS>UNIQUEPRIMARYAUTHOR</BDS>"), K("\\true{uniqueprimaryauthor}"), false, false);
        }
        if (pv_true(bdl_get_entryfield(self, key, K("uniquework")))) {
            es = subst_lit(es, K("<BDS>UNIQUEWORK</BDS>"), K("\\true{uniquework}"), false, false);
        }
        if (pv_true(bdl_get_entryfield(self, key, K("uniquebaretitle")))) {
            es = subst_lit(es, K("<BDS>UNIQUEBARETITLE</BDS>"), K("\\true{uniquebaretitle}"), false, false);
        }
        if (pv_true(bdl_get_entryfield(self, key, K("uniquetitle")))) {
            es = subst_lit(es, K("<BDS>UNIQUETITLE</BDS>"), K("\\true{uniquetitle}"), false, false);
        }

        PV *e = bdl_get_extraalphadata_for_key(self, key);
        if (pv_true(e)) {
            es = subst_lit(es, K("<BDS>EXTRAALPHA</BDS>"), macro2("field", NULL, "extraalpha", e), false, false);
        }
        e = bdl_get_labelalphadata_for_key(self, key);
        if (pv_true(e)) {
            es = subst_lit(es, K("<BDS>LABELALPHA</BDS>"), macro2("field", NULL, "labelalpha", e), false, false);
        }

        /* uniquelist */
        for (size_t i = 0; i < pv_count(namelists); ++i) {
            PV *nl = bent_get_field(be, pv_at(namelists, i));
            if (!pv_true(nl)) {
                continue;
            }
            PV *nlid = pv_get(nl, "id");
            PV *ul = bdl_get_uniquelist(self, nlid);
            if (pv_defined(ul)) {
                es = subst_lit(es, bds("UL-", nlid, ""), cat3("ul=", ul, ""), false, false);
            } else {
                es = subst_lit(es, bds("UL-", nlid, ""), NULL, false, true);
            }
        }

        /* uniquename */
        for (size_t i = 0; i < pv_count(namelists); ++i) {
            PV *nl = bent_get_field(be, pv_at(namelists, i));
            if (!pv_true(nl)) {
                continue;
            }
            PV *nlid = pv_get(nl, "id");
            PV *names = pv_get(nl, "namelist");
            for (size_t j = 0; j < pv_count(names); ++j) {
                PV *n = pv_at(names, j);
                PV *nid = pv_get(n, "id");
                PV *parts = nameparts_of(n);
                PV *uns = bdl_get_unsummary(self, nlid, nid);
                if (pv_defined(uns)) {
                    es = subst_lit(es, bds("UNS-", nid, ""), cat3("un=", uns, ""), false, false);
                    es = subst_lit(es, bds("UNP-", nid, ""), cat3("uniquepart=", bdl_get_unpart(self, nlid, nid), ""), false,
                                   false);
                    for (size_t k = 0; k < pv_count(parts); ++k) {
                        PV *np = pv_at(parts, k);
                        PV *placeholder = bds("UNP-", np, pv_sprintf("-%s", pv_s(nid)));
                        if (pv_true(bdl_is_unbasepart(self, nlid, nid, np))) {
                            es = subst_lit(es, placeholder, NULL, true, true);
                        } else {
                            PV *str = cat3(pv_sprintf("%sun=", pv_s(np)), bdl_get_unparts(self, nlid, nid, np), "");
                            es = subst_lit(es, placeholder, str, false, false);
                        }
                    }
                } else {
                    PV *l1 = bds("UNS-", nid, "");
                    PV *l2 = bds("UNP-", nid, "");
                    es = subst_literals(es, pv_s(l1), pv_s(l2), "", 0, false, true);
                    for (size_t k = 0; k < pv_count(parts); ++k) {
                        PV *np = pv_at(parts, k);
                        es = subst_lit(es, bds("UNP-", np, pv_sprintf("-%s", pv_s(nid))), NULL, true, true);
                    }
                }
            }
        }

        e = bdl_get_extratitleyeardata_for_key(self, key);
        if (pv_true(e)) {
            es = subst_lit(es, K("<BDS>EXTRATITLEYEAR</BDS>"), macro2("field", NULL, "extratitleyear", e), false, false);
        }
        e = bdl_get_extratitledata_for_key(self, key);
        if (pv_true(e)) {
            es = subst_lit(es, K("<BDS>EXTRATITLE</BDS>"), macro2("field", NULL, "extratitle", e), false, false);
        }

        /* per-namelist bibnamehash and namehash */
        static const char *const pernl[][2] = {
            {"bibnamehash", "BIBNAMEHASH"},
            {"namehash", "NAMEHASH"},
            {"fullhash", "FULLHASH"},
            {"fullhashraw", "FULLHASHRAW"},
        };
        for (size_t i = 0; i < pv_count(namelists); ++i) {
            PV *namefield = pv_at(namelists, i);
            for (size_t w = 0; w < sizeof pernl / sizeof pernl[0]; ++w) {
                PV *f = cat3("", namefield, pernl[w][0]);
                e = bdl_get_entryfield(self, key, f);
                if (pv_true(e)) {
                    PV *str = macro2("strng", namefield, pernl[w][0], e);
                    es = subst_lit(es, bds("", namefield, pernl[w][1]), str, false, false);
                }
            }
        }

        static const char *const whole[][2] = {
            {"fullhash", "<BDS>FULLHASH</BDS>"},
            {"fullhashraw", "<BDS>FULLHASHRAW</BDS>"},
            {"bibnamehash", "<BDS>BIBNAMEHASH</BDS>"},
            {"namehash", "<BDS>NAMEHASH</BDS>"},
        };
        for (size_t w = 0; w < sizeof whole / sizeof whole[0]; ++w) {
            e = bdl_get_entryfield(self, key, pv_str(whole[w][0]));
            if (pv_true(e)) {
                es = subst_lit(es, pv_str(whole[w][1]), macro2("strng", NULL, whole[w][0], e), false, false);
            }
        }

        /* per-namehash */
        for (size_t i = 0; i < pv_count(namelistsall); ++i) {
            PV *nl = bent_get_field(be, pv_at(namelistsall, i));
            if (!pv_true(nl)) {
                continue;
            }
            PV *names = pv_get(nl, "namelist");
            for (size_t j = 0; j < pv_count(names); ++j) {
                PV *nid = pv_get(pv_at(names, j), "id");
                PV *h = bdl_get_namehash(self, pv_get(nl, "id"), nid);
                if (pv_true(h)) {
                    es = subst_lit(es, bds("", nid, "-PERNAMEHASH"), cat3("hash=", h, ""), false, false);
                } else {
                    es = subst_lit(es, bds("", nid, "-PERNAMEHASH"), NULL, false, true);
                }
            }
        }

        e = bdl_get_extranamedata_for_key(self, key);
        if (pv_true(e)) {
            es = subst_lit(es, K("<BDS>EXTRANAME</BDS>"), macro2("field", NULL, "extraname", e), false, false);
        }
        e = bdl_get_extradatedata_for_key(self, key);
        if (pv_true(e)) {
            es = subst_lit(es, K("<BDS>EXTRADATE</BDS>"), macro2("field", NULL, "extradate", e), false, false);
        }

        /* sortinit + sortinithash */
        PV *sinit = bdl_get_sortinit_for_key(self, key);
        if (pv_defined(sinit)) {
            es = subst_lit(es, K("<BDS>SORTINIT</BDS>"), macro2("field", NULL, "sortinit", sinit), false, false);
            PV *view = pl_ucollate_view_sort_key(pv_get(self, "sortinitcollator"), sinit);
            PV *sinithash = pl_md5_hex(view);
            es = subst_lit(es, K("<BDS>SORTINITHASH</BDS>"), macro2("field", NULL, "sortinithash", sinithash), false, false);
        }

        PV *pn = bdl_get_labelprefix(self);
        if (pv_true(pn)) {
            es = subst_lit(es, K("<BDS>LABELPREFIX</BDS>"), macro2("field", NULL, "labelprefix", pn), false, false);
        }

        if (pv_true(bdl_get_entryfield(self, key, K("singletitle")))) {
            es = subst_lit(es, K("<BDS>SINGLETITLE</BDS>"), K("\\true{singletitle}"), false, false);
        }
    }

    /* Clean up dangling commas */
    es = clean_dangling_commas(es);

    /* Clean up generic metadata which was not replaced */
    es = clean_placeholder_lines(es);

    return es;
}

PV *bdl_namelist_differs_index(PV *self, PV *list) {
    long long index = -1; /* undef */
    long long last = (long long)pv_count(list) - 1;
    PV *c = hgets(pv_get(self, "state"), "uniquelistcount", "DataList.pm:2255");
    PV *g = hgets(c, "global", "DataList.pm:2255");
    PV *final = path_hash(hgets(g, "final", "DataList.pm:2255"), "DataList.pm:2255");
    /* Perl: hash order. The result is the largest index over all lists, so the order does not matter. */
    size_t nkeys = pv_keys_count(final);
    for (size_t k = 0; k < nkeys; ++k) {
        PV *l_s = pv_strn(pv_key_at(final, k), final->u.hash.pairs[k].key_length);
        PV *l = split_sep(l_s);
        if (compare_rec(list, l, 0)) {
            continue; /* Ignore identical lists */
        }
        for (long long i = 0; i <= last; ++i) {
            PV *a = pv_at(list, (size_t)i);
            PV *b = pv_at(l, (size_t)i);
            if (pv_defined(a) && pv_defined(b) && pl_eq(a, b)) {
                if (index < 0 || i > index) {
                    index = i;
                }
            } else {
                break;
            }
        }
    }
    if (index >= 0) {
        if (index == last) { /* There is another list which is a superset, return last index */
            return pv_int(index);
        }
        return pv_int(index + 1); /* Differs with some list, return index of where difference begins */
    }
    return pv_undef();
}

PV *bdl_namelist_differs_nth(PV *self, PV *list, PV *n, PV *ul, PV *labelyear) {
    long long nn = pv_iv(n);
    PV *c = hgets(pv_get(self, "state"), "uniquelistcount", "DataList.pm:2309");
    PV *g = hgets(c, "global", "DataList.pm:2309");
    PV *unames = hgets(g, "final", "DataList.pm:2309");
    /* uniquelist=minyear should only disambiguate from entries with the same labelyear */
    if (pv_eq(ul, "minyear")) {
        unames = hget(unames, labelyear, "DataList.pm:2311");
    }
    PV *hash = path_hash(unames, "DataList.pm:2314");
    long long list_last = (long long)pv_count(list) - 1;
    /* Perl: hash order. The answer is whether any list qualifies, so the order does not matter. */
    size_t nkeys = pv_keys_count(hash);
    for (size_t k = 0; k < nkeys; ++k) {
        PV *l = split_sep(pv_strn(pv_key_at(hash, k), hash->u.hash.pairs[k].key_length));
        /* If list is shorter than the list we are checking, it's irrelevant */
        if ((long long)pv_count(l) - 1 < list_last) {
            continue;
        }
        /* If list matches at $n, it's irrelevant ($list_one[$n-1]: a negative index counts from the end) */
        PV *a = pv_undef();
        PV *b = pv_undef();
        long long at = nn - 1;
        if (at >= 0) {
            a = pv_at(list, (size_t)at);
            b = pv_at(l, (size_t)at);
        } else {
            long long from_end_a = (long long)pv_count(list) + at;
            long long from_end_b = (long long)pv_count(l) + at;
            if (from_end_a >= 0) {
                a = pv_at(list, (size_t)from_end_a);
            }
            if (from_end_b >= 0) {
                b = pv_at(l, (size_t)from_end_b);
            }
        }
        if (pl_eq(a, b)) {
            continue;
        }
        /* If list doesn't match up to $n - 1, it's irrelevant: [@list_one[0 .. $n-2]] against [@l[0 .. $n-2]] */
        bool same = true;
        for (long long i = 0; i <= nn - 2; ++i) {
            PV *x = pv_at(list, (size_t)i);
            PV *y = pv_at(l, (size_t)i);
            if (!compare_rec(x, y, 0)) {
                same = false;
                break;
            }
        }
        if (!same) {
            continue;
        }
        return K("1");
    }
    return K("0");
}
