/* nutex-biber, a C port of Biber 2.21 for NuTeX: Artistic License 2.0 (LICENSE), with the notices in NOTICE.
 * Ported from Biber 2.21's lib/Biber/Constants.pm. */
/* Biber::Constants (Biber/Constants.pm) over PVs: see biber_const.h. */
#include "biber_core.h"
#include "biber_uni.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "biber_const_nv.h"

PV *bconst_BCF_VERSION;
PV *bconst_BBL_VERSION;
PV *bconst_BIBER_SORT_FINAL;
PV *bconst_BIBER_SORT_NULL;
PV *bconst_BIBER_SUPPRESS_FINAL;
PV *bconst_LABEL_FINAL;
PV *bconst_BIBER_CONF_NAME;
PV *bconst_CONFIG_DEFAULT_BIBER;
PV *bconst_CONFIG_CSV_PARSER;
PV *bconst_YEARDIVISIONS;
PV *bconst_RSTRINGS;
PV *bconst_USEDSTRINGS;
PV *bconst_MONTHS;
PV *bconst_DATAFIELD_SETS;
PV *bconst_DM_DATATYPES;
PV *bconst_DS_EXTENSIONS;
PV *bconst_UNIQUENAME_CONTEXTS;
PV *bconst_UNIQUENAME_VALUES;
PV *bconst_CONFIG_DATE_PARSERS;
PV *bconst_CONFIG_META_MARKERS;
PV *bconst_CONFIG_DEFAULT_BIBLATEX;
PV *bconst_LOCALE_MAP;
PV *bconst_LOCALE_MAP_R;
PV *bconst_CONFIG_OPTSCOPE_BIBLATEX;
PV *bconst_CONFIG_SCOPEOPT_BIBLATEX;
PV *bconst_CONFIG_OPTTYPE_BIBLATEX;
PV *bconst_CONFIG_BIBLATEX_OPTIONS;
PV *bconst_CONFIG_OUTPUT_FIELDREPLACE;
PV *bconst_REMOTE_MAP;

/* ---- tables ---- */

typedef struct {
    const char *key;
    const char *value;
} Pair;

static PV *hash_of(const Pair *pairs, size_t count) {
    PV *h = pv_hash();
    for (size_t i = 0; i < count; ++i) {
        /* A later duplicate replaces an earlier one, as in a Perl hash list assignment. */
        pv_set(h, pairs[i].key, pv_str(pairs[i].value));
    }
    return h;
}

#define COUNT(a) (sizeof(a) / sizeof((a)[0]))

static const Pair YEARDIVISIONS[] = {
    {"21", "spring"}, {"22", "summer"}, {"23", "autumn"}, {"24", "winter"}, {"25", "springN"}, {"26", "summerN"},
    {"27", "autumnN"}, {"28", "winterN"}, {"29", "springS"}, {"30", "summerS"}, {"31", "autumnS"}, {"32", "winterS"},
    {"33", "Q1"}, {"34", "Q2"}, {"35", "Q3"}, {"36", "Q4"}, {"37", "QD1"}, {"38", "QD2"}, {"39", "QD3"}, {"40", "S1"},
    {"41", "S2"},
};

static const Pair MONTHS[] = {
    {"jan", "1"}, {"feb", "2"}, {"mar", "3"}, {"apr", "4"}, {"may", "5"}, {"jun", "6"},
    {"jul", "7"}, {"aug", "8"}, {"sep", "9"}, {"oct", "10"}, {"nov", "11"}, {"dec", "12"},
};

static const Pair DS_EXTENSIONS[] = {
    {"bbl", "bbl"}, {"bblxml", "bblxml"}, {"bibtex", "bib"}, {"biblatexml", "bltxml"},
};

static const Pair UNIQUENAME_CONTEXTS[] = {
    {"false", "none"}, {"init", "init"}, {"full", "initorfull"}, {"allinit", "init"}, {"allfull", "initorfull"},
    {"mininit", "init"}, {"minfull", "initorfull"}, {"minyearinit", "init"}, {"minyearfull", "initorfull"},
};

static const Pair UNIQUENAME_VALUES[] = {
    {"none", "0"}, {"init", "1"}, {"full", "2"},
};

static const Pair CONFIG_DEFAULT_BIBLATEX[] = {
    {"sortingtemplatename", "tool"}, {"useauthor", "1"}, {"useeditor", "1"}, {"usetranslator", "1"},
    {"maxbibnames", "100"}, {"maxitems", "100"}, {"minbibnames", "100"}, {"maxalphanames", "100"},
    {"maxcitenames", "100"}, {"maxsortnames", "100"}, {"minalphanames", "100"}, {"mincitenames", "100"},
    {"minsortnames", "100"}, {"minitems", "100"}, {"useprefix", "0"},
};

static const Pair LOCALE_MAP[] = {
    {"acadian", "fr-CA"}, {"american", "en-US"}, {"australian", "en-AU"}, {"afrikaans", "af-ZA"},
    {"albanian", "sq-AL"}, {"amharic", "am-ET"}, {"arabic", "ar-001"}, {"armenian", "hy-AM"},
    {"asturian", "ast-ES"}, {"austrian", "de-AT"}, {"bahasa", "id-ID"}, {"bahasai", "id-ID"},
    {"bahasam", "id-ID"}, {"basque", "eu-ES"}, {"bengali", "bn-BD"}, {"bgreek", "el-GR"},
    {"brazil", "pt-BR"}, {"brazilian", "pt-BR"}, {"breton", "br-FR"}, {"british", "en-GB"},
    {"bulgarian", "bg-BG"}, {"canadian", "en-CA"}, {"canadien", "fr-CA"}, {"catalan", "ca-AD"},
    {"coptic", "cop"}, {"croatian", "hr-HR"}, {"czech", "cs-CZ"}, {"danish", "da-DK"},
    {"divehi", "dv-MV"}, {"dutch", "nl-NL"}, {"english", "en-US"}, {"esperanto", "eo-001"},
    {"estonian", "et-EE"}, {"ethiopia", "am-ET"}, {"farsi", "fa-IR"}, {"finnish", "fi-FI"},
    {"francais", "fr-FR"}, {"french", "fr-FR"}, {"frenchle", "fr-FR"}, {"friulan", "fur-IT"},
    {"galician", "gl-ES"}, {"german", "de-DE"}, {"germanb", "de-DE"}, {"greek", "el-GR"},
    {"hebrew", "he-IL"}, {"hindi", "hi-IN"}, {"ibygreek", "el-CY"}, {"icelandic", "is-IS"},
    {"indon", "id-ID"}, {"indonesia", "id-ID"}, {"interlingua", "ia-FR"}, {"irish", "ga-IE"},
    {"italian", "it-IT"}, {"japanese", "ja-JP"}, {"kannada", "kn-IN"}, {"lao", "lo-LA"},
    {"latin", "la-Latn"}, {"latvian", "lv-LV"}, {"lithuanian", "lt-LT"}, {"lowersorbian", "dsb-DE"},
    {"lsorbian", "dsb-DE"}, {"magyar", "hu-HU"}, {"malay", "id-ID"}, {"malayalam", "ml-IN"},
    {"marathi", "mr-IN"}, {"meyalu", "id-ID"}, {"mongolian", "mn-Cyrl"}, {"naustrian", "de-AT"},
    {"newzealand", "en-NZ"}, {"ngerman", "de-DE"}, {"nko", "ha-NG"}, {"norsk", "nb-NO"},
    {"norwegian", "nn-NO"}, {"nynorsk", "nn-NO"}, {"occitan", "oc-FR"}, {"piedmontese", "pms-IT"},
    {"pinyin", "pny"}, {"polish", "pl-PL"}, {"polutonikogreek", "el-GR"}, {"portuges", "pt-PT"},
    {"portuguese", "pt-PT"}, {"romanian", "ro-RO"}, {"romansh", "rm-CH"}, {"russian", "ru-RU"},
    {"samin", "se-NO"}, {"sanskrit", "sa-IN"}, {"scottish", "gd-GB"}, {"serbian", "sr-Latn"},
    {"serbianc", "sr-Cyrl"}, {"slovak", "sk-SK"}, {"slovene", "sl-SI"}, {"slovenian", "sl-SI"},
    {"spanish", "es-ES"}, {"swedish", "sv-SE"}, {"swiss", "de-CH"}, {"swissgerman", "de-CH"},
    {"nswissgerman", "de-CH"}, {"syriac", "syc"}, {"tamil", "ta-IN"}, {"telugu", "te-IN"},
    {"thai", "th-TH"}, {"thaicjk", "th-TH"}, {"tibetan", "bo-CN"}, {"turkish", "tr-TR"},
    {"turkmen", "tk-TM"}, {"ukrainian", "uk-UA"}, {"urdu", "ur-IN"}, {"UKenglish", "en-UK"},
    {"uppersorbian", "hsb-DE"}, {"USenglish", "en-US"}, {"usorbian", "hsb-DE"}, {"vietnamese", "vi-VN"},
    {"welsh", "cy-GB"},
};

const char *bconst_locale_map_lookup(const char *name) {
    /* the last pair of a name wins, as in the hash */
    const char *found = NULL;
    for (size_t i = 0; i < COUNT(LOCALE_MAP); ++i) {
        if (strcmp(LOCALE_MAP[i].key, name) == 0) {
            found = LOCALE_MAP[i].value;
        }
    }
    return found;
}

/* In Biber's source 'en-US' appears three times and 'fr-CA' twice: the last of each wins ('english', 'canadien'). */
static const Pair LOCALE_MAP_R[] = {
    {"af", "afrikaans"}, {"af-ZA", "afrikaans"}, {"am", "ethiopia"}, {"am-ET", "amharic"},
    {"ar", "arabic"}, {"ar-001", "arabic"}, {"ast", "asturian"}, {"ast-ES", "asturian"},
    {"bg", "bulgarian"}, {"bg-BG", "bulgarian"}, {"bn", "bengali"}, {"bn-BD", "bengali"},
    {"bo", "tibetan"}, {"bo-CN", "tibetan"}, {"br", "breton"}, {"br-FR", "breton"},
    {"ca", "catalan"}, {"ca-AD", "catalan"}, {"ca-ES", "catalan"}, {"cop", "coptic"},
    {"cs", "czech"}, {"cs-CZ", "czech"}, {"cy", "welsh"}, {"cy-GB", "welsh"},
    {"da", "danish"}, {"da-DK", "danish"}, {"de-1996", "ngerman"}, {"de-AT", "austrian"},
    {"de-AT-1996", "naustrian"}, {"de-CH", "swissgerman"}, {"de-CH-1996", "nswissgerman"}, {"de-DE", "german"},
    {"de-DE-1996", "ngerman"}, {"dsb", "lowersorbian"}, {"dsb-DE", "lowersorbian"}, {"dv", "divehi"},
    {"dv-MV", "divehi"}, {"el", "greek"}, {"el-CY", "ibygreek"}, {"el-GR", "greek"},
    {"en", "english"}, {"en-AU", "australian"}, {"en-CA", "canadian"}, {"en-UK", "UKenglish"},
    {"en-GB", "british"}, {"en-NZ", "newzealand"}, {"en-US", "USenglish"}, {"en-US", "american"},
    {"en-US", "english"}, {"eo", "esperanto"}, {"eo-001", "esperanto"}, {"es", "spanish"},
    {"es-ES", "spanish"}, {"et", "estonian"}, {"et-EE", "estonian"}, {"eu", "basque"},
    {"eu-ES", "basque"}, {"fa", "farsi"}, {"fa-IR", "farsi"}, {"fi", "finnish"},
    {"fi-FI", "finnish"}, {"fr", "french"}, {"fr-CA", "acadian"}, {"fr-CA", "canadien"},
    {"fr-FR", "french"}, {"fur", "friulan"}, {"fur-IT", "friulan"}, {"ga", "irish"},
    {"ga-IE", "irish"}, {"gd", "scottish"}, {"gd-GB", "scottish"}, {"gl", "galician"},
    {"gl-ES", "galician"}, {"ha", "nko"}, {"ha-NG", "nko"}, {"he", "hebrew"},
    {"he-IL", "hebrew"}, {"hi", "hindi"}, {"hi-IN", "hindi"}, {"hr", "croatian"},
    {"hr-HR", "croatian"}, {"hsb", "uppersorbian"}, {"hsb-DE", "uppersorbian"}, {"hu", "magyar"},
    {"hu-HU", "magyar"}, {"hy", "armenian"}, {"hy-AM", "armenian"}, {"ia", "interlingua"},
    {"ia-FR", "interlingua"}, {"id", "indonesia"}, {"is", "icelandic"}, {"is-IS", "icelandic"},
    {"it", "italian"}, {"it-IT", "italian"}, {"ja", "japanese"}, {"ja-JP", "japanese"},
    {"kn", "kannada"}, {"kn-IN", "kannada"}, {"lo", "lao"}, {"lo-LA", "lao"},
    {"lt", "lithuanian"}, {"lt-LT", "lithuanian"}, {"lv", "latvian"}, {"lv-LV", "latvian"},
    {"ml", "malayalam"}, {"ml-IN", "malayalam"}, {"mn", "mongolian"}, {"mn-Cyrl", "mongolian"},
    {"mr", "marathi"}, {"mr-IN", "marathi"}, {"nb", "norsk"}, {"nb-NO", "norsk"},
    {"nl", "dutch"}, {"nl-NL", "dutch"}, {"nn", "nynorsk"}, {"nn-NO", "nynorsk"},
    {"oc", "occitan"}, {"oc-FR", "occitan"}, {"pl", "polish"}, {"pl-PL", "polish"},
    {"pms", "piedmontese"}, {"pms-IT", "piedmontese"}, {"pny", "pinyin"}, {"pt", "portuguese"},
    {"pt-BR", "brazilian"}, {"pt-PT", "portuguese"}, {"rm", "romansh"}, {"rm-CH", "romansh"},
    {"ro", "romanian"}, {"ro-RO", "romanian"}, {"ru", "russian"}, {"ru-RU", "russian"},
    {"sa", "sanskrit"}, {"sa-IN", "sanskrit"}, {"se", "samin"}, {"se-NO", "samin"},
    {"sk", "slovak"}, {"sk-SK", "slovak"}, {"sl", "slovenian"}, {"sl-SI", "slovenian"},
    {"sq", "albanian"}, {"sq-AL", "albanian"}, {"sr", "serbian"}, {"sr-Cyrl", "serbian"},
    {"sr-Latn", "latin"}, {"sv", "swedish"}, {"sv-SE", "swedish"}, {"syc", "syriac"},
    {"ta", "tamil"}, {"ta-IN", "tamil"}, {"te", "telugu"}, {"te-IN", "telugu"},
    {"th", "thai"}, {"th-TH", "thai"}, {"tk", "turkmen"}, {"tk-TM", "turkmen"},
    {"tr", "turkish"}, {"tr-TR", "turkish"}, {"uk", "ukrainian"}, {"uk-UA", "ukrainian"},
    {"ur", "urdu"}, {"ur-IN", "urdu"}, {"vi", "vietnamese"}, {"vi-VN", "vietnamese"},
};

/* The simple ({content => value}) options of $CONFIG_DEFAULT_BIBER, in Biber's source order. */
static const Pair DEFAULT_BIBER_CONTENT[] = {
    {"annotation_marker", "+an"},
    {"clrmacros", "0"},
    {"graph", "0"},
    {"debug", "0"},
    {"dieondatamodel", "0"},
    {"decodecharsset", "base"},
    {"fixinits", "0"},
    {"glob_datasources", "0"},
    {"input_encoding", "UTF-8"},
    {"input_format", "bibtex"},
    {"isbn10", "0"},
    {"isbn13", "0"},
    {"isbn_normalise", "0"},
    {"listsep", "and"},
    {"mincrossrefs", "2"},
    {"minxrefs", "2"},
    {"named_annotation_marker", ":"},
    {"namesep", "and"},
    {"no_bblxml_schema", "0"},
    {"no_bltxml_schema", "0"},
    {"no_default_datamodel", "0"},
    {"nodieonerror", "0"},
    {"nolog", "0"},
    {"noskipduplicates", "0"},
    {"nostdmacros", "0"},
    {"onlylog", "0"},
    {"others_string", "others"},
    {"output_align", "0"},
    {"output_all_macrodefs", "0"},
    {"output_annotation_marker", "+an"},
    {"output_named_annotation_marker", ":"},
    {"output_encoding", "UTF-8"},
    {"output_field_order", "options,abstract,names,lists,dates"},
    {"output_format", "bbl"},
    {"output_indent", "2"},
    {"output_fieldcase", "upper"},
    {"output_legacy_dates", "0"},
    {"output_listsep", "and"},
    {"output_namesep", "and"},
    {"output_no_macrodefs", "0"},
    {"output_resolve_xdata", "0"},
    {"output_resolve_crossrefs", "0"},
    {"output_resolve_sets", "0"},
    {"output_safechars", "0"},
    {"output_safecharsset", "base"},
    {"output_xdatamarker", "xdata"},
    {"output_xdatasep", "-"},
    {"output_xnamesep", "="},
    {"quiet", "0"},
    {"remove_tmp_dir", "1"},
    {"sortdebug", "0"},
    {"sortcase", "1"},
    {"sortupper", "1"},
    {"strip_comments", "0"},
    {"tool", "0"},
    {"tool_noremove_missing_dependants", "0"},
    {"trace", "0"},
    {"nouri_encode", "0"},
    {"validate_bblxml", "0"},
    {"validate_bltxml", "0"},
    {"validate_config", "0"},
    {"validate_control", "0"},
    {"validate_datamodel", "0"},
    {"winunicode", "0"},
    {"wraplines", "0"},
    {"xdatamarker", "xdata"},
    {"xdatasep", "-"},
    {"xnamesep", "="},
    {"xsvsep", "\\s*,\\s*"},
};

static PV *content(const char *value) {
    PV *h = pv_hash();
    pv_set(h, "content", pv_str(value));
    return h;
}

static PV *value_item(const char *name, const char *value) {
    PV *h = pv_hash();
    if (name != NULL) {
        pv_set(h, "name", pv_str(name));
    }
    pv_set(h, "value", pv_str(value));
    return h;
}

static PV *make_default_biber(void) {
    PV *d = pv_hash();
    for (size_t i = 0; i < COUNT(DEFAULT_BIBER_CONTENT); ++i) {
        pv_set(d, DEFAULT_BIBER_CONTENT[i].key, content(DEFAULT_BIBER_CONTENT[i].value));
    }

    /* collate_options => { option => {level => 4, variable => 'non-ignorable', normalization => 'prenormalized'} } */
    PV *collate = pv_hash();
    pv_set(collate, "level", pv_str("4"));
    pv_set(collate, "variable", pv_str("non-ignorable"));
    pv_set(collate, "normalization", pv_str("prenormalized"));
    PV *collate_option = pv_hash();
    pv_set(collate_option, "option", collate);
    pv_set(d, "collate_options", collate_option);

    /* dot_include => { option => {section => 1, xdata => 1, crossref => 1, xref => 1 } } */
    PV *dot = pv_hash();
    pv_set(dot, "section", pv_str("1"));
    pv_set(dot, "xdata", pv_str("1"));
    pv_set(dot, "crossref", pv_str("1"));
    pv_set(dot, "xref", pv_str("1"));
    PV *dot_option = pv_hash();
    pv_set(dot_option, "option", dot);
    pv_set(d, "dot_include", dot_option);

    /* noinit => { option => [ {value => q/\b\p{Ll}{2}\p{Pd}(?=\S)/}, {value => q/[\x{2bf}\x{2018}]/} ] } */
    PV *noinit = pv_array();
    pv_push(noinit, value_item(NULL, "\\b\\p{Ll}{2}\\p{Pd}(?=\\S)"));
    pv_push(noinit, value_item(NULL, "[\\x{2bf}\\x{2018}]"));
    PV *noinit_option = pv_hash();
    pv_set(noinit_option, "option", noinit);
    pv_set(d, "noinit", noinit_option);

    /* nolabel => { option => [ {value => q/[\p{Pc}\p{Ps}\p{Pe}\p{Pi}\p{Pf}\p{Po}\p{S}\p{C}]+/} ] } */
    PV *nolabel = pv_array();
    pv_push(nolabel, value_item(NULL, "[\\p{Pc}\\p{Ps}\\p{Pe}\\p{Pi}\\p{Pf}\\p{Po}\\p{S}\\p{C}]+"));
    PV *nolabel_option = pv_hash();
    pv_set(nolabel_option, "option", nolabel);
    pv_set(d, "nolabel", nolabel_option);

    /* nosort => { option => [ { name => 'setnames', value => q/\A\p{L}{2}\p{Pd}(?=\S)/ },
     *                         { name => 'setnames', value => q/[\x{2bf}\x{2018}]/ } ] } */
    PV *nosort = pv_array();
    pv_push(nosort, value_item("setnames", "\\A\\p{L}{2}\\p{Pd}(?=\\S)"));
    pv_push(nosort, value_item("setnames", "[\\x{2bf}\\x{2018}]"));
    PV *nosort_option = pv_hash();
    pv_set(nosort_option, "option", nosort);
    pv_set(d, "nosort", nosort_option);
    return d;
}

static PV *date_parser(void) {
    return pv_bless(pv_hash(), "Biber::Date::Format");
}

static const char *const DATATYPE_NAMES[] = {
    "integer", "name", "range", "list", "datepart", "isbn", "issn", "ismn", "default",
};

void bconst_init_globals(void) {
    bconst_BCF_VERSION = pv_str("3.11");
    bconst_BBL_VERSION = pv_str("3.3");
    bconst_BIBER_SORT_FINAL = pv_undef();
    bconst_BIBER_SORT_NULL = pv_undef();
    bconst_BIBER_SUPPRESS_FINAL = pv_undef();
    bconst_LABEL_FINAL = pv_undef();
    bconst_BIBER_CONF_NAME = pv_str("biber.conf");
    bconst_YEARDIVISIONS = hash_of(YEARDIVISIONS, COUNT(YEARDIVISIONS));
    bconst_RSTRINGS = pv_hash();
    bconst_USEDSTRINGS = pv_hash();
    bconst_MONTHS = hash_of(MONTHS, COUNT(MONTHS));
    bconst_DATAFIELD_SETS = pv_hash();
    bconst_DM_DATATYPES = pv_hash();
    for (size_t i = 0; i < COUNT(DATATYPE_NAMES); ++i) {
        pv_set(bconst_DM_DATATYPES, DATATYPE_NAMES[i], pv_str(DATATYPE_NAMES[i]));
    }
    bconst_DS_EXTENSIONS = hash_of(DS_EXTENSIONS, COUNT(DS_EXTENSIONS));
    bconst_UNIQUENAME_CONTEXTS = hash_of(UNIQUENAME_CONTEXTS, COUNT(UNIQUENAME_CONTEXTS));
    bconst_UNIQUENAME_VALUES = hash_of(UNIQUENAME_VALUES, COUNT(UNIQUENAME_VALUES));
    bconst_CONFIG_DEFAULT_BIBER = make_default_biber();
    bconst_CONFIG_CSV_PARSER = pv_hash();
    pv_set(bconst_CONFIG_CSV_PARSER, "sep_char", pv_str(","));
    bconst_CONFIG_DATE_PARSERS = pv_hash();
    pv_set(bconst_CONFIG_DATE_PARSERS, "start", date_parser());
    pv_set(bconst_CONFIG_DATE_PARSERS, "end", date_parser());
    bconst_CONFIG_META_MARKERS = pv_hash();
    bconst_CONFIG_DEFAULT_BIBLATEX = hash_of(CONFIG_DEFAULT_BIBLATEX, COUNT(CONFIG_DEFAULT_BIBLATEX));
    bconst_LOCALE_MAP = hash_of(LOCALE_MAP, COUNT(LOCALE_MAP));
    bconst_LOCALE_MAP_R = hash_of(LOCALE_MAP_R, COUNT(LOCALE_MAP_R));
    bconst_CONFIG_OPTSCOPE_BIBLATEX = pv_hash();
    bconst_CONFIG_SCOPEOPT_BIBLATEX = pv_hash();
    bconst_CONFIG_OPTTYPE_BIBLATEX = pv_hash();
    bconst_CONFIG_BIBLATEX_OPTIONS = pv_hash();
    bconst_CONFIG_OUTPUT_FIELDREPLACE = pv_hash();
    bconst_REMOTE_MAP = pv_hash();
}

/* ---- Unicode::UCD::num ---- */

/* The numeric value of `cp`: false when it has none. */
static bool nv_lookup(uint32_t cp, long long *value, long long *den) {
    size_t lo = 0;
    size_t hi = COUNT(bconst_nv_ranges);
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        const BconstNvRange *r = &bconst_nv_ranges[mid];
        if (cp < r->start) {
            hi = mid;
        } else if (cp > r->end) {
            lo = mid + 1;
        } else {
            if (r->den == 0) {
                *value = r->value + (long long)(cp - r->start);
                *den = 0;
            } else {
                *value = r->value;
                *den = r->den;
            }
            return true;
        }
    }
    return false;
}

PV *bconst_ucd_num(PV *s) {
    if (!pv_is_str(s)) {
        return pv_undef();
    }
    const char *p = pv_s(s);
    size_t n = pv_len(s);
    if (n == 0) {
        return pv_undef();
    }
    size_t pos = 0;
    uint32_t first = bu_decode(p, n, &pos);
    long long value = 0;
    long long den = 0;
    if (!nv_lookup(first, &value, &den)) {
        return pv_undef();
    }
    if (pos == n) {
        /* One character: its value, a fraction as Perl's NV $rational[0] / $rational[1] prints. */
        if (den != 0) {
            return pl_num_str((double)value / (double)den);
        }
        return pv_int(value);
    }
    /* Longer: it must be decimal digits (`return if $string =~ / ^ \D /x`), all of the first one's block of ten. */
    if (!bu_is_digit(first)) {
        return pv_undef();
    }
    long long zero = (long long)first - value;
    /* Perl's $value = $value * 10 + $digit is integer arithmetic until it overflows, then floating point. */
    bool floating = false;
    double fvalue = 0;
    while (pos < n) {
        uint32_t c = bu_decode(p, n, &pos);
        long long digit = (long long)c - zero;
        if (digit < 0 || digit > 9) {
            return pv_undef();
        }
        if (!floating && value > (INT64_MAX - digit) / 10) {
            floating = true;
            fvalue = (double)value;
        }
        if (floating) {
            fvalue = fvalue * 10 + (double)digit;
        } else {
            value = value * 10 + digit;
        }
    }
    if (floating) {
        return pl_num_str(fvalue);
    }
    return pv_int(value);
}

/* ---- %DM_DATATYPES ---- */

static PV *yes(void) {
    return K("1");
}

static PV *no(void) {
    return K("0");
}

/* `$v =~ s/^-//r` */
static PV *strip_minus(PV *v) {
    const char *p = pv_s(v);
    size_t n = pv_len(v);
    if (n > 0 && p[0] == '-') {
        return pv_strn(p + 1, n - 1);
    }
    return v;
}

PV *bconst_dm_datatype_integer(PV *v, PV *f) {
    (void)f;
    /* A reference stringifies as "ARRAY(0x...)", which has no numeric value. */
    if (!pv_is_str(v) && pv_defined(v)) {
        return no();
    }
    /* num() returns a number or undef: looks_like_number is true exactly when it is defined. */
    if (pv_defined(bconst_ucd_num(strip_minus(v)))) {
        return yes();
    }
    return no();
}

PV *bconst_dm_datatype_name(PV *v, PV *f) {
    (void)f;
    if (pv_isa(v, "Biber::Entry::Names")) {
        return yes();
    }
    return no();
}

PV *bconst_dm_datatype_range(PV *v, PV *f) {
    (void)f;
    if (pv_is_array(v)) {
        return yes();
    }
    return no();
}

PV *bconst_dm_datatype_list(PV *v, PV *f) {
    (void)f;
    if (pv_is_array(v)) {
        return yes();
    }
    return no();
}

PV *bconst_dm_datatype_datepart(PV *v, PV *f) {
    if (pl_match(f, "timezone$", "")) {
        /* ISO 8601: <time>Z, <time>±hh:mm, <time>±hhmm, <time>±hh */
        if (!(pv_eq(v, "Z") || pl_match(v, "^[+-]\\d\\d(?:\\\\bibtzminsep\\s)?(?:\\d\\d)?$", ""))) {
            return no();
        }
    } else if (pl_match(f, "season$", "")) { /* LEGACY */
        if (!pl_match(v, "(?:winter|spring|summer|autumn)", "")) {
            return no();
        }
    } else if (pl_match(f, "yeardivision$", "")) {
        bool found = false;
        for (size_t i = 0; i < pv_keys_count(bconst_YEARDIVISIONS); ++i) {
            if (pl_eq(v, pv_value_at(bconst_YEARDIVISIONS, i))) {
                found = true;
                break;
            }
        }
        if (!found) {
            return no();
        }
    } else {
        /* num() doesn't like negatives */
        if (!pv_is_str(v) && pv_defined(v)) {
            return no();
        }
        if (!pv_defined(bconst_ucd_num(strip_minus(v)))) {
            return no();
        }
    }
    return yes();
}

/* uc($v) with every character but those of `keep` removed (the _common_format of Business::ISBN/ISSN/ISMN). */
static void common_format(PV *v, const char *keep, BStr *out) {
    PV *u = pl_uc(v);
    const char *p = pv_s(u);
    size_t n = pv_len(u);
    for (size_t i = 0; i < n; ++i) {
        char c = p[i];
        if ((c >= '0' && c <= '9') || (c != 0 && strchr(keep, c) != NULL)) {
            bstr_addc(out, c);
        }
    }
}

static bool all_ascii_digits(const char *p, size_t n) {
    for (size_t i = 0; i < n; ++i) {
        if (p[i] < '0' || p[i] > '9') {
            return false;
        }
    }
    return true;
}

/* Business::ISBN 3.009: new() returns undef only when _common_format fails (anything else, even an ISBN with a bad group
 * or checksum, is an object, which is true). _common_format: uc, keep [0-9X], match \A(?:\d\d\d)?\d{9}[0-9X]\z. So the
 * range data (RangeMessage.xml) never decides this check. A reference would stringify to "ARRAY(0x...)": only strings are
 * ISBN values in Biber, and anything else is taken as not one. */
PV *bconst_dm_datatype_isbn(PV *v, PV *f) {
    (void)f;
    if (!pv_is_str(v)) {
        return no();
    }
    BStr d = {0};
    common_format(v, "X", &d);
    bool ok = false;
    if (d.length == 10 || d.length == 13) {
        char last = d.data[d.length - 1];
        ok = all_ascii_digits(d.data, d.length - 1) && ((last >= '0' && last <= '9') || last == 'X');
    }
    bstr_free(&d);
    if (ok) {
        return yes();
    }
    return no();
}

/* Business::ISSN 1.005: _common_format (uc, keep [0-9X], ^[0-9]{7}[0-9X]\z) and is_valid: the check digit of the first
 * seven digits weighted 8..2, (11 - sum % 11) % 11, 10 written X, equal to the last character. */
PV *bconst_dm_datatype_issn(PV *v, PV *f) {
    (void)f;
    if (!pv_is_str(v)) {
        return no();
    }
    BStr d = {0};
    common_format(v, "X", &d);
    bool ok = false;
    if (d.length == 8 && all_ascii_digits(d.data, 7)) {
        char last = d.data[7];
        if ((last >= '0' && last <= '9') || last == 'X') {
            int sum = 0;
            for (int i = 0; i < 7; ++i) {
                sum += (8 - i) * (d.data[i] - '0');
            }
            int check = (11 - (sum % 11)) % 11;
            char expected = 'X';
            if (check != 10) {
                expected = (char)('0' + check);
            }
            ok = last == expected;
        }
    }
    bstr_free(&d);
    if (ok) {
        return yes();
    }
    return no();
}

/* Business::ISMN 1.204: new() returns undef only when _common_format fails (uc, keep [0-9M], ^(M\d{9})$); otherwise its
 * is_valid is GOOD_ISMN (1), BAD_CHECKSUM (-1) or INVALID_PUBLISHER_CODE (-3), all true in Perl. So the check is the
 * format alone. */
PV *bconst_dm_datatype_ismn(PV *v, PV *f) {
    (void)f;
    if (!pv_is_str(v)) {
        return no();
    }
    BStr d = {0};
    common_format(v, "M", &d);
    bool ok = d.length == 10 && d.data[0] == 'M' && all_ascii_digits(d.data + 1, 9);
    bstr_free(&d);
    if (ok) {
        return yes();
    }
    return no();
}

PV *bconst_dm_datatype_default(PV *v, PV *f) {
    (void)f;
    /* `return 0 if ref($v)` */
    if (pv_ref(v)[0] != '\0') {
        return no();
    }
    return yes();
}

PV *bconst_dm_datatype_call(PV *datatype, PV *v, PV *f) {
    if (pv_eq(datatype, "integer")) {
        return bconst_dm_datatype_integer(v, f);
    }
    if (pv_eq(datatype, "name")) {
        return bconst_dm_datatype_name(v, f);
    }
    if (pv_eq(datatype, "range")) {
        return bconst_dm_datatype_range(v, f);
    }
    if (pv_eq(datatype, "list")) {
        return bconst_dm_datatype_list(v, f);
    }
    if (pv_eq(datatype, "datepart")) {
        return bconst_dm_datatype_datepart(v, f);
    }
    if (pv_eq(datatype, "isbn")) {
        return bconst_dm_datatype_isbn(v, f);
    }
    if (pv_eq(datatype, "issn")) {
        return bconst_dm_datatype_issn(v, f);
    }
    if (pv_eq(datatype, "ismn")) {
        return bconst_dm_datatype_ismn(v, f);
    }
    if (pv_eq(datatype, "default")) {
        return bconst_dm_datatype_default(v, f);
    }
    pl_die("Constants.pm", "Not a CODE reference ($DM_DATATYPES{%s})", pv_s(datatype));
}
