/* nutex-biber, a C port of Biber 2.21 for NuTeX: Artistic License 2.0 (LICENSE), with the notices in NOTICE.
 * Ported from Biber 2.21's lib/Biber/Input/file/bibtex.pm. */
/* Biber::Input::file::bibtex (Biber/Input/file/bibtex.pm): reading BibTeX data sources into Biber::Entry objects, with the
 * source maps of \DeclareSourcemap. preprocess_file, parse_decode (inside tbe_read_file), parsename, parsename_x, _datetime and
 * _split_initials are the lead's glue (biber_glue.h). */
#ifndef NUTEX_TEX_BIBER_INPUT_H
#define NUTEX_TEX_BIBER_INPUT_H

#include "biber_pv.h"

/* A field handler of the $handlers table: ($bibentry, $entry, $field, $key) -> the value to set (undef: set nothing; the
 * string "BIBER_SKIP_ENTRY": skip the entry). bin__datetime (biber_glue.h) has this type too. */
typedef PV *(*BinHandler)(PV *bibentry, PV *entry, PV *field, PV *key);

/* Resets the module's state for a run: the `state $cache` (an empty hash, as init_cache leaves it). */
void bin_init_globals(void);

/* Biber::Input::file::bibtex::init_cache */
void bin_init_cache(void);

/* Biber::Input::file::bibtex::extract_entries($filename, $encoding, $keys): returns the array of the keys not found. */
PV *bin_extract_entries(PV *filename, PV *encoding, PV *keys);

/* Biber::Input::file::bibtex::create_entry($key, $entry, $datasource, $smaps, $rkeys): $rkeys (an array) is changed in place.
 * Returns "1" or "0" (create_entry's $crret). */
PV *bin_create_entry(PV *key, PV *entry, PV *datasource, PV *smaps, PV *rkeys);

/* Biber::Input::file::bibtex::_create_entry($k, $e): returns "1", or "0" when a handler asked to skip the entry. */
PV *bin__create_entry(PV *k, PV *e);

/* The field handlers (Biber::Input::file::bibtex::_annotation, _literal, _uri, _xsv, _verbatim, _range, _name, _list,
 * _urilist). */
PV *bin__annotation(PV *bibentry, PV *entry, PV *field, PV *key);
PV *bin__literal(PV *bibentry, PV *entry, PV *field, PV *key);
PV *bin__uri(PV *bibentry, PV *entry, PV *field, PV *key);
PV *bin__xsv(PV *bibentry, PV *entry, PV *field, PV *key);
PV *bin__verbatim(PV *bibentry, PV *entry, PV *field, PV *key);
PV *bin__range(PV *bibentry, PV *entry, PV *field, PV *key);
PV *bin__name(PV *bibentry, PV *entry, PV *field, PV *key);
PV *bin__list(PV *bibentry, PV *entry, PV *field, PV *key);
PV *bin__urilist(PV *bibentry, PV *entry, PV *field, PV *key);

/* Biber::Input::file::bibtex::cache_data($filename, $encoding) (its return value is never used). */
void bin_cache_data(PV *filename, PV *encoding);

/* Biber::Input::file::bibtex::_hack_month($in_month) */
PV *bin__hack_month(PV *in_month);

/* Biber::Input::file::bibtex::_get_handler($field): the handler (a code reference in Perl), or NULL when the data model's
 * fieldtype/format/datatype has none (Perl then dies calling undef: bin__create_entry does the same with pl_die). */
BinHandler bin__get_handler(PV *field);

#endif
