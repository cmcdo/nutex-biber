/* nutex-biber, a C port of Biber 2.21 for NuTeX: Artistic License 2.0 (LICENSE), with the notices in NOTICE.
 * Ported from Biber 2.21's lib/Biber/Entry.pm and lib/Biber/Entries.pm. */
/* Biber::Entry (Biber/Entry.pm) and Biber::Entries (Biber/Entries.pm), ported to C over PVs (biber_entry.c).
 *
 * An entry is a PV hash blessed "Biber::Entry" with Biber's keys: datafields and derivedfields (hashes of fields), xdatarefs
 * (an array of XDATA reference hashes), labelnameinfo, labelnamefhinfo, labeltitleinfo, labeldateinfo, origfields.
 * Biber::Entries is a PV hash blessed "Biber::Entries" from citekey to entry.
 *
 * Every function takes NULL as undef. Functions returning void are those whose Perl return value is never used. */
#ifndef NUTEX_TEX_BIBER_ENTRY_H
#define NUTEX_TEX_BIBER_ENTRY_H

#include "biber_pv.h"

/* Resets the recursion depth counters (a run that ends by an error leaves them set); call at the start of each run. */
void bent_init_globals(void);

/* ---- Biber::Entry ---- */
/* Biber::Entry::new: blesses `obj` when it is an unblessed hash, else a new empty hash */
PV *bent_new(PV *obj);
/* Biber::Entry::relclone (recursive over RELATED, with Biber's loop guard and a depth limit) */
void bent_relclone(PV *self);
/* Biber::Entry::clone */
PV *bent_clone(PV *self, PV *newkey);
/* Biber::Entry::notnull */
PV *bent_notnull(PV *self);
/* Biber::Entry::add_xdata_ref: K("1") when the value was an XDATA reference (recorded), else K("0") */
PV *bent_add_xdata_ref(PV *self, PV *reffield, PV *value, PV *reffieldposition);
/* Biber::Entry::get_xdata_refs (the entry's own array, or undef) */
PV *bent_get_xdata_refs(PV *self);
/* Biber::Entry::get_xdata_ref */
PV *bent_get_xdata_ref(PV *self, PV *field, PV *pos);
/* Biber::Entry::is_xdata_resolved */
PV *bent_is_xdata_resolved(PV *self, PV *field, PV *pos);
/* Biber::Entry::set_labelname_info */
void bent_set_labelname_info(PV *self, PV *data);
/* Biber::Entry::get_labelname_info */
PV *bent_get_labelname_info(PV *self);
/* Biber::Entry::set_labelnamefh_info */
void bent_set_labelnamefh_info(PV *self, PV *data);
/* Biber::Entry::get_labelnamefh_info */
PV *bent_get_labelnamefh_info(PV *self);
/* Biber::Entry::set_labeltitle_info */
void bent_set_labeltitle_info(PV *self, PV *data);
/* Biber::Entry::get_labeltitle_info */
PV *bent_get_labeltitle_info(PV *self);
/* Biber::Entry::set_labeldate_info */
void bent_set_labeldate_info(PV *self, PV *data);
/* Biber::Entry::get_labeldate_info */
PV *bent_get_labeldate_info(PV *self);
/* Biber::Entry::set_field (a derived field) */
void bent_set_field(PV *self, PV *key, PV *val);
/* Biber::Entry::get_field: the data field, else the derived field (undef for a false key) */
PV *bent_get_field(PV *self, PV *key);
/* Biber::Entry::set_datafield */
void bent_set_datafield(PV *self, PV *key, PV *val);
/* Biber::Entry::get_datafield */
PV *bent_get_datafield(PV *self, PV *key);
/* Biber::Entry::del_field */
void bent_del_field(PV *self, PV *key);
/* Biber::Entry::del_datafield */
void bent_del_datafield(PV *self, PV *key);
/* Biber::Entry::field_exists */
PV *bent_field_exists(PV *self, PV *key);
/* Biber::Entry::date_fields_exist */
PV *bent_date_fields_exist(PV *self, PV *field);
/* Biber::Entry::delete_date_fields */
PV *bent_delete_date_fields(PV *self, PV *field);
/* Biber::Entry::datafields: the names, sorted (Perl's sort under `use locale`; field names are ASCII, see biber_entry.c) */
PV *bent_datafields(PV *self);
/* Biber::Entry::count_datafields */
PV *bent_count_datafields(PV *self);
/* Biber::Entry::derivedfields: sorted */
PV *bent_derivedfields(PV *self);
/* Biber::Entry::fields: data and derived names, sorted */
PV *bent_fields(PV *self);
/* Biber::Entry::count_fields */
PV *bent_count_fields(PV *self);
/* Biber::Entry::has_keyword */
PV *bent_has_keyword(PV *self, PV *keyword);
/* Biber::Entry::add_warning */
void bent_add_warning(PV *self, PV *warning);
/* Biber::Entry::set_inherit_from */
void bent_set_inherit_from(PV *self, PV *parent);
/* Biber::Entry::resolve_xdata */
void bent_resolve_xdata(PV *self, PV *xdata);
/* Biber::Entry::inherit_from */
void bent_inherit_from(PV *self, PV *parent);

/* ---- Biber::Entries ---- */
/* Biber::Entries::new */
PV *bents_new(void);
/* Biber::Entries::notnull */
PV *bents_notnull(PV *self);
/* Biber::Entries::entry_exists */
PV *bents_entry_exists(PV *self, PV *citekey);
/* Biber::Entries::entry */
PV *bents_entry(PV *self, PV *citekey);
/* Biber::Entries::entries: the entries (Perl: hash order; here the order they were added) */
PV *bents_entries(PV *self);
/* Biber::Entries::del_entries */
void bents_del_entries(PV *self);
/* Biber::Entries::add_entry */
void bents_add_entry(PV *self, PV *key, PV *entry);
/* Biber::Entries::del_entry */
void bents_del_entry(PV *self, PV *citekey);

#endif
