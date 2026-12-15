/* nutex-biber, a C port of Biber 2.21 for NuTeX: Artistic License 2.0 (LICENSE), with the notices in NOTICE.
 * Ported from Biber 2.21's lib/Biber/Annotation.pm. */
/* Biber::Annotation (Biber/Annotation.pm), ported to C over PVs (biber_annot.c).
 *
 * The package's static $ANN is the global PV hash bann_ANN: field => key => field => name => {value, literal}, item => ...
 * => name => count => {value, literal}, part => ... => count => part => {value, literal}, fields => key => field => 1, and
 * names => key => field => [names]. Class methods drop the class argument; every function takes NULL as undef. */
#ifndef NUTEX_TEX_BIBER_ANNOT_H
#define NUTEX_TEX_BIBER_ANNOT_H

#include "biber_pv.h"

/* Biber::Annotation's $ANN */
extern PV *bann_ANN;

/* (Re)makes $ANN empty, as loading the package does. */
void bann_init_globals(void);

/* Biber::Annotation::set_annotation */
void bann_set_annotation(PV *scope, PV *key, PV *field, PV *name, PV *value, PV *literal, PV *count, PV *part);
/* Biber::Annotation::inherit_annotations. With a source item, the names are added in the order of the source's hashes
 * (Perl: hash order; here insertion order). */
void bann_inherit_annotations(PV *sourcekey, PV *targetkey, PV *sourcefield, PV *targetfield, PV *sourceitem,
                              PV *targetitem);
/* Biber::Annotation::copy_annotations */
void bann_copy_annotations(PV *sourcekey, PV *targetkey);
/* Biber::Annotation::get_annotation_names: an array (a copy; empty when there are none) */
PV *bann_get_annotation_names(PV *key, PV *field);
/* Biber::Annotation::get_annotations: the names, sorted, an array */
PV *bann_get_annotations(PV *scope, PV *key, PV *field);
/* Biber::Annotation::get_annotation */
PV *bann_get_annotation(PV *scope, PV *key, PV *field, PV *name, PV *count, PV *part);
/* Biber::Annotation::is_literal_annotation */
PV *bann_is_literal_annotation(PV *scope, PV *key, PV *field, PV *name, PV *count, PV *part);
/* Biber::Annotation::is_annotated_field */
PV *bann_is_annotated_field(PV *key, PV *field);
/* Biber::Annotation::get_field_annotation */
PV *bann_get_field_annotation(PV *key, PV *field, PV *name);
/* Biber::Annotation::get_annotated_fields: sorted, an array */
PV *bann_get_annotated_fields(PV *scope, PV *key);
/* Biber::Annotation::get_annotated_items: sorted (Perl's cmp: "10" before "2"), an array */
PV *bann_get_annotated_items(PV *scope, PV *key, PV *field, PV *name);
/* Biber::Annotation::get_annotated_parts: sorted, an array */
PV *bann_get_annotated_parts(PV *scope, PV *key, PV *field, PV *name, PV *count);

#endif
