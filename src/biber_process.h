/* nutex-biber, a C port of Biber 2.21 for NuTeX: Artistic License 2.0 (LICENSE), with the notices in NOTICE.
 * Ported from Biber 2.21's lib/Biber.pm. */
/* Biber (Biber.pm 1178-3084): the processing passes of a section, process_setup .. process_presort (biber_process.c).
 * Methods of the Biber object: `self` is $Biber::MASTER. Subs whose Perl return value is never used return void. */
#ifndef NUTEX_TEX_BIBER_PROCESS_H
#define NUTEX_TEX_BIBER_PROCESS_H

#include "biber_pv.h"

void bb_process_setup(PV *self);                                  /* Biber::process_setup */
void bb__resolve_datafieldsets(void);                             /* Biber::_resolve_datafieldsets (a plain sub) */
void bb_resolve_alias_refs(PV *self);                             /* Biber::resolve_alias_refs */
void bb_process_citekey_aliases(PV *self);                        /* Biber::process_citekey_aliases */
void bb_instantiate_dynamic(PV *self);                            /* Biber::instantiate_dynamic */
void bb_resolve_xdata(PV *self);                                  /* Biber::resolve_xdata */
void bb_cite_setmembers(PV *self);                                /* Biber::cite_setmembers */
void bb_preprocess_sets(PV *self);                                /* Biber::preprocess_sets */
void bb_calculate_interentry(PV *self);                           /* Biber::calculate_interentry */
void bb_process_interentry(PV *self);                             /* Biber::process_interentry */
void bb_validate_datamodel(PV *self);                             /* Biber::validate_datamodel */
/* Biber::process_namedis: the hash {nlid}{nid}{nameun, namelistul, namestring, namestrings, namedisschema}, or undef when
 * the entry has no names. */
PV *bb_process_namedis(PV *self, PV *citekey, PV *dlist);
void bb_postprocess_sets(PV *self);                               /* Biber::postprocess_sets */
void bb_process_entries_static(PV *self);                         /* Biber::process_entries_static */
void bb_process_entries_pre(PV *self, PV *dlist);                 /* Biber::process_entries_pre */
void bb_process_entries_post(PV *self, PV *dlist);                /* Biber::process_entries_post */
void bb_process_entries_final(PV *self, PV *dlist);               /* Biber::process_entries_final */
void bb_process_uniqueprimaryauthor(PV *self, PV *citekey, PV *dlist);   /* Biber::process_uniqueprimaryauthor */
void bb_process_workuniqueness(PV *self, PV *citekey, PV *dlist);        /* Biber::process_workuniqueness */
void bb_process_extradate(PV *self, PV *citekey, PV *dlist);             /* Biber::process_extradate */
void bb_process_extraname(PV *self, PV *citekey, PV *dlist);             /* Biber::process_extraname */
void bb_process_extratitle(PV *self, PV *citekey, PV *dlist);            /* Biber::process_extratitle */
void bb_process_extratitleyear(PV *self, PV *citekey, PV *dlist);        /* Biber::process_extratitleyear */
void bb_process_sets(PV *self, PV *citekey);                      /* Biber::process_sets */
void bb_process_nocite(PV *self, PV *citekey);                    /* Biber::process_nocite */
void bb_process_labelname(PV *self, PV *citekey);                 /* Biber::process_labelname */
void bb_process_labeldate(PV *self, PV *citekey);                 /* Biber::process_labeldate */
void bb_process_labeltitle(PV *self, PV *citekey);                /* Biber::process_labeltitle */
void bb_process_fullhash(PV *self, PV *citekey, PV *dlist);       /* Biber::process_fullhash */
void bb_process_namehash(PV *self, PV *citekey, PV *dlist);       /* Biber::process_namehash */
void bb_process_pername_hashes(PV *self, PV *citekey, PV *dlist); /* Biber::process_pername_hashes */
void bb_process_visible_names(PV *self, PV *dlist);               /* Biber::process_visible_names */
void bb_process_labelalpha(PV *self, PV *citekey, PV *dlist);     /* Biber::process_labelalpha */
void bb_process_extraalpha(PV *self, PV *citekey, PV *dlist);     /* Biber::process_extraalpha */
void bb_process_presort(PV *self, PV *citekey);                   /* Biber::process_presort */

#endif
