/* nutex-biber, a C port of Biber 2.21 for NuTeX: Artistic License 2.0 (LICENSE), with the notices in NOTICE.
 * Ported from Biber 2.21's lib/Biber/Entry/Names.pm and lib/Biber/Entry/Name.pm. */
/* Biber::Entry::Names (Biber/Entry/Names.pm) and Biber::Entry::Name (Biber/Entry/Name.pm), ported to C over PVs
 * (biber_names.c).
 *
 * A name list is a PV hash blessed "Biber::Entry::Names": namelist (an array of names), id, type, morenames, and the per-namelist
 * options. A name is a PV hash blessed "Biber::Entry::Name": nameparts ({part => {string, initial}}), strip, gender, hashid,
 * rawstring, id, index, xdata, and the per-name options.
 *
 * Biber makes the accessors of the per-namelist and per-name options at run time from the .bcf's option scopes NAMELIST and NAME
 * (Class::Accessor with follow_best_practice: get_<option> reads $self->{<option>}, set_<option> writes it). Here they are
 * bnames_get_option/bnames_set_option and bename_get_option/bename_set_option, taking the option's name:
 * `$names->get_uniquelist` is bnames_get_option(names, K("uniquelist")).
 *
 * The ids Biber makes with Data::Uniqid::suniqid (time based, never in the output, only inside <BDS> markers that are replaced)
 * are here a counter in base 62, unique for the run. */
#ifndef NUTEX_TEX_BIBER_NAMES_H
#define NUTEX_TEX_BIBER_NAMES_H

#include "biber_pv.h"

/* Resets the id counter; call at the start of each run. */
void bnames_init_globals(void);

/* ---- Biber::Entry::Names ---- */
/* Biber::Entry::Names::new: `params` a hash of the named arguments (or NULL) */
PV *bnames_new(PV *params);
/* Class::Accessor get_id / set_id / get_type / set_type */
PV *bnames_get_id(PV *self);
void bnames_set_id(PV *self, PV *value);
PV *bnames_get_type(PV *self);
void bnames_set_type(PV *self, PV *value);
/* The per-namelist option accessors: get_<option> / set_<option> */
PV *bnames_get_option(PV *self, PV *option);
void bnames_set_option(PV *self, PV *option, PV *value);
/* Biber::Entry::Names::notnull */
PV *bnames_notnull(PV *self);
/* Biber::Entry::Names::names (the object's own array) */
PV *bnames_names(PV *self);
/* Biber::Entry::Names::add_name (sets the name's index, 1-based) */
void bnames_add_name(PV *self, PV *name_obj);
/* Biber::Entry::Names::replace_name (1-based position; sets the name's index to position-1, as Biber does) */
void bnames_replace_name(PV *self, PV *name_obj, PV *position);
/* Biber::Entry::Names::splice (1-based position; re-indexes 0-based all names but the last, as Biber does) */
void bnames_splice(PV *self, PV *names, PV *position);
/* Biber::Entry::Names::set_morenames */
void bnames_set_morenames(PV *self);
/* Biber::Entry::Names::get_morenames */
PV *bnames_get_morenames(PV *self);
/* Biber::Entry::Names::count */
PV *bnames_count(PV *self);
/* Biber::Entry::Names::is_nth_name: the name or undef */
PV *bnames_is_nth_name(PV *self, PV *n);
/* Biber::Entry::Names::nth_name (the last when n > count; Perl's negative index for n = 0) */
PV *bnames_nth_name(PV *self, PV *n);
/* Biber::Entry::Names::first_n_names: a new array */
PV *bnames_first_n_names(PV *self, PV *n);
/* Biber::Entry::Names::del_last_name */
void bnames_del_last_name(PV *self);
/* Biber::Entry::Names::last_name */
PV *bnames_last_name(PV *self);
/* Biber::Entry::Names::get_xdata */
PV *bnames_get_xdata(PV *self);

/* ---- Biber::Entry::Name ---- */
/* Biber::Entry::Name::new: `params` a hash of the named arguments (or NULL): the per-name options, gender, useprefix, strip,
 * the nameparts (each {string => .., initial => [..]}), hashid; or xdata alone for an XDATA placeholder */
PV *bename_new(PV *params);
/* Class::Accessor get_/set_ gender, hash, index, id, rawstring */
PV *bename_get_gender(PV *self);
void bename_set_gender(PV *self, PV *value);
PV *bename_get_hash(PV *self);
void bename_set_hash(PV *self, PV *value);
PV *bename_get_index(PV *self);
void bename_set_index(PV *self, PV *value);
PV *bename_get_id(PV *self);
void bename_set_id(PV *self, PV *value);
PV *bename_get_rawstring(PV *self);
void bename_set_rawstring(PV *self, PV *value);
/* The per-name option accessors: get_<option> / set_<option> */
PV *bename_get_option(PV *self, PV *option);
void bename_set_option(PV *self, PV *option, PV *value);
/* Biber::Entry::Name::notnull */
PV *bename_notnull(PV *self);
/* Biber::Entry::Name::was_stripped */
PV *bename_was_stripped(PV *self, PV *part);
/* Biber::Entry::Name::get_xdata */
PV *bename_get_xdata(PV *self);
/* Biber::Entry::Name::get_nameparts (Perl: hash order; here the order of the datamodel's nameparts constant) */
PV *bename_get_nameparts(PV *self);
/* Biber::Entry::Name::get_hash_namepart */
PV *bename_get_hash_namepart(PV *self, PV *namepart, PV *nhtemplate);
/* Biber::Entry::Name::get_hashid */
PV *bename_get_hashid(PV *self, PV *namepart);
/* Biber::Entry::Name::get_namepart ('' when false) */
PV *bename_get_namepart(PV *self, PV *namepart);
/* Biber::Entry::Name::set_namepart */
void bename_set_namepart(PV *self, PV *namepart, PV *val);
/* Biber::Entry::Name::get_namepart_initial (the array of initials, or '' when there is none) */
PV *bename_get_namepart_initial(PV *self, PV *namepart);
/* Biber::Entry::Name::set_namepart_initial */
void bename_set_namepart_initial(PV *self, PV *namepart, PV *val);
/* Biber::Entry::Name::name_to_bbl: the .bbl lines of the name, with its <BDS> markers; `un` the uniquename setting */
PV *bename_name_to_bbl(PV *self, PV *un);
/* Biber::Entry::Name::name_to_bibtex */
PV *bename_name_to_bibtex(PV *self);
/* Biber::Entry::Name::name_to_xname */
PV *bename_name_to_xname(PV *self);

#endif
