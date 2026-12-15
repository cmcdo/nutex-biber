/* nutex-biber, a C port of Biber 2.21 for NuTeX: Artistic License 2.0 (LICENSE), with the notices in NOTICE.
 * Ported from Biber 2.21's use of Text::BibTeX, Unicode::Collate, Business::ISBN and LaTeX::Recode. */
/* The joins between NuTeX's Biber core (the port of Biber's Perl modules, biber_*.c over PVs) and its leaf modules written in
 * plain C: the .bib reader (biber_bib), LaTeX recoding (biber_recode), names and dates (biber_name, biber_date) and
 * collation (biber_collate). Implemented in biber_glue.c. */
#ifndef NUTEX_TEX_BIBER_GLUE_H
#define NUTEX_TEX_BIBER_GLUE_H

#include "biber_pv.h"

/* ---- Text::BibTeX::Entry ----
 * An entry as Text::BibTeX gives it to Biber: a PV hash blessed "Text::BibTeX::Entry". Values are Perl character strings.
 * Biber opens its files with {binmode => 'utf-8', normalization => 'NFD'}, so tbe_get returns the value in NFD; Biber's
 * `$e->set($f, encode('UTF-8', NFC($v)))` is tbe_set(e, f, pl_nfc(v)). Field names are as Text::BibTeX gives them (lower
 * case). */
PV *tbe_new(void);                       /* Text::BibTeX::Entry->new({binmode => 'utf-8', normalization => 'NFD'}) */
PV *tbe_clone(PV *e);                    /* $entry->clone */
PV *tbe_metatype(PV *e);                 /* "regular", "preamble", "comment", "macrodef" or "unknown" */
void tbe_set_metatype(PV *e, PV *metatype);   /* $entry->set_metatype(BTE_REGULAR) is tbe_set_metatype(e, K("regular")) */
PV *tbe_type(PV *e);                     /* the entry type, lower case */
void tbe_set_type(PV *e, PV *type);
PV *tbe_key(PV *e);
void tbe_set_key(PV *e, PV *key);
PV *tbe_fieldlist(PV *e);                /* an array of the field names in order */
PV *tbe_get(PV *e, PV *field);           /* undef when the field is absent */
void tbe_set(PV *e, PV *field, PV *value);   /* a new field goes at the end of the field list */
void tbe_delete(PV *e, PV *field);
bool tbe_exists(PV *e, PV *field);
bool tbe_parse_ok(PV *e);

PV *tbe_value(PV *e);                    /* the value of a @preamble or @comment */

/* A data file read as cache_data reads it: preprocess_file (the encoding, NFD, the BOM, line ends), parse_decode (LaTeX
 * decoding of every field but the verbatim ones, the month macros unless nostdmacros), then Text::BibTeX's parse of the result.
 * `path` is the file found by locate_data_file; `encoding` the datasource's encoding. Returns an array of
 * Text::BibTeX::Entry objects in file order, of every metatype (cache_data's loop skips what it skips), or ends the run with
 * Biber's error when the file cannot be read in that encoding. Macros persist across files for the run, as in libbtparse. */
PV *tbe_read_file(PV *path, PV *encoding);

/* extract_entries' checks of a data file (check_empty, slurp_switchr in the encoding, the "@" test), with Biber's warnings
 * and error: true when the file is to be read, false when Biber ignores it (after its warning). */
bool tbe_check_file(PV *path, PV *encoding);

/* Text::BibTeX::delete_all_macros, delete_macro($m) and add_macro_text($m, $text), as fetch_data calls them. */
void tbe_delete_all_macros(void);
void tbe_delete_macro(PV *macro);
void tbe_add_macro_text(PV *macro, PV *text);

/* What libbtparse wrote to stderr (its warnings and errors, as error.c formats them) since the last call, as an array of
 * lines each ending in "\n": extract_entries captures stderr around its work and turns those lines into Biber warnings and
 * errors. */
PV *tbe_stderr_take(void);

/* Text::BibTeX::split_list(NFC($value), $delim, undef, undef, undef, {binmode => 'utf-8', normalization => 'NFD'}) as Biber
 * calls it: the parts, in NFD, as an array. Its warnings go where libbtparse writes them (tbe_stderr_take). */
PV *tbe_split_list(PV *value, PV *delim);

/* ---- Biber::LaTeX::Recode ---- */
PV *pl_latex_decode(PV *s);
PV *pl_latex_encode(PV *s);
/* Biber::LaTeX::Recode->init_sets($decode_set, $encode_set) */
void pl_latex_init_sets(PV *decode_set, PV *encode_set);

/* ---- Unicode::Collate::Locale as Biber uses it ----
 * A collator is a PV_PTR. */
PV *pl_ucollate_new(PV *locale, PV *collate_options);    /* Biber::UCollate->new($locale, %collopts), with its log lines */
PV *pl_ucollate_locale_level1(PV *locale);               /* Unicode::Collate::Locale->new(locale => $l, level => 1) */
void pl_ucollate_change(PV *collator, PV *level, PV *upper_before_lower);   /* ->change(..); NULL leaves an option out */
PV *pl_ucollate_sort_key(PV *collator, PV *s);           /* getSortKey: a byte string compared with pv_cmp_str */
PV *pl_ucollate_view_sort_key(PV *collator, PV *s);      /* viewSortKey */
PV *pl_ucollate_getlocale(PV *collator);
PV *pl_ucollate_version(PV *collator);

/* ---- names and dates (Biber/Input/file/bibtex.pm), on the names and dates module ----
 * These are the subs of Input/file/bibtex.pm of the same names, with Biber's arguments. */
PV *bin_parsename(PV *section, PV *namestr, PV *fieldname);
PV *bin_parsename_x(PV *section, PV *namestr, PV *fieldname, PV *key);
PV *bin__datetime(PV *bibentry, PV *entry, PV *field, PV *key);  /* the date field handler; returns what the handler returns */

/* ---- Business::ISBN, as _literal uses it (on biber_isbn) ---- */
PV *pl_isbn_new(PV *value);          /* Business::ISBN->new($value): an object, or undef */
bool pl_isbn_is_valid(PV *isbn);     /* $isbn->is_valid */
PV *pl_isbn_as_isbn13(PV *isbn);     /* $isbn->as_isbn13 (Perl dies on an invalid ISBN-13, and so does this) */
PV *pl_isbn_as_isbn10(PV *isbn);     /* $isbn->as_isbn10: an object, or undef (979 ISBNs) */
PV *pl_isbn_isbn(PV *isbn);          /* $isbn->isbn (dies on undef, as Perl's method call does) */
PV *pl_isbn_as_string(PV *isbn);     /* $isbn->as_string (hyphenated), or undef */

/* ---- the glue's own run state ----
 * bglue_init_globals starts a run; bglue_end, called once the run is over (also after an error), frees what the glue
 * allocated outside the arena (the collators). */
void bglue_init_globals(void);
void bglue_end(void);

#endif
