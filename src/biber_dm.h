/* nutex-biber, a C port of Biber 2.21 for NuTeX: Artistic License 2.0 (LICENSE), with the notices in NOTICE.
 * Ported from Biber 2.21's lib/Biber/DataModel.pm. */
/* Biber::DataModel (Biber/DataModel.pm), ported to C over PVs (biber_dm.c).
 *
 * The object is a PV hash blessed "Biber::DataModel" with Biber's keys: casemap, multiscriptfields, fieldsbyname,
 * fieldsbytype, fieldsbyfieldtype, fieldsbydatatype, fieldsbyformat, constants, entrytypesbyname, helpers. Biber also keeps a
 * closure under "sortdataschema"; here it is the function bdm_sortdataschema ($dm->{sortdataschema}->($f) is
 * bdm_sortdataschema(dm, f)).
 *
 * Every function takes NULL as undef. Lists are returned as PV arrays. Booleans are K("1")/K("0") unless said otherwise. */
#ifndef NUTEX_TEX_BIBER_DM_H
#define NUTEX_TEX_BIBER_DM_H

#include "biber_pv.h"

/* DataModel.pm has no package variables; present so that every module has its init (does nothing). */
void bdm_init_globals(void);

/* Biber::DataModel::new: `dms` is the array of datamodels (Biber::Config->getblxoption(undef, 'datamodel')), each the tree
 * XML::LibXML::Simple made of the .bcf's <bcf:datamodel>. Biber modifies the first datamodel in place (case-folds the names of
 * its entry types and fields, merges a user datamodel into it) and so does this. */
PV *bdm_new(PV *dms);
/* Biber::DataModel::get_outcase */
PV *bdm_get_outcase(PV *self, PV *string);
/* Biber::DataModel::constants: the names (Perl: hash order; here the order of the .bcf) */
PV *bdm_constants(PV *self);
/* Biber::DataModel::get_constant_type */
PV *bdm_get_constant_type(PV *self, PV *name);
/* Biber::DataModel::get_constant_value: always an array (a 'list' constant split on commas; a 'string' constant as one
 * element; any other type gives Perl's fall-through value, the list ("")) */
PV *bdm_get_constant_value(PV *self, PV *name);
/* Biber::DataModel::is_multiscript (always 0: Biber's `my ($self, $field) = shift;` leaves $field undef) */
PV *bdm_is_multiscript(PV *self, PV *field);
/* Biber::DataModel::fieldtypes (Perl: hash order; here first-seen order) */
PV *bdm_fieldtypes(PV *self);
/* Biber::DataModel::datatypes (Perl: hash order; here first-seen order) */
PV *bdm_datatypes(PV *self);
/* Biber::DataModel::is_field */
PV *bdm_is_field(PV *self, PV *field);
/* Biber::DataModel::entrytypes (Perl: hash order; here first-seen order) */
PV *bdm_entrytypes(PV *self);
/* Biber::DataModel::is_entrytype */
PV *bdm_is_entrytype(PV *self, PV *type);
/* Biber::DataModel::is_field_for_entrytype */
PV *bdm_is_field_for_entrytype(PV *self, PV *type, PV *field);
/* Biber::DataModel::entrytype_is_skipout */
PV *bdm_entrytype_is_skipout(PV *self, PV *type);
/* Biber::DataModel::get_fields_of_fieldtype (sorted) */
PV *bdm_get_fields_of_fieldtype(PV *self, PV *fieldtype);
/* Biber::DataModel::get_fields_of_fieldformat (sorted) */
PV *bdm_get_fields_of_fieldformat(PV *self, PV *format);
/* Biber::DataModel::get_fields_of_datatype: `datatype` a string or an array of them (sorted) */
PV *bdm_get_fields_of_datatype(PV *self, PV *datatype);
/* Biber::DataModel::get_fields_of_type: `datatype` a string or an array of them; `format` undef is '*' (sorted) */
PV *bdm_get_fields_of_type(PV *self, PV *fieldtype, PV *datatype, PV *format);
/* Biber::DataModel::is_fields_of_type */
PV *bdm_is_fields_of_type(PV *self, PV *fieldtype, PV *datatype, PV *format);
/* Biber::DataModel::get_fieldtype */
PV *bdm_get_fieldtype(PV *self, PV *field);
/* Biber::DataModel::get_datatype */
PV *bdm_get_datatype(PV *self, PV *field);
/* Biber::DataModel::get_fieldformat */
PV *bdm_get_fieldformat(PV *self, PV *field);
/* Biber::DataModel::get_dm_for_field: a new hash {fieldtype, datatype, format} */
PV *bdm_get_dm_for_field(PV *self, PV *field);
/* Biber::DataModel::field_is_fieldtype */
PV *bdm_field_is_fieldtype(PV *self, PV *fieldtype, PV *field);
/* Biber::DataModel::field_is_datatype */
PV *bdm_field_is_datatype(PV *self, PV *datatype, PV *field);
/* Biber::DataModel::field_is_type */
PV *bdm_field_is_type(PV *self, PV *fieldtype, PV *datatype, PV *field);
/* Biber::DataModel::field_is_nullok */
PV *bdm_field_is_nullok(PV *self, PV *field);
/* Biber::DataModel::field_is_skipout */
PV *bdm_field_is_skipout(PV *self, PV *field);
/* Biber::DataModel::check_mandatory_constraints: the warnings, an array (may delete fields of `be`) */
PV *bdm_check_mandatory_constraints(PV *self, PV *be);
/* Biber::DataModel::check_conditional_constraints: the warnings (may delete fields of `be`) */
PV *bdm_check_conditional_constraints(PV *self, PV *be);
/* Biber::DataModel::check_data_constraints: the warnings (may delete fields of `be`) */
PV *bdm_check_data_constraints(PV *self, PV *be);
/* Biber::DataModel::check_datatypes: the warnings (may delete fields of `be`) */
PV *bdm_check_datatypes(PV *self, PV *be);
/* The closure Biber::DataModel::new stores in $self->{sortdataschema}: "int" or "str" for a sorting field */
PV *bdm_sortdataschema(PV *self, PV *f);

#endif
