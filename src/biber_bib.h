/* nutex-biber, a C port of Biber 2.21 for NuTeX: Artistic License 2.0 (LICENSE), with the notices in NOTICE.
 * Ported from libbtparse 0.89 (Text::BibTeX 0.89, Gregory P. Ward) and Biber 2.21's lib/Biber/Input/file/bibtex.pm. */
/* The .bib reader of NuTeX's Biber: what Biber 2.21 gets from Text::BibTeX 0.89 (libbtparse) when it reads a data file
 * (Biber/Input/file/bibtex.pm: extract_entries' checks, preprocess_file, parse_decode, and the parse loop of cache_data),
 * and Text::BibTeX::split_list as Biber calls it.
 *
 * libbtparse is reproduced closely: the DLG lexer with its tables, the PCCTS parser with its attribute and AST stacks (of 400
 * slots: an entry of about a hundred fields overflows them, and the real library then ends the process), its error recovery
 * (zzresynch, whose "consumed" flag persists for the whole run), the post-processing of strings (BTO_CONVERT, EXPAND, PASTE,
 * COLLAPSE: minimal in bt_parse_entry, where @string values are stored, full in the XS's ast_to_hash, as Text::BibTeX sets
 * them), the macro table (case-insensitive names,
 * global to the run: @string definitions persist across files and sections), and error.c's message lines.
 *
 * Text is UTF-8. Everything a Text::BibTeX accessor would return (type, key, field names, values) is given as Perl gets it
 * with {binmode => 'utf-8', normalization => 'NFD'}: decoded from UTF-8 and in NFD.
 *
 * What libbtparse writes to stderr goes, line by line, to the context's stderr buffer (bbt_stderr_take): Biber captures stderr
 * around extract_entries (which includes the split_list calls made while creating entries) and turns each line containing
 * "error:" into biber_error("BibTeX subsystem: LINE") (fatal unless --nodieonerror) and each containing "warning:" into
 * biber_warn("BibTeX subsystem: LINE"), skipping lines about "overriding existing definition of macro". The buffer holds the
 * lines exactly as libbtparse prints them (also the few that Biber ignores: "invalid token near line ...", "semantic error;
 * failed predicate: ...", the month macros' "overriding" warnings, which this module writes in the order jan..dec where Perl's
 * hash order is random). */
#ifndef NUTEX_TEX_BIBER_BIB_H
#define NUTEX_TEX_BIBER_BIB_H

#include "biber_recode.h"

#include <stdbool.h>
#include <stddef.h>

/* The state of Text::BibTeX for a Biber run: its macro table (from the start the month macros Text::BibTeX defines when it
 * is loaded: jan = "January" ... dec = "December"), the parser's persistent recovery flag, and the stderr buffer. */
typedef struct BbtContext BbtContext;

BbtContext *bbt_context_new(void);
void bbt_context_free(BbtContext *ctx);

/* The lines libbtparse wrote to stderr since the last call, each ending in "\n" (malloc'd; "" when there are none). They
 * are bytes as libbtparse printed them: UTF-8 from the data, but a long message is cut at libbtparse's 1023-byte limit,
 * which can split a character. */
char *bbt_stderr_take(BbtContext *ctx, size_t *out_n);

/* Adds a line (without its "\n") to the stderr buffer: libbtparse's lines from the name parser, which lives elsewhere
 * (biber_name.c), so that they keep their place among this module's. */
void bbt_stderr_add(BbtContext *ctx, const char *line);

/* Text::BibTeX::delete_macro, delete_all_macros and add_macro_text (macros.c), as Biber's fetch_data calls them for clrmacros
 * and for the month macros. A deleted macro's name keeps its place in sym.c's string table, as in libbtparse.
 * bbt_add_macro_text returns false when that table overflows, where libbtparse ends the process. */
void bbt_delete_macro(BbtContext *ctx, const char *macro);
void bbt_delete_all_macros(BbtContext *ctx);
bool bbt_add_macro_text(BbtContext *ctx, const char *macro, const char *text);

typedef enum {
    BBT_META_UNKNOWN,
    BBT_META_REGULAR,
    BBT_META_COMMENT,
    BBT_META_PREAMBLE,
    BBT_META_MACRODEF
} BbtMetatype;

typedef struct {
    char *name;   /* as $entry->fieldlist gives it: lower case (ASCII), NFD; a name can occur twice */
    char *value;  /* $entry->get(encode('UTF-8', NFC(name))) as Biber calls it: NFD, or NULL for undef (a field left
                   * without value by a syntax error, or a name whose NFC differs from its bytes) */
} BbtField;

typedef struct {
    BbtMetatype metatype;
    char *type;            /* $entry->type: lower case (ASCII), NFD */
    char *key;             /* $entry->key, NFD; NULL (undef) when the entry has none */
    bool parse_ok;         /* $entry->parse_ok */
    BbtField *fields;      /* $entry->fieldlist with get() (regular entries and @string) */
    size_t field_count;
    char *value;           /* $entry->value of a @preamble or @comment, NFD; NULL otherwise */
} BbtEntry;

typedef enum {
    BBT_READ_OK,           /* entries holds what cache_data's loop gets, in file order, of every metatype */
    BBT_READ_EMPTY,        /* the file has no bytes: message is extract_entries' warning; Biber ignores the file */
    BBT_READ_NO_AT,        /* no "@" in the file: message is extract_entries' warning; Biber ignores the file */
    BBT_READ_ERROR,        /* the file cannot be read in the encoding: message is Biber's biber_error text (fatal),
                            * without the " at FILE line N." Perl appends to the croak in $@ */
    BBT_READ_FATAL,        /* the real Biber ends here (libbtparse exits or aborts: its parser stacks overflow, a usage
                            * error such as @article"x", a failed assertion): message says what happens; no entries */
    BBT_READ_UNSUPPORTED   /* something this module does not implement (an encoding, a NUL character): message names it */
} BbtReadStatus;

typedef struct {
    BbtReadStatus status;
    char *message;         /* NULL for BBT_READ_OK */
    BbtEntry *entries;
    size_t entry_count;
} BbtFile;

typedef struct {
    const char *const *verbatim_fields;  /* Biber::Config->get_dm_helpers->{verbs}: fields parse_decode does not decode */
    size_t verbatim_count;
    bool nostdmacros;                     /* Biber's nostdmacros option: no month macros after parse_decode */
    const BrecSets *recode;               /* the sets of Biber::LaTeX::Recode (decodecharsset is the one used here) */
} BbtOptions;

/* Reads one data file as Biber does. `path` is the name Biber has for the file (locate_data_file's result: it appears in
 * Biber's messages); `bytes`/`n` its contents; `encoding` the datasource's encoding (UTF-8 in any of the spellings
 * File::Slurper treats as UTF-8, latin1/ISO-8859-1, or ascii; any other is BBT_READ_UNSUPPORTED); `btparse_name` the name
 * libbtparse puts in its messages (Biber's temporary file "<tempdir>/<md5 of the file name>_<pid>.utf8"). On return *out
 * is filled (bbt_file_free releases it). Macros defined by the file stay in the context, as do the month macros
 * (jan = "1" ... dec = "12") parse_decode adds after its parse unless opt->nostdmacros. */
void bbt_read_file(BbtContext *ctx, const char *path, const char *bytes, size_t n, const char *encoding,
                   const char *btparse_name, const BbtOptions *opt, BbtFile *out);
void bbt_file_free(BbtFile *file);

/* extract_entries' checks alone (check_empty, slurp_switchr in the encoding, the "@" test), which Biber makes each time a
 * section reads the file, cached or not: BBT_READ_OK, or the status bbt_read_file would give with *message (malloc'd) set
 * to its text. */
BbtReadStatus bbt_check_file(const char *path, const char *bytes, size_t n, const char *encoding, char **message);

/* Text::BibTeX::split_list(NFC($value), $delim, undef, undef, undef, {binmode => 'utf-8', normalization => 'NFD'}) as
 * Biber calls it (_name, _list, _urilist). `value` is the field value as Biber has it (any normalization form); `delim` is
 * Biber's namesep or listsep option (compared byte for byte with the ASCII-lowercased text, as libbtparse does). Returns
 * the parts (NFD, malloc'd; an empty part, as between the two "and"s of "a and and b", is "": the XS gives undef, which
 * Text::BibTeX's _process_result turns into "") and their number in *out_count; an empty
 * value gives no parts. Warnings ("empty substring", unmatched braces) go to the stderr buffer. bbt_parts_free frees.
 * *out_fatal is set when libbtparse aborts the process instead (an "internal error: stop == start for substring N", which a
 * delimiter followed by two spaces and another delimiter gives, as in "a and  and b"): the result is then NULL. */
char **bbt_split_list(BbtContext *ctx, const char *value, const char *delim, size_t *out_count, bool *out_fatal);
void bbt_parts_free(char **parts, size_t count);

#endif
