/* nutex-biber, a C port of Biber 2.21 for NuTeX: Artistic License 2.0 (LICENSE), with the notices in NOTICE.
 * Ported from Biber 2.21's lib/Biber/Date/Format.pm, lib/Biber/Utils.pm and lib/Biber/Input/file/bibtex.pm. */
/* Dates as Biber 2.21 parses them, in plain C (biber_date.c).
 *
 * Three levels, each exactly one piece of Biber:
 *   bdate_parse_datetime  Biber::Date::Format: $parser->init, then $parser->parse_datetime($string) inside parse_date's eval
 *                         (DateTime::Format::Builder over DateTime 1.65 and DateTime::TimeZone 2.62), with the parser's
 *                         meta-information (missing parts, approximate, uncertain, yeardivision, the numeral-script map).
 *   bdate_parse_date      Biber::Utils::parse_date: the above, '..' and empty strings, and the Julian conversion
 *                         (DateTime::Calendar::Julian 0.107) when the julian option is set.
 *   bdate_datetime        Biber::Input::file::bibtex::_datetime with parse_date_range and parse_date_unspecified: the
 *                         ordered list of fields it sets on the entry and the warnings it gives.
 * Strings are UTF-8 Perl character strings. Nothing here reads past a string's NUL or keeps pointers to the caller's text. */
#ifndef NUTEX_TEX_BIBER_DATE_H
#define NUTEX_TEX_BIBER_DATE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* The time zone of a parsed DateTime. */
typedef enum {
    BDATE_TZ_FLOATING,   /* no zone given: Biber ignores floating zones */
    BDATE_TZ_UTC,        /* "Z", "+00:00" or "-00:00": DateTime::TimeZone::UTC, whose name is "UTC" */
    BDATE_TZ_OFFSET      /* DateTime::TimeZone::OffsetOnly; its name is in tz_name ("+0530") */
} BDateZone;

/* A numeral-script mapping of Biber::Date::Format (its {scriptmap}{atos}): `arabic` (ASCII digits) -> `script` (the digits
 * as written). */
typedef struct {
    char *arabic;
    char *script;
} BDateScript;

/* The DateTime object Biber reads, and the Biber::Date::Format parser's state after the parse. */
typedef struct {
    bool ok;                    /* false: parse_datetime failed (Perl: undef from the eval); the rest is then meaningless */
    /* DateTime's fields (local time; for a Julian date, those of the DateTime::Calendar::Julian object) */
    int64_t year;               /* astronomical: 0 is 1 BCE, -44 is 45 BCE */
    int month;                  /* 1..12 (1 when missing, as DateTime defaults it) */
    int day;                    /* 1..31 (1 when missing) */
    int hour;
    int minute;
    int second;                 /* 0..60 (60 only on a real leap second) */
    BDateZone zone;
    char tz_name[16];           /* the zone's name: "UTC", "+0530", "-1200", "+053015"; "floating" when floating */
    /* the Biber::Date::Format parser's state: ->missing('month' | 'day' | 'time'), ->approximate, ->uncertain, ->julian */
    bool missing_month;
    bool missing_day;
    bool missing_time;
    bool approximate;
    bool uncertain;
    bool julian;                /* set by bdate_parse_date when it converted the date to the Julian calendar */
    bool has_yeardivision;      /* the parser's {yeardivision} key exists (a 2x/3x/4x code was given) */
    const char *yeardivision;   /* ->yeardivision: "spring" .. "S2", or NULL (Perl undef) for an unknown code (20, 2x
                                 * codes other than 21..41) — then the date is still the bare year */
    BDateScript *scripts;       /* {scriptmap}{atos}, in the order Biber inserts the keys */
    size_t script_count;
} BDate;

/* Biber::Date::Format->init then ->parse_datetime($string), as parse_date runs it inside `eval`. Fills *out (out->ok tells
 * whether a DateTime came back). Returns false only for what is not implemented, with *error set to a malloc'd message:
 * a run of more than 18 digits (Perl would compute with floating-point numbers there). Call bdate_free on *out in all cases. */
bool bdate_parse_datetime(const char *string, BDate *out, char **error);

/* Biber::Date::Format::resolvescript($dp): the digits as the source wrote them for an ASCII number string, or `arabic` itself.
 * The returned pointer is `arabic` or one of d's strings. */
const char *bdate_resolvescript(const BDate *d, const char *arabic);

/* The options parse_date reads: getblxoption(undef, 'julian') and getblxoption(undef, 'gregorianstart'). */
typedef struct {
    bool julian;
    const char *gregorianstart;   /* "YYYY-MM-DD" (biblatex's default is "1582-10-15"); NULL means that default */
} BDateOptions;

/* What parse_date returns. */
typedef enum {
    BDATE_UNDEF,    /* undef: the string did not parse */
    BDATE_ZERO,     /* 0: an empty (or undef) string, or "..": an open end */
    BDATE_OBJECT    /* a DateTime object, in *out */
} BDateKind;

/* Biber::Utils::parse_date($CONFIG_DATE_PARSERS{start or end}, $string): `string` NULL is Perl's undef. The Julian
 * conversion happens when options->julian is set, month and day are both given, and the date is before gregorianstart.
 * Returns false (with *error malloc'd) for what is not implemented (see bdate_parse_datetime) or a gregorianstart that is not
 * YYYY-MM-DD in ASCII digits (Biber dies inside DateTime->new there). Call bdate_free on *out in all cases. */
bool bdate_parse_date(const BDateOptions *options, const char *string, BDateKind *kind, BDate *out, char **error);

void bdate_free(BDate *d);

/* One thing _datetime does to the entry, in order. */
typedef enum {
    BDATE_SET_FIELD,       /* $bibentry->set_field(name, value) */
    BDATE_SET_DATAFIELD    /* $bibentry->set_datafield(name, value) */
} BDateSetKind;

typedef struct {
    BDateSetKind kind;
    char *name;
    char *value;           /* never undef: every value Biber sets here is a defined string ("" for an open end) */
} BDateSet;

/* A warning, in order: biber_warn($text, $bibentry) when with_entry, else biber_warn($text). */
typedef struct {
    char *text;
    bool with_entry;
} BDateWarning;

typedef struct {
    BDateSet *sets;
    size_t set_count;
    BDateWarning *warnings;
    size_t warning_count;
} BDateResult;

/* The arguments of _datetime, as the glue reads them from Biber's objects. */
typedef struct {
    const char *field;        /* the date field: "date", "origdate", "urldate", "eventdate", ... (ends in "date") */
    const char *value;        /* $entry->get($field) (NFD; NULL for undef) */
    const char *entrytype;    /* $bibentry->get_field('entrytype') */
    const char *key;          /* the citation key */
    const char *datasource;   /* $section->get_keytods($key) */
    const char *entry_year;   /* $entry->get('year') of the Text::BibTeX entry, or NULL; read only when field is "date" */
    const char *entry_month;  /* $entry->get('month'), or NULL; read only when field is "date" */
} BDateInput;

/* Biber::Input::file::bibtex::_datetime (it always returns nothing). Fills *out with the field sets and warnings in Biber's
 * order. Returns false (with *error malloc'd) only for what is not implemented (see bdate_parse_date); *out is then empty.
 * Call bdate_result_free on *out in all cases. */
bool bdate_datetime(const BDateOptions *options, const BDateInput *input, BDateResult *out, char **error);

void bdate_result_free(BDateResult *r);

#endif
