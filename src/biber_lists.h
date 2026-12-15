/* nutex-biber, a C port of Biber 2.21 for NuTeX: Artistic License 2.0 (LICENSE), with the notices in NOTICE.
 * Ported from Biber 2.21's lib/Biber.pm. */
/* Biber (Biber.pm of Biber 2.21, lines 3085-4473 and fetch_data, get_dependents, remove_undef_dependent, _parse_sort,
 * preprocess_options), ported over PVs (biber_lists.c): the processing of a section's data lists (filters, uniquename and
 * uniquelist, sorting with Unicode::Collate keys as Sort::Key's multikeysorter orders them, the per-list extra* data) and the
 * fetching of a section's entries and their dependents from its data sources.
 *
 * Methods of the Biber object take it (`self`, the blessed "Biber" PV hash) first. Every parameter is a PV (NULL is undef).
 * Functions returning void are the subs whose Perl `return;` gives nothing that a caller uses. */
#ifndef NUTEX_TEX_BIBER_LISTS_H
#define NUTEX_TEX_BIBER_LISTS_H

#include "biber_pv.h"

/* Resets the file-scoped state of biber_lists.c at the start of a run (after pv_arena_begin). */
void bb_lists_init_globals(void);

void bb_process_lists(PV *self);                                /* Biber::process_lists */
PV *bb_check_list_filter(PV *k, PV *t, PV *fs, PV *be);         /* Biber::check_list_filter (a plain sub): "1" or "0" */
void bb_generate_sortdataschema(PV *self, PV *list);            /* Biber::generate_sortdataschema */
void bb_generate_sortinfo(PV *self, PV *dlist);                 /* Biber::generate_sortinfo */
void bb_uniqueness(PV *self, PV *dlist);                        /* Biber::uniqueness */
void bb_create_uniquename_info(PV *self, PV *dlist);            /* Biber::create_uniquename_info */
void bb_generate_uniquename(PV *self, PV *dlist);               /* Biber::generate_uniquename */
void bb_create_uniquelist_info(PV *self, PV *dlist);            /* Biber::create_uniquelist_info */
void bb_generate_uniquelist(PV *self, PV *dlist);               /* Biber::generate_uniquelist */
void bb_generate_contextdata(PV *self, PV *dlist);              /* Biber::generate_contextdata */
void bb_generate_singletitle(PV *self, PV *citekey, PV *dlist);       /* Biber::generate_singletitle */
void bb_generate_uniquetitle(PV *self, PV *citekey, PV *dlist);       /* Biber::generate_uniquetitle */
void bb_generate_uniquebaretitle(PV *self, PV *citekey, PV *dlist);   /* Biber::generate_uniquebaretitle */
void bb_generate_uniquework(PV *self, PV *citekey, PV *dlist);        /* Biber::generate_uniquework */
void bb_generate_uniquepa(PV *self, PV *citekey, PV *dlist);          /* Biber::generate_uniquepa */
void bb_sort_list(PV *self, PV *dlist);                         /* Biber::sort_list */
/* Biber::preprocess_options: each `value` of the nosort, nonamestring, nolabel and noinit options becomes what Perl's
 * qr/$re/ stringifies to, "(?^:RE)", so that a pattern using it has Perl's semantics (its own flags, none, inside). */
void bb_preprocess_options(PV *self);
void bb_fetch_data(PV *self);                                   /* Biber::fetch_data */
void bb_get_dependents(PV *self, PV *keys, PV *keyswithdeps, PV *missing);   /* Biber::get_dependents */
void bb_remove_undef_dependent(PV *self, PV *citekey, PV *missing_key);      /* Biber::remove_undef_dependent */
PV *bb__parse_sort(PV *root_obj);                               /* Biber::_parse_sort (a plain sub) */

#endif
