/* nutex-biber, a C port of Biber 2.21 for NuTeX: Artistic License 2.0 (LICENSE), with the notices in NOTICE.
 * Ported from Biber 2.21's lib/Biber/Section.pm, lib/Biber/Sections.pm and lib/Biber/DataLists.pm. */
/* Biber::Section (Biber 2.21, lib/Biber/Section.pm), Biber::Sections (lib/Biber/Sections.pm) and Biber::DataLists
 * (lib/Biber/DataLists.pm), ported over PVs. See biber_section.h.
 *
 * The arrays (citekeys, orig_order_citekeys, undef_citekeys, the members of dynamic sets, datasources, lists) keep Biber's
 * order exactly: they decide the order of the output.
 *
 * Perl hash order: get_set_children, get_set_parents, get_citekey_aliases and dynamic_set_keys return `keys` of hashes, whose
 * order is random in Biber; here it is the order the keys were set. get_static_citekeys only filters with dynamic_set_keys,
 * so its order is the citekeys' order either way. Biber::Sections::get_sections sorts by number. DataLists'
 * get_lists_by_attrs iterates over its attributes in hash order but only to test them all.
 *
 * Section.pm and Sections.pm have no `no autovivification`; where a read of a nested hash would create an empty hash in Perl
 * (get_set_pc, has_everykey after del_everykeys, ...) no result differs, so the port creates nothing. */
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

static PV *valued(PV *v) {
    if (v == NULL) {
        return pv_undef();
    }
    return v;
}

/* $self->{$name}, made a hash when it is not one (autovivification on store). */
static PV *viv_hash(PV *hash, const char *name) {
    PV *next = pv_get(hash, name);
    if (!pv_is_hash(next)) {
        next = pv_hash();
        pv_set(hash, name, next);
    }
    return next;
}

static PV *viv_hash_key(PV *hash, const PV *key) {
    PV *next = hget(hash, key);
    if (!pv_is_hash(next)) {
        next = pv_hash();
        hset(hash, key, next);
    }
    return next;
}

/* $self->{$name}, made an array when it is not one (push $self->{$name}->@*). */
static PV *viv_array(PV *hash, const char *name) {
    PV *next = pv_get(hash, name);
    if (!pv_is_array(next)) {
        next = pv_array();
        pv_set(hash, name, next);
    }
    return next;
}

void bsec_init_globals(void) {
}

/* ---- Biber::Section ---- */

PV *bsec_new(PV *params) {
    PV *self = pv_hash();
    for (size_t i = 0; i < pv_keys_count(params); i++) {
        pv_set(self, pv_key_at(params, i), pv_value_at(params, i));
    }
    pv_bless(self, "Biber::Section");
    pv_set(self, "bibentries", bents_new());
    pv_set(self, "namepartlengths", pv_hash());
    pv_set(self, "keytorelclone", pv_hash());
    pv_set(self, "relclonetokey", pv_hash());
    pv_set(self, "relkeys", pv_hash());
    pv_set(self, "allkeys", K("0"));
    pv_set(self, "allkeysnocite", K("0"));
    pv_set(self, "citekeys", pv_array());
    pv_set(self, "citekeys_h", pv_hash());  /* For faster hash-based lookup of individual keys */
    pv_set(self, "labelcache_l", pv_hash());
    pv_set(self, "everykey", pv_hash());
    pv_set(self, "everykey_lc", pv_hash());
    pv_set(self, "bcfkeycache", pv_hash());
    pv_set(self, "labelcache_v", pv_hash());
    pv_set(self, "dkeys", pv_hash());
    pv_set(self, "keytods", pv_hash());
    pv_set(self, "orig_order_citekeys", pv_array());
    pv_set(self, "undef_citekeys", pv_array());
    pv_set(self, "cite_citekeys", pv_hash());
    pv_set(self, "nocite_citekeys", pv_hash());
    pv_set(self, "citekey_alias", pv_hash());
    pv_set(self, "static_keys", pv_hash());
    pv_set(self, "state", pv_hash());
    pv_set(self, "seenkeys", pv_hash());
    pv_set(self, "citecount", pv_hash());
    return self;
}

void bsec_set_citecount(PV *self, PV *key, PV *count) {
    hset(viv_hash(self, "citecount"), key, valued(count));
}

PV *bsec_get_citecount(PV *self, PV *key) {
    PV *count = hget(pv_get(self, "citecount"), key);
    if (pv_true(count)) {
        return count;
    }
    return K("-1");
}

PV *bsec_get_seenkey(PV *self, PV *key) {
    return hget(pv_get(self, "seenkeys"), key);
}

void bsec_incr_seenkey(PV *self, PV *key) {
    PV *seen = viv_hash(self, "seenkeys");
    /* ++ on undef or a string: Perl's numeric increment (Biber only stores counts here) */
    hset(seen, key, pv_int(pv_iv(hget(seen, key)) + 1));
}

void bsec_set_seenkey(PV *self, PV *key, PV *c) {
    hset(viv_hash(self, "seenkeys"), key, valued(c));
}

void bsec_reset_caches(PV *self) {
    pv_set(self, "labelcache_l", pv_hash());
    pv_set(self, "labelcache_v", pv_hash());
    pv_set(self, "bcfkeycache", pv_hash());
}

void bsec_set_np_length(PV *self, PV *np, PV *len) {
    if (!pv_defined(len)) {
        return;
    }
    PV *lengths = viv_hash(self, "namepartlengths");
    PV *current = hget(lengths, np);
    double current_value = 0;
    if (pv_defined(current)) {
        current_value = pv_num(current);
    }
    if (pv_num(len) > current_value) {
        hset(lengths, np, len);
    }
}

PV *bsec_get_np_length(PV *self, PV *np) {
    PV *v = hget(pv_get(self, "namepartlengths"), np);
    if (pv_defined(v)) {
        return v;
    }
    return K("0");
}

void bsec_set_set_pc(PV *self, PV *parent, PV *child) {
    PV *pc = pv_vivify(self, "state", "set", "pc", NULL);
    hset(viv_hash_key(pc, parent), child, K("1"));
}

void bsec_set_set_cp(PV *self, PV *child, PV *parent) {
    PV *cp = pv_vivify(self, "state", "set", "cp", NULL);
    hset(viv_hash_key(cp, child), parent, K("1"));
}

static PV *set_relation(PV *self, const char *direction) {
    return pv_get(pv_get(pv_get(self, "state"), "set"), direction);
}

PV *bsec_get_set_pc(PV *self, PV *parent, PV *child) {
    return perl_bool(hexists(hget(set_relation(self, "pc"), parent), child));
}

PV *bsec_get_set_cp(PV *self, PV *child, PV *parent) {
    return perl_bool(hexists(hget(set_relation(self, "cp"), child), parent));
}

PV *bsec_get_set_children(PV *self, PV *parent) {
    PV *pc = set_relation(self, "pc");
    if (hexists(pc, parent)) {
        return pv_keys(hget(pc, parent));  /* Perl: hash order */
    }
    return pv_array();
}

PV *bsec_get_set_parents(PV *self, PV *child) {
    PV *cp = set_relation(self, "cp");
    if (hexists(cp, child)) {
        return pv_keys(hget(cp, child));  /* Perl: hash order */
    }
    return pv_array();
}

void bsec_set_keytods(PV *self, PV *key, PV *ds) {
    hset(viv_hash(self, "keytods"), key, valued(ds));
}

PV *bsec_get_keytods(PV *self, PV *key) {
    return hget(pv_get(self, "keytods"), key);
}

PV *bsec_has_badcasekey(PV *self, PV *key) {
    PV *ckey = hget(pv_get(self, "everykey_lc"), pl_lc(key));
    if (!pv_true(ckey)) {
        return pv_undef();
    }
    if (!pl_eq(ckey, key)) {
        return ckey;
    }
    return pv_undef();
}

PV *bsec_is_specificcitekey(PV *self, PV *key) {
    return perl_bool(pv_defined(hget(pv_get(self, "cite_citekeys"), key)) ||
                     pv_defined(hget(pv_get(self, "nocite_citekeys"), key)));
}

void bsec_add_related(PV *self, PV *key) {
    hset(viv_hash(self, "relkeys"), key, K("1"));
}

PV *bsec_is_related(PV *self, PV *key) {
    return hget(pv_get(self, "relkeys"), key);
}

void bsec_keytorelclone(PV *self, PV *key, PV *clonekey) {
    hset(viv_hash(self, "keytorelclone"), key, valued(clonekey));
    hset(viv_hash(self, "relclonetokey"), clonekey, valued(key));
}

PV *bsec_get_keytorelclone(PV *self, PV *key) {
    return hget(pv_get(self, "keytorelclone"), key);
}

PV *bsec_get_relclonetokey(PV *self, PV *key) {
    return hget(pv_get(self, "relclonetokey"), key);
}

PV *bsec_has_keytorelclone(PV *self, PV *key) {
    return perl_bool(pv_defined(hget(pv_get(self, "keytorelclone"), key)));
}

PV *bsec_has_relclonetokey(PV *self, PV *key) {
    return perl_bool(pv_defined(hget(pv_get(self, "relclonetokey"), key)));
}

void bsec_add_cite(PV *self, PV *key) {
    hset(viv_hash(self, "cite_citekeys"), key, K("1"));
}

PV *bsec_is_cite(PV *self, PV *key) {
    return perl_bool(pv_defined(hget(pv_get(self, "cite_citekeys"), key)));
}

void bsec_add_nocite(PV *self, PV *key) {
    hset(viv_hash(self, "nocite_citekeys"), key, K("1"));
}

PV *bsec_is_nocite(PV *self, PV *key) {
    return perl_bool(pv_defined(hget(pv_get(self, "nocite_citekeys"), key)));
}

void bsec_add_everykey(PV *self, PV *key) {
    hset(viv_hash(self, "everykey"), key, K("1"));
    hset(viv_hash(self, "everykey_lc"), pl_lc(key), valued(key));
}

void bsec_del_everykeys(PV *self) {
    pv_set(self, "everykey", pv_undef());
    pv_set(self, "everykey_lc", pv_undef());
}

PV *bsec_has_everykey(PV *self, PV *key) {
    return perl_bool(pv_true(hget(pv_get(self, "everykey"), key)));
}

void bsec_set_allkeys_nocite(PV *self, PV *val) {
    pv_set(self, "allkeysnocite", valued(val));
}

void bsec_set_allkeys(PV *self, PV *val) {
    pv_set(self, "allkeys", valued(val));
}

PV *bsec_is_allkeys_nocite(PV *self) {
    return pv_get(self, "allkeysnocite");
}

PV *bsec_is_allkeys(PV *self) {
    return pv_get(self, "allkeys");
}

PV *bsec_bibentry(PV *self, PV *key) {
    PV *realkey = bsec_get_citekey_alias(self, key);
    if (pv_true(realkey)) {
        return bents_entry(bsec_bibentries(self), realkey);
    }
    return bents_entry(bsec_bibentries(self), key);
}

PV *bsec_bibentries(PV *self) {
    return pv_get(self, "bibentries");
}

void bsec_del_bibentries(PV *self) {
    pv_set(self, "bibentries", bents_new());
}

void bsec_set_citekeys(PV *self, PV *keys) {
    PV *h = viv_hash(self, "citekeys_h");
    for (size_t i = 0; i < pv_count(keys); i++) {
        hset(h, pv_at(keys, i), K("1"));
    }
    if (keys == NULL) {
        keys = pv_undef();
    }
    pv_set(self, "citekeys", keys);
}

void bsec_set_orig_order_citekeys(PV *self, PV *keys) {
    pv_set(self, "orig_order_citekeys", valued(keys));
}

PV *bsec_get_citekeys(PV *self) {
    return pv_array_copy(pv_get(self, "citekeys"));
}

PV *bsec_get_static_citekeys(PV *self) {
    return butil_reduce_array(pv_get(self, "citekeys"), bsec_dynamic_set_keys(self));
}

PV *bsec_has_cited_citekey(PV *self, PV *key) {
    return perl_bool(pv_true(hget(pv_get(self, "citekeys_h"), key)));
}

void bsec_add_undef_citekey(PV *self, PV *key) {
    pv_push(viv_array(self, "undef_citekeys"), valued(key));
}

PV *bsec_get_undef_citekeys(PV *self) {
    return pv_array_copy(pv_get(self, "undef_citekeys"));
}

PV *bsec_get_orig_order_citekeys(PV *self) {
    return pv_array_copy(pv_get(self, "orig_order_citekeys"));
}

PV *bsec_has_citekey(PV *self, PV *key) {
    PV *real = bsec_get_citekey_alias(self, key);
    if (!pv_true(real)) {
        real = key;
    }
    return perl_bool(pv_true(hget(pv_get(self, "citekeys_h"), real)));
}

/* [ grep {$_ ne $key} @$array ] */
static PV *without(const PV *array, const PV *key) {
    PV *kept = pv_array();
    for (size_t i = 0; i < pv_count(array); i++) {
        PV *item = pv_at(array, i);
        if (!pl_eq(item, (PV *)key)) {
            pv_push(kept, item);
        }
    }
    return kept;
}

void bsec_del_citekey(PV *self, PV *key) {
    if (!pv_true(bsec_has_citekey(self, key))) {
        return;
    }
    pv_set(self, "citekeys", without(pv_get(self, "citekeys"), key));
    pv_set(self, "orig_order_citekeys", without(pv_get(self, "orig_order_citekeys"), key));
    hdelete(pv_get(self, "citekeys_h"), key);
}

void bsec_del_citekeys(PV *self) {
    pv_set(self, "citekeys", pv_array());
    pv_set(self, "citekeys_h", pv_hash());
    pv_set(self, "orig_order_citekeys", pv_array());
}

void bsec_add_citekeys(PV *self, PV *keys) {
    for (size_t i = 0; i < pv_count(keys); i++) {
        PV *key = pv_at(keys, i);
        if (pv_true(bsec_has_citekey(self, key))) {
            continue;
        }
        hset(viv_hash(self, "citekeys_h"), key, K("1"));
        /* into the arrays themselves: set_citekeys and set_orig_order_citekeys keep the caller's arrays */
        pv_push(viv_array(self, "citekeys"), key);
        pv_push(viv_array(self, "orig_order_citekeys"), key);
    }
}

void bsec_set_citekey_alias(PV *self, PV *alias, PV *key) {
    hset(viv_hash(self, "citekey_alias"), alias, valued(key));
}

PV *bsec_get_citekey_alias(PV *self, PV *alias) {
    return hget(pv_get(self, "citekey_alias"), alias);
}

void bsec_del_citekey_alias(PV *self, PV *alias) {
    hdelete(pv_get(self, "citekey_alias"), alias);
}

PV *bsec_get_citekey_aliases(PV *self) {
    return pv_keys(pv_get(self, "citekey_alias"));  /* Perl: hash order */
}

void bsec_set_labelcache_v(PV *self, PV *field, PV *cache) {
    hset(viv_hash(self, "labelcache_v"), field, valued(cache));
}

PV *bsec_get_labelcache_v(PV *self, PV *field) {
    return hget(pv_get(self, "labelcache_v"), field);
}

void bsec_set_labelcache_l(PV *self, PV *field, PV *cache) {
    hset(viv_hash(self, "labelcache_l"), field, valued(cache));
}

PV *bsec_get_labelcache_l(PV *self, PV *field) {
    return hget(pv_get(self, "labelcache_l"), field);
}

PV *bsec_is_dynamic_set(PV *self, PV *dkey) {
    return perl_bool(pv_defined(hget(pv_get(self, "dkeys"), dkey)));
}

void bsec_set_dynamic_set(PV *self, PV *dkey, PV *members) {
    hset(viv_hash(self, "dkeys"), dkey, pv_array_copy(members));
}

PV *bsec_get_dynamic_set(PV *self, PV *dkey) {
    PV *set_members = hget(pv_get(self, "dkeys"), dkey);
    if (pv_true(set_members)) {
        return pv_array_copy(set_members);
    }
    return pv_array();
}

PV *bsec_dynamic_set_keys(PV *self) {
    return pv_keys(pv_get(self, "dkeys"));  /* Perl: hash order */
}

PV *bsec_has_dynamic_sets(PV *self) {
    return perl_bool(pv_defined(pv_get(self, "dkeys")));
}

void bsec_add_datasource(PV *self, PV *source) {
    pv_push(viv_array(self, "datasources"), valued(source));
}

void bsec_set_datasources(PV *self, PV *sources) {
    pv_set(self, "datasources", valued(sources));
}

PV *bsec_get_datasources(PV *self) {
    if (pv_exists(self, "datasources")) {
        return pv_get(self, "datasources");
    }
    return pv_undef();
}

PV *bsec_number(PV *self) {
    return pv_get(self, "number");
}

/* ---- Biber::Sections ---- */

PV *bsecs_new(void) {
    return pv_bless(pv_hash(), "Biber::Sections");
}

PV *bsecs_get_num_sections(PV *self) {
    return pv_int((long long)pv_keys_count(self));
}

PV *bsecs_get_section(PV *self, PV *number) {
    return hget(self, number);
}

static int compare_section_numbers(const PV *a, const PV *b, void *context) {
    (void)context;
    return pv_cmp_num(bsec_number((PV *)a), bsec_number((PV *)b), NULL);
}

PV *bsecs_get_sections(PV *self) {
    PV *sections = pv_array();
    for (size_t i = 0; i < pv_keys_count(self); i++) {
        pv_push(sections, pv_value_at(self, i));
    }
    pv_sort(sections, compare_section_numbers, NULL);
    return sections;
}

void bsecs_add_section(PV *self, PV *section) {
    hset(self, bsec_number(section), section);
}

void bsecs_delete_section(PV *self, PV *section) {
    hdelete(self, bsec_number(section));
}

/* ---- Biber::DataLists ---- */

PV *bdls_new(void) {
    return pv_bless(pv_hash(), "Biber::DataLists");
}

void bdls_add_list(PV *self, PV *list) {
    pv_push(viv_array(self, "lists"), valued(list));
}

PV *bdls_get_lists(PV *self) {
    return pv_get(self, "lists");
}

/* $list->get_section etc.: Biber::DataList's accessors read $self->{<attribute>}. */
static PV *list_attribute(PV *list, const char *attribute) {
    return pv_get(list, attribute);
}

PV *bdls_get_lists_for_section(PV *self, PV *section) {
    PV *lists = pv_array();
    PV *all = pv_get(self, "lists");
    for (size_t i = 0; i < pv_count(all); i++) {
        PV *list = pv_at(all, i);
        if (pv_num(list_attribute(list, "section")) == pv_num(section)) {
            pv_push(lists, list);
        }
    }
    return lists;
}

PV *bdls_get_lists_by_attrs(PV *self, PV *attrs) {
    PV *lists = pv_undef();
    PV *all = pv_get(self, "lists");
    for (size_t i = 0; i < pv_count(all); i++) {
        PV *list = pv_at(all, i);
        bool matches = true;
        /* keys %attrs: Perl hash order, but every attribute must match */
        for (size_t j = 0; j < pv_keys_count(attrs); j++) {
            const char *attr = pv_key_at(attrs, j);
            if (!pl_eq(pv_value_at(attrs, j), list_attribute(list, attr))) {
                matches = false;
                break;
            }
        }
        if (!matches) {
            continue;
        }
        if (!pv_is_array(lists)) {
            lists = pv_array();
        }
        pv_push(lists, list);
    }
    return lists;
}

PV *bdls_get_list(PV *self, PV *name, PV *section, PV *type) {
    PV *all = pv_get(self, "lists");
    for (size_t i = 0; i < pv_count(all); i++) {
        PV *list = pv_at(all, i);
        if (pv_defined(section) && !pl_eq(list_attribute(list, "section"), section)) {
            continue;
        }
        if (pv_true(type) && !pl_eq(list_attribute(list, "type"), type)) {
            continue;
        }
        if (pl_eq(list_attribute(list, "name"), name)) {
            return list;
        }
    }
    return pv_undef();
}

PV *bdls_has_lists_of_type_for_section(PV *self, PV *section, PV *type) {
    PV *all = pv_get(self, "lists");
    for (size_t i = 0; i < pv_count(all); i++) {
        PV *list = pv_at(all, i);
        if (pl_eq(list_attribute(list, "type"), type) && pv_num(list_attribute(list, "section")) == pv_num(section)) {
            return K("1");
        }
    }
    return K("0");
}
