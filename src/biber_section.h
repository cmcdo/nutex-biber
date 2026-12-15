/* nutex-biber, a C port of Biber 2.21 for NuTeX: Artistic License 2.0 (LICENSE), with the notices in NOTICE.
 * Ported from Biber 2.21's lib/Biber/Section.pm, lib/Biber/Sections.pm and lib/Biber/DataLists.pm. */
/* Biber::Section (Biber/Section.pm), Biber::Sections (Biber/Sections.pm) and Biber::DataLists (Biber/DataLists.pm), ported to
 * C over PVs (biber_section.c).
 *
 * A section is a PV hash blessed "Biber::Section" with Biber's keys (number, bibentries, citekeys, citekeys_h,
 * orig_order_citekeys, undef_citekeys, everykey, everykey_lc, keytods, dkeys, citekey_alias, ...). Arrays keep Biber's order.
 * Biber::Sections is a PV hash blessed "Biber::Sections" from section number to section. Biber::DataLists is a PV hash blessed
 * "Biber::DataLists" with an array `lists` of Biber::DataList objects.
 *
 * Every function takes NULL as undef. Lists are returned as PV arrays (new arrays unless said otherwise). Functions returning
 * void are those whose Perl return value is never used. */
#ifndef NUTEX_TEX_BIBER_SECTION_H
#define NUTEX_TEX_BIBER_SECTION_H

#include "biber_pv.h"

/* Section.pm, Sections.pm and DataLists.pm have no package variables; present so that every module has its init (does
 * nothing). */
void bsec_init_globals(void);

/* ---- Biber::Section ---- */
/* Biber::Section::new: `params` a hash of the named arguments (number => ..) */
PV *bsec_new(PV *params);
/* Biber::Section::set_citecount */
void bsec_set_citecount(PV *self, PV *key, PV *count);
/* Biber::Section::get_citecount (-1 when false) */
PV *bsec_get_citecount(PV *self, PV *key);
/* Biber::Section::get_seenkey */
PV *bsec_get_seenkey(PV *self, PV *key);
/* Biber::Section::incr_seenkey */
void bsec_incr_seenkey(PV *self, PV *key);
/* Biber::Section::set_seenkey */
void bsec_set_seenkey(PV *self, PV *key, PV *c);
/* Biber::Section::reset_caches */
void bsec_reset_caches(PV *self);
/* Biber::Section::set_np_length */
void bsec_set_np_length(PV *self, PV *np, PV *len);
/* Biber::Section::get_np_length */
PV *bsec_get_np_length(PV *self, PV *np);
/* Biber::Section::set_set_pc */
void bsec_set_set_pc(PV *self, PV *parent, PV *child);
/* Biber::Section::set_set_cp */
void bsec_set_set_cp(PV *self, PV *child, PV *parent);
/* Biber::Section::get_set_pc */
PV *bsec_get_set_pc(PV *self, PV *parent, PV *child);
/* Biber::Section::get_set_cp */
PV *bsec_get_set_cp(PV *self, PV *child, PV *parent);
/* Biber::Section::get_set_children (Perl: hash order; here the order they were set) */
PV *bsec_get_set_children(PV *self, PV *parent);
/* Biber::Section::get_set_parents (Perl: hash order; here the order they were set) */
PV *bsec_get_set_parents(PV *self, PV *child);
/* Biber::Section::set_keytods */
void bsec_set_keytods(PV *self, PV *key, PV *ds);
/* Biber::Section::get_keytods */
PV *bsec_get_keytods(PV *self, PV *key);
/* Biber::Section::has_badcasekey: the differently cased key seen before, or undef */
PV *bsec_has_badcasekey(PV *self, PV *key);
/* Biber::Section::is_specificcitekey */
PV *bsec_is_specificcitekey(PV *self, PV *key);
/* Biber::Section::add_related */
void bsec_add_related(PV *self, PV *key);
/* Biber::Section::is_related */
PV *bsec_is_related(PV *self, PV *key);
/* Biber::Section::keytorelclone */
void bsec_keytorelclone(PV *self, PV *key, PV *clonekey);
/* Biber::Section::get_keytorelclone */
PV *bsec_get_keytorelclone(PV *self, PV *key);
/* Biber::Section::get_relclonetokey */
PV *bsec_get_relclonetokey(PV *self, PV *key);
/* Biber::Section::has_keytorelclone */
PV *bsec_has_keytorelclone(PV *self, PV *key);
/* Biber::Section::has_relclonetokey */
PV *bsec_has_relclonetokey(PV *self, PV *key);
/* Biber::Section::add_cite */
void bsec_add_cite(PV *self, PV *key);
/* Biber::Section::is_cite */
PV *bsec_is_cite(PV *self, PV *key);
/* Biber::Section::add_nocite */
void bsec_add_nocite(PV *self, PV *key);
/* Biber::Section::is_nocite */
PV *bsec_is_nocite(PV *self, PV *key);
/* Biber::Section::add_everykey */
void bsec_add_everykey(PV *self, PV *key);
/* Biber::Section::del_everykeys */
void bsec_del_everykeys(PV *self);
/* Biber::Section::has_everykey */
PV *bsec_has_everykey(PV *self, PV *key);
/* Biber::Section::set_allkeys_nocite */
void bsec_set_allkeys_nocite(PV *self, PV *val);
/* Biber::Section::set_allkeys */
void bsec_set_allkeys(PV *self, PV *val);
/* Biber::Section::is_allkeys_nocite */
PV *bsec_is_allkeys_nocite(PV *self);
/* Biber::Section::is_allkeys */
PV *bsec_is_allkeys(PV *self);
/* Biber::Section::bibentry (through a citekey alias) */
PV *bsec_bibentry(PV *self, PV *key);
/* Biber::Section::bibentries */
PV *bsec_bibentries(PV *self);
/* Biber::Section::del_bibentries */
void bsec_del_bibentries(PV *self);
/* Biber::Section::set_citekeys: keeps `keys` itself (the same array) as Biber keeps the reference */
void bsec_set_citekeys(PV *self, PV *keys);
/* Biber::Section::set_orig_order_citekeys: keeps `keys` itself */
void bsec_set_orig_order_citekeys(PV *self, PV *keys);
/* Biber::Section::get_citekeys (a copy, as Perl returns a list) */
PV *bsec_get_citekeys(PV *self);
/* Biber::Section::get_static_citekeys */
PV *bsec_get_static_citekeys(PV *self);
/* Biber::Section::has_cited_citekey */
PV *bsec_has_cited_citekey(PV *self, PV *key);
/* Biber::Section::add_undef_citekey */
void bsec_add_undef_citekey(PV *self, PV *key);
/* Biber::Section::get_undef_citekeys (a copy) */
PV *bsec_get_undef_citekeys(PV *self);
/* Biber::Section::get_orig_order_citekeys (a copy) */
PV *bsec_get_orig_order_citekeys(PV *self);
/* Biber::Section::has_citekey (through a citekey alias) */
PV *bsec_has_citekey(PV *self, PV *key);
/* Biber::Section::del_citekey */
void bsec_del_citekey(PV *self, PV *key);
/* Biber::Section::del_citekeys */
void bsec_del_citekeys(PV *self);
/* Biber::Section::add_citekeys: `keys` an array (Biber's trailing list); appends those not already cited (through an alias
 * too) to citekeys and orig_order_citekeys */
void bsec_add_citekeys(PV *self, PV *keys);
/* Biber::Section::set_citekey_alias */
void bsec_set_citekey_alias(PV *self, PV *alias, PV *key);
/* Biber::Section::get_citekey_alias */
PV *bsec_get_citekey_alias(PV *self, PV *alias);
/* Biber::Section::del_citekey_alias */
void bsec_del_citekey_alias(PV *self, PV *alias);
/* Biber::Section::get_citekey_aliases (Perl: hash order; here the order they were set) */
PV *bsec_get_citekey_aliases(PV *self);
/* Biber::Section::set_labelcache_v */
void bsec_set_labelcache_v(PV *self, PV *field, PV *cache);
/* Biber::Section::get_labelcache_v */
PV *bsec_get_labelcache_v(PV *self, PV *field);
/* Biber::Section::set_labelcache_l */
void bsec_set_labelcache_l(PV *self, PV *field, PV *cache);
/* Biber::Section::get_labelcache_l */
PV *bsec_get_labelcache_l(PV *self, PV *field);
/* Biber::Section::is_dynamic_set */
PV *bsec_is_dynamic_set(PV *self, PV *dkey);
/* Biber::Section::set_dynamic_set: `members` an array (Biber's trailing list), copied */
void bsec_set_dynamic_set(PV *self, PV *dkey, PV *members);
/* Biber::Section::get_dynamic_set (a copy) */
PV *bsec_get_dynamic_set(PV *self, PV *dkey);
/* Biber::Section::dynamic_set_keys (Perl: hash order; here the order they were set) */
PV *bsec_dynamic_set_keys(PV *self);
/* Biber::Section::has_dynamic_sets */
PV *bsec_has_dynamic_sets(PV *self);
/* Biber::Section::add_datasource */
void bsec_add_datasource(PV *self, PV *source);
/* Biber::Section::set_datasources */
void bsec_set_datasources(PV *self, PV *sources);
/* Biber::Section::get_datasources (the section's own array, or undef) */
PV *bsec_get_datasources(PV *self);
/* Biber::Section::number */
PV *bsec_number(PV *self);

/* ---- Biber::Sections ---- */
/* Biber::Sections::new */
PV *bsecs_new(void);
/* Biber::Sections::get_num_sections */
PV *bsecs_get_num_sections(PV *self);
/* Biber::Sections::get_section */
PV *bsecs_get_section(PV *self, PV *number);
/* Biber::Sections::get_sections: sorted by number */
PV *bsecs_get_sections(PV *self);
/* Biber::Sections::add_section */
void bsecs_add_section(PV *self, PV *section);
/* Biber::Sections::delete_section */
void bsecs_delete_section(PV *self, PV *section);

/* ---- Biber::DataLists ---- */
/* Biber::DataLists::new */
PV *bdls_new(void);
/* Biber::DataLists::add_list */
void bdls_add_list(PV *self, PV *list);
/* Biber::DataLists::get_lists (the object's own array, or undef) */
PV *bdls_get_lists(PV *self);
/* Biber::DataLists::get_lists_for_section */
PV *bdls_get_lists_for_section(PV *self, PV *section);
/* Biber::DataLists::get_lists_by_attrs: `attrs` a hash of the named arguments; undef when no list matches */
PV *bdls_get_lists_by_attrs(PV *self, PV *attrs);
/* Biber::DataLists::get_list */
PV *bdls_get_list(PV *self, PV *name, PV *section, PV *type);
/* Biber::DataLists::has_lists_of_type_for_section */
PV *bdls_has_lists_of_type_for_section(PV *self, PV *section, PV *type);

#endif
