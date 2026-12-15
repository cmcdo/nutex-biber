/* nutex-biber, a C port of Biber 2.21 for NuTeX: Artistic License 2.0 (LICENSE), with the notices in NOTICE.
 * Ported from Biber 2.21's lib/Biber/DataList.pm. */
/* Biber::DataList (Biber/DataList.pm of Biber 2.21), ported over PVs (biber_datalist.c).
 *
 * A data list is a blessed PV hash ("Biber::DataList") with Biber's keys: section, name, type, the template names, labelprefix,
 * keys, filters, sortingtemplate, sortdataschema, sortdata, sortinitdata, sortinitcollator, unulchanged, and `state`, the
 * per-list entry data (namelistdata, the uniquename/uniquelist counts, the extra* counters and data, fields, ...).
 *
 * Every parameter is a PV (NULL is undef), in the order of the Perl sub's parameters. Functions returning void are the subs
 * whose Perl `return;` gives nothing that a caller uses. Perl's hash keys are strings: an undef key is "". */
#ifndef NUTEX_TEX_BIBER_DATALIST_H
#define NUTEX_TEX_BIBER_DATALIST_H

#include "biber_pv.h"

/* DataList.pm has no package variables; for the driver's init sequence. */
void bdl_init_globals(void);

PV *bdl_new(PV *params);                                        /* Biber::DataList->new(%params): one PV hash of them */
void bdl_set_section(PV *self, PV *section);                    /* Biber::DataList::set_section */
PV *bdl_get_section(PV *self);                                  /* Biber::DataList::get_section */
void bdl_reset_state(PV *self);                                 /* Biber::DataList::reset_state */
void bdl_incr_seenpa(PV *self, PV *base, PV *hash);             /* Biber::DataList::incr_seenpa */
PV *bdl_get_seenpa(PV *self, PV *base);                         /* Biber::DataList::get_seenpa */
void bdl_reset_entryfields(PV *self);                           /* Biber::DataList::reset_entryfields */
PV *bdl_get_entryfield(PV *self, PV *citekey, PV *f);           /* Biber::DataList::get_entryfield */
void bdl_set_entryfield(PV *self, PV *citekey, PV *f, PV *v);   /* Biber::DataList::set_entryfield */
void bdl_add_uniquenamecount(PV *self, PV *name, PV *namecontext, PV *key);       /* Biber::DataList::add_uniquenamecount */
void bdl_add_uniquenamecount_all(PV *self, PV *name, PV *namecontext, PV *key);   /* Biber::DataList::add_uniquenamecount_all */
PV *bdl_get_uniquelistcount(PV *self, PV *namelist);           /* Biber::DataList::get_uniquelistcount */
void bdl_add_uniquelistcount(PV *self, PV *namelist);           /* Biber::DataList::add_uniquelistcount */
void bdl_add_uniquelistcount_final(PV *self, PV *namelist, PV *labelyear);   /* Biber::DataList::add_uniquelistcount_final */
void bdl_add_uniquelistcount_minyear(PV *self, PV *minyearnamelist, PV *year, PV *namelist);  /* ::add_uniquelistcount_minyear */
PV *bdl_get_uniquelistcount_minyear(PV *self, PV *minyearnamelist, PV *year);  /* Biber::DataList::get_uniquelistcount_minyear */
PV *bdl_get_uniquelistcount_final(PV *self, PV *namelist);     /* Biber::DataList::get_uniquelistcount_final */
void bdl_reset_uniquelistcount(PV *self);                       /* Biber::DataList::reset_uniquelistcount */
void bdl_reset_uniquenamecount(PV *self);                       /* Biber::DataList::reset_uniquenamecount */
PV *bdl_get_basenamestring(PV *self, PV *nlid, PV *nid);        /* Biber::DataList::get_basenamestring */
PV *bdl_get_namestring(PV *self, PV *nlid, PV *nid);            /* Biber::DataList::get_namestring */
PV *bdl_get_namestrings(PV *self, PV *nlid, PV *nid);           /* Biber::DataList::get_namestrings */
void bdl_set_namedis(PV *self, PV *nlid, PV *nid, PV *ns, PV *nss, PV *nds);   /* Biber::DataList::set_namedis */
PV *bdl_is_unbasepart(PV *self, PV *nlid, PV *nid, PV *np);     /* Biber::DataList::is_unbasepart: "1" or "0" */
PV *bdl_get_namehash(PV *self, PV *nlid, PV *nid);              /* Biber::DataList::get_namehash */
void bdl_set_namehash(PV *self, PV *nlid, PV *nid, PV *s);      /* Biber::DataList::set_namehash */
PV *bdl_get_unmininfo(PV *self, PV *nlid, PV *nid);             /* Biber::DataList::get_unmininfo */
void bdl_set_unmininfo(PV *self, PV *nlid, PV *nid, PV *s);     /* Biber::DataList::set_unmininfo */
PV *bdl_get_namedisschema(PV *self, PV *nlid, PV *nid);         /* Biber::DataList::get_namedisschema */
PV *bdl_get_unsummary(PV *self, PV *nlid, PV *nid);             /* Biber::DataList::get_unsummary: undef, "0", "1" or "2" */
PV *bdl_get_unpart(PV *self, PV *nlid, PV *nid);                /* Biber::DataList::get_unpart */
PV *bdl_get_unparts(PV *self, PV *nlid, PV *nid, PV *np);       /* Biber::DataList::get_unparts */
void bdl_set_unparts(PV *self, PV *nlid, PV *nid, PV *np, PV *s);   /* Biber::DataList::set_unparts */
PV *bdl__get_uniquename(PV *self, PV *name, PV *namecontext);   /* Biber::DataList::_get_uniquename (tests) */
PV *bdl_get_uniquename(PV *self, PV *nlid, PV *nid);            /* Biber::DataList::get_uniquename */
void bdl_set_uniquename(PV *self, PV *nlid, PV *nid, PV *s);    /* Biber::DataList::set_uniquename */
void bdl_reset_uniquename(PV *self, PV *nlid, PV *nid);         /* Biber::DataList::reset_uniquename */
PV *bdl_get_uniquename_all(PV *self, PV *nlid, PV *nid);        /* Biber::DataList::get_uniquename_all */
void bdl_set_uniquename_all(PV *self, PV *nlid, PV *nid, PV *s);   /* Biber::DataList::set_uniquename_all */
PV *bdl_count_uniquelist(PV *self, PV *namelist);               /* Biber::DataList::count_uniquelist */
PV *bdl_get_uniquelist(PV *self, PV *nlid);                     /* Biber::DataList::get_uniquelist */
/* Biber::DataList::set_uniquelist: nl is the Biber::Entry::Names object */
void bdl_set_uniquelist(PV *self, PV *nl, PV *namelist, PV *labelyear, PV *ul, PV *maxcn, PV *mincn);
PV *bdl_get_visible_cite(PV *self, PV *nlid);                   /* Biber::DataList::get_visible_cite */
void bdl_set_visible_cite(PV *self, PV *nlid, PV *s);           /* Biber::DataList::set_visible_cite */
PV *bdl_get_visible_bib(PV *self, PV *nlid);                    /* Biber::DataList::get_visible_bib */
void bdl_set_visible_bib(PV *self, PV *nlid, PV *s);            /* Biber::DataList::set_visible_bib */
PV *bdl_get_visible_sort(PV *self, PV *nlid);                   /* Biber::DataList::get_visible_sort */
void bdl_set_visible_sort(PV *self, PV *nlid, PV *s);           /* Biber::DataList::set_visible_sort */
PV *bdl_get_visible_alpha(PV *self, PV *nlid);                  /* Biber::DataList::get_visible_alpha */
void bdl_set_visible_alpha(PV *self, PV *nlid, PV *s);          /* Biber::DataList::set_visible_alpha */
PV *bdl_get_numofuniquenames(PV *self, PV *name, PV *namecontext);       /* Biber::DataList::get_numofuniquenames */
PV *bdl_get_numofuniquenames_all(PV *self, PV *name, PV *namecontext);   /* Biber::DataList::get_numofuniquenames_all */
PV *bdl_get_unul_done(PV *self);                                /* Biber::DataList::get_unul_done: "1" or "0" */
void bdl_set_unul_changed(PV *self, PV *val);                   /* Biber::DataList::set_unul_changed */
void bdl_reset_seen_extra(PV *self);                            /* Biber::DataList::reset_seen_extra */
PV *bdl_incr_seen_extradate(PV *self, PV *ey);                  /* Biber::DataList::incr_seen_extradate: the new count */
PV *bdl_incr_seen_extraname(PV *self, PV *en);                  /* Biber::DataList::incr_seen_extraname */
PV *bdl_incr_seen_labelname(PV *self, PV *ln);                  /* Biber::DataList::incr_seen_labelname */
PV *bdl_incr_seen_extratitle(PV *self, PV *et);                 /* Biber::DataList::incr_seen_extratitle */
PV *bdl_incr_seen_extratitleyear(PV *self, PV *ety);            /* Biber::DataList::incr_seen_extratitleyear */
PV *bdl_incr_seen_extraalpha(PV *self, PV *ea);                 /* Biber::DataList::incr_seen_extraalpha */
PV *bdl_get_seen_nametitledateparts(PV *self, PV *ny);          /* Biber::DataList::get_seen_nametitledateparts */
void bdl_incr_seen_nametitledateparts(PV *self, PV *ns, PV *ys);   /* Biber::DataList::incr_seen_nametitledateparts */
PV *bdl_get_seen_labelname(PV *self, PV *ln);                   /* Biber::DataList::get_seen_labelname */
PV *bdl_get_seen_nametitle(PV *self, PV *nt);                   /* Biber::DataList::get_seen_nametitle */
void bdl_incr_seen_nametitle(PV *self, PV *ns, PV *ts);         /* Biber::DataList::incr_seen_nametitle */
PV *bdl_get_seen_titleyear(PV *self, PV *ty);                   /* Biber::DataList::get_seen_titleyear */
void bdl_incr_seen_titleyear(PV *self, PV *ts, PV *ys);         /* Biber::DataList::incr_seen_titleyear */
void bdl_reset_workuniqueness(PV *self);                        /* Biber::DataList::reset_workuniqueness */
PV *bdl_get_seenname(PV *self, PV *identifier);                 /* Biber::DataList::get_seenname */
void bdl_incr_seenname(PV *self, PV *identifier);               /* Biber::DataList::incr_seenname */
PV *bdl_get_seentitle(PV *self, PV *identifier);                /* Biber::DataList::get_seentitle */
void bdl_incr_seentitle(PV *self, PV *identifier);              /* Biber::DataList::incr_seentitle */
PV *bdl_get_seenbaretitle(PV *self, PV *identifier);            /* Biber::DataList::get_seenbaretitle */
void bdl_incr_seenbaretitle(PV *self, PV *identifier);          /* Biber::DataList::incr_seenbaretitle */
PV *bdl_get_seenwork(PV *self, PV *identifier);                 /* Biber::DataList::get_seenwork */
void bdl_incr_seenwork(PV *self, PV *identifier);               /* Biber::DataList::incr_seenwork */
void bdl_incr_la_disambiguation(PV *self, PV *la);              /* Biber::DataList::incr_la_disambiguation */
PV *bdl_get_la_disambiguation(PV *self, PV *la);                /* Biber::DataList::get_la_disambiguation */
void bdl_set_sortingtemplatename(PV *self, PV *stn);            /* Biber::DataList::set_sortingtemplatename */
PV *bdl_get_attrs(PV *self);                                    /* Biber::DataList::get_attrs */
PV *bdl_get_sortingtemplatename(PV *self);                      /* Biber::DataList::get_sortingtemplatename */
void bdl_set_sortingnamekeytemplatename(PV *self, PV *snksn);   /* Biber::DataList::set_sortingnamekeytemplatename */
PV *bdl_get_sortingnamekeytemplatename(PV *self);               /* Biber::DataList::get_sortingnamekeytemplatename */
void bdl_set_uniquenametemplatename(PV *self, PV *untn);        /* Biber::DataList::set_uniquenametemplatename */
PV *bdl_get_uniquenametemplatename(PV *self);                   /* Biber::DataList::get_uniquenametemplatename */
void bdl_set_labelalphanametemplatename(PV *self, PV *latn);    /* Biber::DataList::set_labelalphanametemplatename */
PV *bdl_get_labelalphanametemplatename(PV *self);               /* Biber::DataList::get_labelalphanametemplatename */
void bdl_set_namehashtemplatename(PV *self, PV *nhtn);          /* Biber::DataList::set_namehashtemplatename */
PV *bdl_get_namehashtemplatename(PV *self);                     /* Biber::DataList::get_namehashtemplatename */
void bdl_set_sortinit_collator(PV *self, PV *collator);         /* Biber::DataList::set_sortinit_collator (a pl_ucollate_ PV) */
PV *bdl_get_sortinit_collator(PV *self);                        /* Biber::DataList::get_sortinit_collator */
PV *bdl_get_labelprefix(PV *self);                              /* Biber::DataList::get_labelprefix (Perl callers pass a key it ignores) */
void bdl_set_labelprefix(PV *self, PV *pn);                     /* Biber::DataList::set_labelprefix */
void bdl_set_name(PV *self, PV *name);                          /* Biber::DataList::set_name */
PV *bdl_get_name(PV *self);                                     /* Biber::DataList::get_name */
void bdl_set_type(PV *self, PV *type);                          /* Biber::DataList::set_type */
PV *bdl_get_type(PV *self);                                     /* Biber::DataList::get_type */
void bdl_set_keys(PV *self, PV *keys);                          /* Biber::DataList::set_keys */
PV *bdl_get_keys(PV *self);                                     /* Biber::DataList::get_keys */
PV *bdl_count_keys(PV *self);                                   /* Biber::DataList::count_keys */
PV *bdl_get_namelistdata(PV *self);                             /* Biber::DataList::get_namelistdata */
void bdl_set_namelistdata(PV *self, PV *nld);                   /* Biber::DataList::set_namelistdata */
PV *bdl_get_labelalphadata(PV *self);                           /* Biber::DataList::get_labelalphadata */
void bdl_set_labelalphadata(PV *self, PV *lad);                 /* Biber::DataList::set_labelalphadata */
PV *bdl_get_labelalphadata_for_key(PV *self, PV *key);          /* Biber::DataList::get_labelalphadata_for_key */
void bdl_set_labelalphadata_for_key(PV *self, PV *key, PV *la);   /* Biber::DataList::set_labelalphadata_for_key */
void bdl_set_extradatedata_for_key(PV *self, PV *key, PV *ed);  /* Biber::DataList::set_extradatedata_for_key */
void bdl_set_extranamedata_for_key(PV *self, PV *key, PV *en);  /* Biber::DataList::set_extranamedata_for_key */
PV *bdl_get_extranamedata_for_key(PV *self, PV *key);           /* Biber::DataList::get_extranamedata_for_key */
void bdl_set_extradatedata(PV *self, PV *ed);                   /* Biber::DataList::set_extradatedata */
PV *bdl_get_extradatedata_for_key(PV *self, PV *key);           /* Biber::DataList::get_extradatedata_for_key */
void bdl_set_extratitledata_for_key(PV *self, PV *key, PV *ed); /* Biber::DataList::set_extratitledata_for_key */
void bdl_set_extratitledata(PV *self, PV *ed);                  /* Biber::DataList::set_extratitledata */
PV *bdl_get_extratitledata_for_key(PV *self, PV *key);          /* Biber::DataList::get_extratitledata_for_key */
void bdl_set_extratitleyeardata_for_key(PV *self, PV *key, PV *ed);   /* Biber::DataList::set_extratitleyeardata_for_key */
void bdl_set_extratitleyeardata(PV *self, PV *ed);              /* Biber::DataList::set_extratitleyeardata */
PV *bdl_get_extratitleyeardata_for_key(PV *self, PV *key);      /* Biber::DataList::get_extratitleyeardata_for_key */
void bdl_set_extraalphadata_for_key(PV *self, PV *key, PV *ed); /* Biber::DataList::set_extraalphadata_for_key */
void bdl_set_extraalphadata(PV *self, PV *ed);                  /* Biber::DataList::set_extraalphadata */
PV *bdl_get_extraalphadata_for_key(PV *self, PV *key);          /* Biber::DataList::get_extraalphadata_for_key */
PV *bdl_get_sortdataschema(PV *self);                           /* Biber::DataList::get_sortdataschema */
void bdl_set_sortdataschema(PV *self, PV *ss);                  /* Biber::DataList::set_sortdataschema */
void bdl_set_sortdata(PV *self, PV *key, PV *sd);               /* Biber::DataList::set_sortdata */
PV *bdl_get_sortdata_for_key(PV *self, PV *key);                /* Biber::DataList::get_sortdata_for_key */
void bdl_set_sortinitdata_for_key(PV *self, PV *key, PV *init); /* Biber::DataList::set_sortinitdata_for_key */
void bdl_set_sortinitdata(PV *self, PV *sid);                   /* Biber::DataList::set_sortinitdata */
PV *bdl_get_sortinit_for_key(PV *self, PV *key);                /* Biber::DataList::get_sortinit_for_key */
void bdl_set_sortingtemplate(PV *self, PV *sortingtemplate);    /* Biber::DataList::set_sortingtemplate */
PV *bdl_get_sortingtemplate(PV *self);                          /* Biber::DataList::get_sortingtemplate */
void bdl_add_filter(PV *self, PV *filter);                      /* Biber::DataList::add_filter */
PV *bdl_get_filters(PV *self);                                  /* Biber::DataList::get_filters */
/* Biber::DataList::instantiate_entry. `entry` is the entry's .bbl text (Perl passes a reference to it; here the string
 * itself). `format` undef is "bbl"; "bblxml" is not implemented (an explicit error). Returns the instantiated text. */
PV *bdl_instantiate_entry(PV *self, PV *section, PV *entry, PV *key, PV *format);
PV *bdl_namelist_differs_index(PV *self, PV *list);             /* Biber::DataList::namelist_differs_index: undef or an index */
PV *bdl_namelist_differs_nth(PV *self, PV *list, PV *n, PV *ul, PV *labelyear);   /* ::namelist_differs_nth: "1" or "0" */

/* Data::Compare::Compare as Biber uses it (on strings, undef, and arrays and hashes of them): "1" when equal, else "0". Shared
 * with biber_lists.c. */
PV *bdl_compare(PV *a, PV *b);

#endif
