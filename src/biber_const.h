/* nutex-biber, a C port of Biber 2.21 for NuTeX: Artistic License 2.0 (LICENSE), with the notices in NOTICE.
 * Ported from Biber 2.21's lib/Biber/Constants.pm. */
/* Biber::Constants (Biber/Constants.pm), ported to C over PVs (biber_const.c).
 *
 * Every `our` variable of the package is a global PV of the same shape, (re)made for each run by bconst_init_globals. The
 * data-type checks of %DM_DATATYPES are C functions; the hash bconst_DM_DATATYPES holds their names (so that
 * `exists($DM_DATATYPES{$x})` is pv_exists) and bconst_dm_datatype_call calls one by name.
 *
 * Every function takes NULL as undef. */
#ifndef NUTEX_TEX_BIBER_CONST_H
#define NUTEX_TEX_BIBER_CONST_H

#include "biber_pv.h"

/* ---- scalars ---- */
extern PV *bconst_BCF_VERSION;               /* $BCF_VERSION: '3.11' */
extern PV *bconst_BBL_VERSION;               /* $BBL_VERSION: '3.3' */
extern PV *bconst_BIBER_SORT_FINAL;          /* $BIBER_SORT_FINAL (undef) */
extern PV *bconst_BIBER_SORT_NULL;           /* $BIBER_SORT_NULL (undef) */
extern PV *bconst_BIBER_SUPPRESS_FINAL;      /* $BIBER_SUPPRESS_FINAL (exported, never declared: undef) */
extern PV *bconst_LABEL_FINAL;               /* $LABEL_FINAL (exported, never declared: undef) */
extern PV *bconst_BIBER_CONF_NAME;           /* $BIBER_CONF_NAME: 'biber.conf' */
extern PV *bconst_CONFIG_DEFAULT_BIBER;      /* $CONFIG_DEFAULT_BIBER: option => {content => v} or {option => ...} */
/* $CONFIG_CSV_PARSER: the Text::CSV parser of split_xsv (Biber::Utils), a hash {sep_char => ","}: its separator persists
 * across calls, as the Perl object's does. */
extern PV *bconst_CONFIG_CSV_PARSER;

/* ---- hashes ---- */
extern PV *bconst_YEARDIVISIONS;             /* %YEARDIVISIONS: "21" => 'spring', ... "41" => 'S2' */
extern PV *bconst_RSTRINGS;                  /* %RSTRINGS (empty) */
extern PV *bconst_USEDSTRINGS;               /* %USEDSTRINGS (empty) */
extern PV *bconst_MONTHS;                    /* %MONTHS: jan => '1', ... dec => '12' */
extern PV *bconst_DATAFIELD_SETS;            /* %DATAFIELD_SETS (empty) */
extern PV *bconst_DM_DATATYPES;              /* %DM_DATATYPES: the names of the checks, each mapped to itself */
extern PV *bconst_DS_EXTENSIONS;             /* %DS_EXTENSIONS */
extern PV *bconst_UNIQUENAME_CONTEXTS;       /* %UNIQUENAME_CONTEXTS */
extern PV *bconst_UNIQUENAME_VALUES;         /* %UNIQUENAME_VALUES */
/* %CONFIG_DATE_PARSERS: start => and end => Biber::Date::Format objects, PV hashes blessed "Biber::Date::Format" holding the
 * parser's state as Biber's object does (missing => {month, day, time}, approximate, uncertain, yeardivision, julian,
 * scriptmap => {atos, stoa}). The .bib path parses dates in plain C (biber_date's bdate_datetime), so nothing in the port
 * fills them; they exist because Constants.pm makes them. */
extern PV *bconst_CONFIG_DATE_PARSERS;
extern PV *bconst_CONFIG_META_MARKERS;       /* %CONFIG_META_MARKERS (set by Biber::Config::_initopts) */
extern PV *bconst_CONFIG_DEFAULT_BIBLATEX;   /* %CONFIG_DEFAULT_BIBLATEX */
extern PV *bconst_LOCALE_MAP;                /* %LOCALE_MAP: babel/polyglossia name => BCP47 tag */
extern PV *bconst_LOCALE_MAP_R;              /* %LOCALE_MAP_R: BCP47 tag => name (Perl's last duplicate wins) */
/* $LOCALE_MAP{name} without the PV runtime (no bconst_init_globals needed): the BCP47 tag, or NULL when the map has no such
 * name. */
const char *bconst_locale_map_lookup(const char *name);
extern PV *bconst_CONFIG_OPTSCOPE_BIBLATEX;  /* %CONFIG_OPTSCOPE_BIBLATEX: option => {scope => 1} */
extern PV *bconst_CONFIG_SCOPEOPT_BIBLATEX;  /* %CONFIG_SCOPEOPT_BIBLATEX: scope => {option => 1} */
extern PV *bconst_CONFIG_OPTTYPE_BIBLATEX;   /* %CONFIG_OPTTYPE_BIBLATEX: option => datatype */
extern PV *bconst_CONFIG_BIBLATEX_OPTIONS;   /* %CONFIG_BIBLATEX_OPTIONS: scope => option => {OUTPUT, INPUT} */
extern PV *bconst_CONFIG_OUTPUT_FIELDREPLACE;/* %CONFIG_OUTPUT_FIELDREPLACE (exported, never declared) */
extern PV *bconst_REMOTE_MAP;                /* %REMOTE_MAP (exported, never declared) */

/* (Re)makes every global above, as loading Biber::Constants does. Call before anything else of the run. */
void bconst_init_globals(void);

/* ---- %DM_DATATYPES: each returns K("1") or K("0") ---- */
/* integer: looks_like_number(num($v =~ s/^-//r)) */
PV *bconst_dm_datatype_integer(PV *v, PV *f);
/* name: a Biber::Entry::Names object */
PV *bconst_dm_datatype_name(PV *v, PV *f);
/* range: an array */
PV *bconst_dm_datatype_range(PV *v, PV *f);
/* list: an array */
PV *bconst_dm_datatype_list(PV *v, PV *f);
/* datepart: by the field name (timezone, season, yeardivision, else an integer as above) */
PV *bconst_dm_datatype_datepart(PV *v, PV *f);
/* isbn: Business::ISBN->new($v) gives an object */
PV *bconst_dm_datatype_isbn(PV *v, PV *f);
/* issn: Business::ISSN->new($_) and ->is_valid. Biber's sub reads `$_`, not its argument: every caller in Biber 2.21
 * (DataModel::check_data_constraints) calls it inside `foreach (...)` with $_ equal to the argument, so `v` is used. */
PV *bconst_dm_datatype_issn(PV *v, PV *f);
/* ismn: Business::ISMN->new($_) and ->is_valid (the same `$_` note as issn) */
PV *bconst_dm_datatype_ismn(PV *v, PV *f);
/* default: not a reference */
PV *bconst_dm_datatype_default(PV *v, PV *f);
/* $DM_DATATYPES{$datatype}->($v, $f); a name that is not in %DM_DATATYPES is an internal error (pl_die). */
PV *bconst_dm_datatype_call(PV *datatype, PV *v, PV *f);

/* Unicode::UCD::num($s) (Perl 5.38, Unicode 15.0): the numeric value of a one-character string with a numeric value, or of
 * a string of decimal digits of one script; undef otherwise. Integers are written as Perl writes them, fractions as Perl's
 * %.15g. */
PV *bconst_ucd_num(PV *s);

#endif
