/* nutex-biber, a C port of Biber 2.21 for NuTeX: Artistic License 2.0 (LICENSE), with the notices in NOTICE.
 * Ported from Biber 2.21's lib/Biber/Input/file/bibtex.pm and libbtparse 0.89 (Text::BibTeX 0.89, Gregory P. Ward). */
/* Names as Biber 2.21 parses them, in plain C (biber_name.c): parsename and parsename_x of Biber::Input::file::bibtex, with
 * the parts of libbtparse (Text::BibTeX 0.89: bt_split_name, bt_format_name with the 'l', 'f', 'v' and 'j' formats Biber
 * makes, abbreviation off, BTJ_MAYTIE between tokens) and of Biber::Utils (remove_outer, has_outer, strip_noinit,
 * gen_initials, join_name_parts, split_xsv's Text::CSV_XS) they use.
 *
 * Each function returns what Biber passes to Biber::Entry::Name->new: the parts' strings and initials, the strip flags
 * (parsename) or the per-name options and id (parsename_x), and the messages Biber gives on the way, in order. Strings are
 * UTF-8 Perl character strings; as in Biber, the parts come out in NFD (Text::BibTeX's normalization => 'NFD').
 *
 * Not done here (the caller's, as in Biber): Section->set_np_length for each part (Perl's length of the string, and of the
 * initials joined with ''), only for a string / initials that are true in Perl; expand_option_input on the per-name options;
 * the Name object itself. */
#ifndef NUTEX_TEX_BIBER_NAME_H
#define NUTEX_TEX_BIBER_NAME_H

#include <stdbool.h>
#include <stddef.h>

/* One name part as Name->new receives it: {string => ..., initial => [...]}. Biber sets string and initial together: both
 * undef (present == false) or both defined. */
typedef struct {
    const char *name;     /* the part's name ("family", ...), pointing into a static string or the caller's config */
    bool present;
    char *string;         /* when present */
    char **initials;      /* when present: initial_count strings (the array may be empty) */
    size_t initial_count;
    int strip;            /* parsename only: strip->{part}: -1 undef (part absent), 0 or 1 (outer braces removed) */
} BNamePart;

/* A per-name option of the extended format, as written: the option name lowercased (lc) and its value. */
typedef struct {
    char *name;
    char *value;
} BNameOption;

typedef enum {
    BNAME_MSG_WARN,       /* biber_warn($text) without an entry */
    BNAME_MSG_BTPARSE     /* a line libbtparse writes to stderr (without the newline), e.g. "warning: comma(s) at end of
                           * name (removing)": Biber collects these and reports them after reading the data source as
                           * "BibTeX subsystem: <line>" (a warning, or an error when the line holds "error:") */
} BNameMessageKind;

typedef struct {
    BNameMessageKind kind;
    char *text;
} BNameMessage;

typedef struct {
    BNamePart *parts;           /* parsename: prefix, family, given, suffix (in that order); parsename_x: the data model's
                                 * nameparts, in the order of BNameConfig.nameparts */
    size_t part_count;
    bool has_strip;             /* parsename: Name->new gets strip => {...}; parsename_x: no strip key at all */
    char *hashid;               /* parsename_x: $namec{hashid} (the "id=" value) when it exists, else NULL. Name->new keeps
                                 * it only when true in Perl ("0" is dropped). */
    BNameOption *options;       /* parsename_x: the per-name options in input order, raw (name lowercased, value as
                                 * written); for each, Biber runs expand_option_input and stores the results with later
                                 * ones overwriting earlier ones (%pernameopts) */
    size_t option_count;
    BNameMessage *messages;     /* in order */
    size_t message_count;
} BNameResult;

/* What the two subs read from Biber's configuration and data model. */
typedef struct {
    /* the data model's constant 'nameparts' (biblatex's: prefix, family, suffix, given) */
    const char *const *nameparts;
    size_t namepart_count;
    const char *xnamesep;       /* Biber::Config->getoption('xnamesep'), "=" by default; taken literally (as a regex it is
                                 * interpolated: a value with regex metacharacters is refused by bname_parsename_x) */
    bool fixinits;              /* getoption('fixinits') */
    /* Biber::Utils::strip_noinit($string), applied to each part before its initials are made. NULL: the port in this module,
     * with Biber's default noinit option (\b\p{Ll}{2}\p{Pd}(?=\S) and [\x{2bf}\x{2018}]). Otherwise a function returning
     * a malloc'd string, given `ctx`. */
    char *(*strip_noinit)(void *ctx, const char *string);
    /* exists($CONFIG_SCOPEOPT_BIBLATEX{NAME}{$option}): whether `option` (lowercased) is a per-name option */
    bool (*is_name_option)(void *ctx, const char *option);
    void *ctx;
} BNameConfig;

/* Biber::Input::file::bibtex::parsename($section, $namestr, $fieldname): `namestr` is a name of the list (NFD, as split_list
 * gives it). Returns false only when Biber would not survive the name, with *error malloc'd: libbtparse aborts the whole run
 * on a name that starts with a comma at brace depth 0 after Biber's trimming (", John"). */
bool bname_parsename(const BNameConfig *config, const char *namestr, BNameResult *out, char **error);

/* Biber::Input::file::bibtex::parsename_x($section, $namestr, $fieldname, $key). Returns false only for an xnamesep that
 * this module cannot take literally (*error malloc'd). */
bool bname_parsename_x(const BNameConfig *config, const char *namestr, const char *fieldname, const char *key,
                       BNameResult *out, char **error);

void bname_result_free(BNameResult *r);

/* Biber::Utils::strip_noinit with Biber's default noinit option (exposed for tests and for a caller that wants the default). */
char *bname_strip_noinit_default(const char *string);

#endif
