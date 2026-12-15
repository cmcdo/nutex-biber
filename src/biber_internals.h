/* nutex-biber, a C port of Biber 2.21 for NuTeX: Artistic License 2.0 (LICENSE), with the notices in NOTICE.
 * Ported from Biber 2.21's lib/Biber/Internals.pm. */
/* Biber::Internals (Biber 2.21, lib/Biber/Internals.pm): methods of the Biber object for name hashes, labelalpha labels and
 * sorting keys. Biber inherits from Biber::Internals, so `$self` is the Biber object (bb_MASTER) and the C names keep the
 * bb_ prefix with the Perl name: `$self->_getnamehash(...)` is bb__getnamehash(self, ...).
 *
 * Every parameter and result is a PV (NULL is undef). Strings are Perl character strings in UTF-8; Biber keeps its data in
 * NFD, and these functions take and give NFD as Biber's do (the hashes are md5_hex of the NFC of the key, as Biber's are).
 *
 * The dispatch subs (_label_*, _sort_*) take the same parameters as Biber's: `args` is the array of extra arguments that
 * Biber's dispatch tables give (an array PV), `labelattrs` and `sortelementattributes` the template part's hash. */
#ifndef NUTEX_TEX_BIBER_INTERNALS_H
#define NUTEX_TEX_BIBER_INTERNALS_H

#include "biber_pv.h"

/* ---- name hashes: each returns the md5_hex string ---- */
/* Biber::Internals::_getnamehash */
PV *bb__getnamehash(PV *self, PV *citekey, PV *names, PV *dlist, PV *bib);
/* Biber::Internals::_getfullhash */
PV *bb__getfullhash(PV *self, PV *citekey, PV *names, PV *dlist);
/* Biber::Internals::_getfullhashraw */
PV *bb__getfullhashraw(PV *self, PV *citekey, PV *names, PV *dlist);
/* Biber::Internals::_getnamehash_u */
PV *bb__getnamehash_u(PV *self, PV *citekey, PV *names, PV *dlist);
/* Biber::Internals::_genpnhash */
PV *bb__genpnhash(PV *self, PV *citekey, PV *names, PV *n, PV *dlist);

/* ---- labelalpha ---- */
/* Biber::Internals::_genlabel: an array [label, sortlabel] (either may be undef when the template gave nothing). */
PV *bb__genlabel(PV *self, PV *citekey, PV *dlist);
/* Biber::Internals::_labelpart: [lp, slp] */
PV *bb__labelpart(PV *self, PV *labelpart, PV *citekey, PV *secnum, PV *section, PV *be, PV *dlist);
/* Biber::Internals::_dispatch_label: [string, sortstring] */
PV *bb__dispatch_label(PV *self, PV *part, PV *citekey, PV *secnum, PV *section, PV *be, PV *dlist);
/* Biber::Internals::_label_citekey */
PV *bb__label_citekey(PV *self, PV *citekey, PV *secnum, PV *section, PV *be, PV *args, PV *labelattrs, PV *dlist);
/* Biber::Internals::_label_basic */
PV *bb__label_basic(PV *self, PV *citekey, PV *secnum, PV *section, PV *be, PV *args, PV *labelattrs, PV *dlist);
/* Biber::Internals::_label_literal */
PV *bb__label_literal(PV *self, PV *citekey, PV *secnum, PV *section, PV *be, PV *args, PV *labelattrs);
/* Biber::Internals::_label_name */
PV *bb__label_name(PV *self, PV *citekey, PV *secnum, PV *section, PV *be, PV *args, PV *labelattrs, PV *dlist);
/* Biber::Internals::_process_label_attributes: a string. `fieldstrings` is an array of [string, namepartoptions] pairs,
 * `nameparts` an array of namepart names (or undef), `index` the name's index in the list (or undef). */
PV *bb__process_label_attributes(PV *self, PV *citekey, PV *dlist, PV *fieldstrings, PV *labelattrs, PV *field,
                                 PV *nameparts, PV *index);
/* Biber::Internals::_label_listdisambiguation (a plain sub): {data => [[substring, ...], ...]} for an array of arrays of
 * strings. Ends the run with an explicit error where Biber would loop forever (see the C source). */
PV *bb__label_listdisambiguation(PV *strings);
/* Biber::Internals::_do_substr (a plain sub; returns nothing) */
void bb__do_substr(PV *lcache, PV *cache, PV *strings);
/* Biber::Internals::_check_counts (a plain sub; returns nothing) */
void bb__check_counts(PV *lcache, PV *cache);
/* Biber::Internals::_gen_first_disambiguating_name_map (a plain sub; returns nothing) */
void bb__gen_first_disambiguating_name_map(PV *cache, PV *array, PV *indices);

/* ---- sorting ---- */
/* Biber::Internals::_dispatch_sorting: the sort string, or undef */
PV *bb__dispatch_sorting(PV *self, PV *sortfield, PV *citekey, PV *secnum, PV *section, PV *be, PV *dlist,
                         PV *sortelementattributes);
/* Biber::Internals::_generatesortinfo (its result is never used: returns nothing). Sets the list's sortdata and
 * sortinitdata for the key. */
void bb__generatesortinfo(PV *self, PV *citekey, PV *dlist);
/* Biber::Internals::_sortset */
PV *bb__sortset(PV *self, PV *sortset, PV *citekey, PV *secnum, PV *section, PV *be, PV *dlist);
/* The sort dispatch subs: Biber::Internals::_sort_<name>, each with Biber's parameters. */
PV *bb__sort_citeorder(PV *self, PV *citekey, PV *secnum, PV *section, PV *be, PV *dlist, PV *sortelementattributes);
PV *bb__sort_citecount(PV *self, PV *citekey, PV *secnum, PV *section, PV *be, PV *dlist, PV *sortelementattributes);
PV *bb__sort_integer(PV *self, PV *citekey, PV *secnum, PV *section, PV *be, PV *dlist, PV *sortelementattributes,
                     PV *args);
PV *bb__sort_editort(PV *self, PV *citekey, PV *secnum, PV *section, PV *be, PV *dlist, PV *sortelementattributes,
                     PV *args);
PV *bb__sort_entrykey(PV *self, PV *citekey, PV *secnum, PV *section, PV *be, PV *dlist, PV *sortelementattributes);
PV *bb__sort_entrytype(PV *self, PV *citekey, PV *secnum, PV *section, PV *be, PV *dlist, PV *sortelementattributes);
PV *bb__sort_intciteorder(PV *self, PV *citekey, PV *secnum, PV *section, PV *be, PV *dlist, PV *sortelementattributes);
PV *bb__sort_labelalpha(PV *self, PV *citekey, PV *secnum, PV *section, PV *be, PV *dlist, PV *sortelementattributes,
                        PV *args);
PV *bb__sort_labelname(PV *self, PV *citekey, PV *secnum, PV *section, PV *be, PV *dlist, PV *sortelementattributes,
                       PV *args);
PV *bb__sort_labeltitle(PV *self, PV *citekey, PV *secnum, PV *section, PV *be, PV *dlist, PV *sortelementattributes,
                        PV *args);
PV *bb__sort_labeldate(PV *self, PV *citekey, PV *secnum, PV *section, PV *be, PV *dlist, PV *sortelementattributes,
                       PV *args);
PV *bb__sort_list(PV *self, PV *citekey, PV *secnum, PV *section, PV *be, PV *dlist, PV *sortelementattributes,
                  PV *args);
PV *bb__sort_list_verbatim(PV *self, PV *citekey, PV *secnum, PV *section, PV *be, PV *dlist, PV *sortelementattributes,
                           PV *args);
PV *bb__sort_literal(PV *self, PV *citekey, PV *secnum, PV *section, PV *be, PV *dlist, PV *sortelementattributes,
                     PV *args);
PV *bb__sort_verbatim(PV *self, PV *citekey, PV *secnum, PV *section, PV *be, PV *dlist, PV *sortelementattributes,
                      PV *args);
PV *bb__sort_name(PV *self, PV *citekey, PV *secnum, PV *section, PV *be, PV *dlist, PV *sortelementattributes,
                  PV *args);
PV *bb__sort_presort(PV *self, PV *citekey, PV *secnum, PV *section, PV *be, PV *dlist, PV *sortelementattributes);
PV *bb__sort_sortname(PV *self, PV *citekey, PV *secnum, PV *section, PV *be, PV *dlist, PV *sortelementattributes);
PV *bb__sort_string(PV *self, PV *citekey, PV *secnum, PV *section, PV *be, PV *dlist, PV *sortelementattributes,
                    PV *args);

/* Biber::Internals::_process_sort_attributes (a plain sub): substring and padding of a sort string; "0" gives
 * "BIBERZERO", as Biber's does. */
PV *bb__process_sort_attributes(PV *field_string, PV *sortelementattributes);
/* Biber::Internals::_namestring: the sorting string of a name list field */
PV *bb__namestring(PV *self, PV *citekey, PV *field, PV *dlist);
/* Biber::Internals::_liststring: the sorting string of a list field */
PV *bb__liststring(PV *self, PV *citekey, PV *field, PV *verbatim);
/* Biber::Internals::_translit (a plain sub) */
PV *bb__translit(PV *target, PV *entry, PV *string);

/* ---- the Perl modules Internals.pm calls, exactly as the versions Biber 2.21 bundles ---- */
/* Text::Roman 3.5 isroman($s): "1" or "" */
PV *bb_text_roman_isroman(PV *s);
/* Text::Roman 3.5 roman2int($s) in scalar context: the integer, or undef */
PV *bb_text_roman_roman2int(PV *s);

#endif
