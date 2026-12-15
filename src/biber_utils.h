/* nutex-biber, a C port of Biber 2.21 for NuTeX: Artistic License 2.0 (LICENSE), with the notices in NOTICE.
 * Ported from Biber 2.21's lib/Biber/Utils.pm. */
/* Biber::Utils (Biber/Utils.pm), ported to C over PVs (biber_utils.c).
 *
 * The subs that touch the file system (which the build must track) are the lead's, in biber_main.c, declared here under
 * their butil_ names; biber_warn and biber_error are in biber_perl.h. Every function takes NULL as undef. A sub returning a
 * Perl list returns a PV array; functions returning void are those whose Perl return value is never used. */
#ifndef NUTEX_TEX_BIBER_UTILS_H
#define NUTEX_TEX_BIBER_UTILS_H

#include "biber_pv.h"
#include "biber_str.h"

/* ---- defined in biber_main.c ---- */
PV *butil_globU1(PV *source);                          /* Biber::Utils::globU1: an array */
PV *butil_globU(PV *source);                           /* Biber::Utils::globU: an array */
PV *butil_glob_data_file(PV *source, PV *globflag);    /* Biber::Utils::glob_data_file: an array */
PV *butil_slurp_switchr(PV *filename, PV *encoding);   /* Biber::Utils::slurp_switchr: the text (Perl: a reference to it) */
void butil_slurp_switchw(PV *filename, PV *string);    /* Biber::Utils::slurp_switchw */
PV *butil_locate_data_file(PV *source);                /* Biber::Utils::locate_data_file */
PV *butil_file_exist_check(PV *filename);              /* Biber::Utils::file_exist_check */
PV *butil_check_empty(PV *filename);                   /* Biber::Utils::check_empty */
PV *butil_check_exists(PV *filename);                  /* Biber::Utils::check_exists */
void butil_validate_biber_xml(PV *file, PV *type, PV *prefix, PV *schema);   /* Biber::Utils::validate_biber_xml */

/* ---- biber_utils.c ---- */
/* Resets the package's run state ($MAPUNIQVAL and the MAPUNIQ counter). Call with the other init_globals functions. */
void butil_init_globals(void);

/* Biber::Utils::makenamesid. Dead code in Biber 2.21 (no caller; Biber::Entry::Name has no get_namestring, so Perl dies):
 * dies the same way on a non-empty name list. */
PV *butil_makenamesid(PV *names);
/* Biber::Utils::makenameid (dead code, as makenamesid: dies) */
PV *butil_makenameid(PV *name);
/* Biber::Utils::latex_recode_output */
PV *butil_latex_recode_output(PV *string);
/* Biber::Utils::strip_noinit */
PV *butil_strip_noinit(PV *string);
/* Biber::Utils::strip_nosort */
PV *butil_strip_nosort(PV *string, PV *fieldname);
/* Biber::Utils::strip_nonamestring */
PV *butil_strip_nonamestring(PV *string, PV *fieldname);
/* Biber::Utils::normalise_string_label */
PV *butil_normalise_string_label(PV *str);
/* Biber::Utils::normalise_string_sort */
PV *butil_normalise_string_sort(PV *str, PV *fieldname);
/* Biber::Utils::normalise_string_bblxml */
PV *butil_normalise_string_bblxml(PV *str);
/* Biber::Utils::normalise_string */
PV *butil_normalise_string(PV *str);
/* Biber::Utils::normalise_string_common */
PV *butil_normalise_string_common(PV *str);
/* Biber::Utils::normalise_string_hash */
PV *butil_normalise_string_hash(PV *str);
/* Biber::Utils::normalise_string_underscore */
PV *butil_normalise_string_underscore(PV *str);
/* Biber::Utils::escape_label */
PV *butil_escape_label(PV *str);
/* Biber::Utils::unescape_label */
PV *butil_unescape_label(PV *str);
/* Biber::Utils::reduce_array(\@a, \@b): an array of the elements of a not in b */
PV *butil_reduce_array(PV *a, PV *b);
/* Biber::Utils::remove_outer: an array (stripped flag K("1")/K("0"), string) */
PV *butil_remove_outer(PV *str);
/* Biber::Utils::has_outer: K("1"), or K("0")/K("") for false (Perl gives 0 or the failed match's "") */
PV *butil_has_outer(PV *str);
/* Biber::Utils::add_outer */
PV *butil_add_outer(PV *str);
/* Biber::Utils::ucinit */
PV *butil_ucinit(PV *str);
/* Biber::Utils::is_undef, is_def, is_undef_or_null, is_def_and_notnull, is_def_and_null, is_null, is_notnull,
 * is_notnull_scalar, is_notnull_array, is_notnull_hash, is_notnull_object: K("1")/K("0"), or undef where Perl returns
 * undef */
PV *butil_is_undef(PV *val);
PV *butil_is_def(PV *val);
PV *butil_is_undef_or_null(PV *val);
PV *butil_is_def_and_notnull(PV *arg);
PV *butil_is_def_and_null(PV *arg);
PV *butil_is_null(PV *arg);
PV *butil_is_notnull(PV *arg);
PV *butil_is_notnull_scalar(PV *arg);
PV *butil_is_notnull_array(PV *arg);
PV *butil_is_notnull_hash(PV *arg);
PV *butil_is_notnull_object(PV *arg);
/* Biber::Utils::stringify_hash (Perl: hash order; here insertion order) */
PV *butil_stringify_hash(PV *hashref);
/* Biber::Utils::normalise_utf8 */
void butil_normalise_utf8(void);
/* Biber::Utils::inits: an array */
PV *butil_inits(PV *istring);
/* Biber::Utils::join_name */
PV *butil_join_name(PV *nstring);
/* Biber::Utils::filter_entry_options: an array of option strings */
PV *butil_filter_entry_options(PV *secnum, PV *be);
/* Biber::Utils::imatch: the list Perl returns in list context (the captures of every match, or the matches when the
 * pattern has no groups; with negmatch, () or (1)). A caller using it in scalar (boolean) context tests pv_count > 0. */
PV *butil_imatch(PV *value, PV *val_match, PV *negmatch, PV *ci);
/* Biber::Utils::ireplace */
PV *butil_ireplace(PV *value, PV *val_match, PV *val_replace, PV *ci);
/* Biber::Utils::map_boolean(name, value, 'tonum' or 'tostring') */
PV *butil_map_boolean(PV *bn, PV *bv, PV *dir);
/* Biber::Utils::process_entry_options. Like Perl's foreach alias, it rewrites the elements of `options` in place. */
void butil_process_entry_options(PV *citekey, PV *options, PV *secnum);
/* Biber::Utils::merge_entry_options */
PV *butil_merge_entry_options(PV *opts, PV *overrideopts);
/* Biber::Utils::expand_option_input: an array of [option, value] arrays, or undef when there are none */
PV *butil_expand_option_input(PV *opt, PV *val, PV *cfopt);
/* parse_date_range, parse_date_unspecified, parse_date_start, parse_date_end and parse_date are not ported: their only
 * callers are bibtex.pm's _datetime (done in plain C by biber_date's bdate_datetime) and biblatexml.pm (not implemented). */
/* Biber::Utils::date_monthday */
PV *butil_date_monthday(PV *md);
/* Biber::Utils::biber_decode_utf8 (strings are already characters here: NFD) */
PV *butil_biber_decode_utf8(PV *s);
/* Biber::Utils::out($fh, $string): appends NFC(string) to the output */
void butil_out(BStr *fh, PV *string);
/* Biber::Utils::process_comment */
PV *butil_process_comment(PV *comment);
/* Biber::Utils::locale2bcp47 */
PV *butil_locale2bcp47(PV *localestr);
/* Biber::Utils::bcp472locale */
PV *butil_bcp472locale(PV *localestr);
/* Biber::Utils::rangelen */
PV *butil_rangelen(PV *rf);
/* Biber::Utils::match_indices: an array of [match, index] arrays, last first, or undef */
PV *butil_match_indices(PV *regexes, PV *string);
/* Biber::Utils::parse_range: an array of two */
PV *butil_parse_range(PV *rs);
/* Biber::Utils::strip_annotation */
PV *butil_strip_annotation(PV *string);
/* Biber::Utils::parse_range_alt: an array of two, or undef */
PV *butil_parse_range_alt(PV *rs);
/* Biber::Utils::maploopreplace. $MAPUNIQ is a deterministic id here (Biber's Data::Uniqid::suniqid reads the clock and the
 * process id): see biber_utils.c. */
PV *butil_maploopreplace(PV *string, PV *maploop);
/* Biber::Utils::get_transliterator: warns for an invalid pair as Biber does; a valid pair is
 * pl_not_implemented("sorting transliteration (translit)"); undef otherwise */
PV *butil_get_transliterator(PV *target, PV *from, PV *to);
/* Biber::Utils::call_transliterator */
PV *butil_call_transliterator(PV *target, PV *from, PV *to, PV *text);
/* Biber::Utils::gen_initials(@strings): `strings` is the array of the strings; returns an array */
PV *butil_gen_initials(PV *strings);
/* Biber::Utils::join_name_parts */
PV *butil_join_name_parts(PV *parts);
/* Biber::Utils::split_xsv: the fields Text::CSV_XS 1.53 parses (binary, allow_whitespace), an array; on a parse error the
 * array of one undef (fields() after a failed parse). A separator, once given, stays for later calls, as Biber's does. */
PV *butil_split_xsv(PV *string, PV *sep);
/* Biber::Utils::tzformat */
PV *butil_tzformat(PV *tz);
/* Biber::Utils::appendstrict_check */
PV *butil_appendstrict_check(PV *step, PV *orig, PV *val);
/* Biber::Utils::process_backendin: an array, a hash, or undef */
PV *butil_process_backendin(PV *bin);
/* Biber::Utils::xdatarefout */
PV *butil_xdatarefout(PV *xdataref, PV *implicitmarker);
/* Biber::Utils::xdatarefcheck */
PV *butil_xdatarefcheck(PV *val, PV *implicitmarker);
/* Biber::Utils::_bool_norm: K("1") or K("0") */
PV *butil__bool_norm(PV *b);

#endif
