/* nutex-biber, a C port of Biber 2.21 for NuTeX: Artistic License 2.0 (LICENSE), with the notices in NOTICE.
 * Ported from Biber 2.21's use of Text::BibTeX, Unicode::Collate, Business::ISBN and LaTeX::Recode. */
/* The joins between NuTeX's Biber core (the port of Biber's Perl over PVs) and its leaf modules in plain C. See biber_glue.h. */
#include "biber_glue.h"
#include "biber_bib.h"
#include "biber_collate.h"
#include "biber_config.h"
#include "biber_const.h"
#include "biber_date.h"
#include "biber_dm.h"
#include "biber_entry.h"
#include "biber_io.h"
#include "biber_isbn.h"
#include "biber_main.h"
#include "biber_name.h"
#include "biber_names.h"
#include "biber_perl.h"
#include "biber_recode.h"
#include "biber_section.h"
#include "biber_utils.h"
#include "biber_str.h"
#include <stdlib.h>
#include <string.h>

/* ---- the collators of a run ----
 * A collator is malloc'd by biber_collate; the run's list of them is freed by bglue_end. Biber makes one per sorting list, one
 * per sortinit collator, and one per distinct sort value of a sort item whose locale differs from the list's. */
enum { BGLUE_COLLATOR = 0x434f4c4c };

static BColl **bglue_collators = NULL;
static size_t bglue_collator_count = 0;
static size_t bglue_collator_capacity = 0;

static void bglue_keep_collator(BColl *collator) {
    if (bglue_collator_count == bglue_collator_capacity) {
        size_t capacity = 16;
        if (bglue_collator_capacity > 0) {
            capacity = bglue_collator_capacity * 2;
        }
        BColl **grown = realloc(bglue_collators, capacity * sizeof *grown);
        if (grown == NULL) {
            bcoll_free(collator);
            pl_die("UCollate.pm:46", "out of memory keeping a collator");
        }
        bglue_collators = grown;
        bglue_collator_capacity = capacity;
    }
    bglue_collators[bglue_collator_count] = collator;
    bglue_collator_count += 1;
}

static void bglue_free_collators(void) {
    for (size_t i = 0; i < bglue_collator_count; ++i) {
        bcoll_free(bglue_collators[i]);
    }
    free(bglue_collators);
    bglue_collators = NULL;
    bglue_collator_count = 0;
    bglue_collator_capacity = 0;
}

static BColl *bglue_collator(PV *collator) {
    BColl *c = pv_pointer(collator, BGLUE_COLLATOR);
    if (c == NULL) {
        pl_die("Biber.pm:4397", "Can't call a collation method on something that is not a collator");
    }
    return c;
}

/* Unicode::Collate::Locale->new(locale => $locale[, level => $level]), or the run ends with its croak. */
static PV *bglue_collator_new(PV *locale, int level, const char *where) {
    BStr err = {0};
    BColl *c = bcoll_new(pv_s(locale), level, &err);
    if (c == NULL) {
        PV *message = pv_strn(bstr_cstr(&err), err.length);
        bstr_free(&err);
        pl_die(where, "Problem creating Unicode::Collate::Locale object: %s", pv_s(message));
    }
    bstr_free(&err);
    bglue_keep_collator(c);
    return pv_ptr(c, BGLUE_COLLATOR);
}

/* ->change(...) with options from a PV hash in its order; a croak ends the run. */
static void bglue_change(BColl *c, const char *const *keys, PV *const *values, size_t count, const char *where) {
    BCollOption *options = pv_alloc((count + 1) * sizeof *options);
    for (size_t i = 0; i < count; ++i) {
        options[i].key = keys[i];
        if (pv_defined(values[i])) {
            options[i].value = pv_s(values[i]);
        } else {
            options[i].value = NULL;
        }
    }
    BStr err = {0};
    bool ok = bcoll_change(c, options, count, &err);
    if (!ok) {
        PV *message = pv_strn(bstr_cstr(&err), err.length);
        bstr_free(&err);
        pl_die(where, "%s", pv_s(message));
    }
    bstr_free(&err);
}

PV *pl_ucollate_new(PV *locale, PV *collate_options) {
    PV *collopts = pv_hash_copy(collate_options);
    if (pv_true(locale) && !pv_true(pv_get(collopts, "locale"))) {
        pv_set(collopts, "locale", locale);
        if (pv_true(pv_get(collopts, "table"))) {
            PV *table = pv_get(collopts, "table");
            pv_delete(collopts, "table");
            pl_info("UCollate.pm:38", "Ignoring collation table '%s' as locale is set (%s)", pv_s(table), pv_s(locale));
        }
    }
    PV *coll_locale = pv_get(collopts, "locale");
    pv_delete(collopts, "locale");
    PV *collator = bglue_collator_new(coll_locale, 0, "UCollate.pm:47");
    BColl *c = bglue_collator(collator);
    PV *alternate = pv_get(collopts, "alternate");
    pv_delete(collopts, "alternate");
    if (pv_true(alternate)) {
        pv_set(collopts, "variable", alternate);
    }
    size_t count = pv_keys_count(collopts);
    const char **keys = pv_alloc((count + 1) * sizeof *keys);
    PV **values = pv_alloc((count + 1) * sizeof *values);
    PV **old = pv_alloc((count + 1) * sizeof *old);
    BStr value = {0};
    for (size_t i = 0; i < count; ++i) {
        keys[i] = pv_key_at(collopts, i);
        values[i] = pv_value_at(collopts, i);
        /* change() returns the old value of each option it changes; options it ignores are absent, as are undef ones */
        if (bcoll_option(c, keys[i], &value)) {
            old[i] = pv_strn(bstr_cstr(&value), value.length);
        } else {
            old[i] = pv_undef();
        }
    }
    bstr_free(&value);
    bglue_change(c, keys, values, count, "UCollate.pm:63");
    /* Perl: hash order. Biber logs these in the order `each` gives, which is random; NuTeX logs them in option order. */
    for (size_t i = 0; i < count; ++i) {
        if (!pv_defined(old[i])) {
            continue;
        }
        if (strcmp(pv_s(old[i]), pv_s(values[i])) != 0) {
            pl_info("UCollate.pm:69", "Overriding locale '%s' defaults '%s = %s' with '%s = %s'", pv_s(coll_locale), keys[i],
                    pv_s(old[i]), keys[i], pv_s(values[i]));
        }
    }
    return collator;
}

PV *pl_ucollate_locale_level1(PV *locale) {
    return bglue_collator_new(locale, 1, "Biber.pm:1076");
}

void pl_ucollate_change(PV *collator, PV *level, PV *upper_before_lower) {
    BColl *c = bglue_collator(collator);
    const char *keys[2];
    PV *values[2];
    size_t count = 0;
    /* NULL: the option is not in the call (Biber's per-field "->change(level => 4)" leaves upper_before_lower alone) */
    if (level != NULL) {
        keys[count] = "level";
        values[count] = level;
        count += 1;
    }
    /* Biber evals "->change(level => L ,upper_before_lower => U)". With U empty the list is odd, and change()'s
     * `my %hash = @_` gives upper_before_lower the value undef (checked against Unicode::Collate 1.31). */
    if (upper_before_lower != NULL) {
        keys[count] = "upper_before_lower";
        if (pv_len(upper_before_lower) > 0) {
            values[count] = upper_before_lower;
        } else {
            values[count] = pv_undef();
        }
        count += 1;
    }
    bglue_change(c, keys, values, count, "Biber.pm:4397");
}

PV *pl_ucollate_sort_key(PV *collator, PV *s) {
    BColl *c = bglue_collator(collator);
    BStr key = {0};
    bcoll_sort_key(c, pv_s(s), pv_len(s), &key);
    PV *result = pv_strn(bstr_cstr(&key), key.length);
    bstr_free(&key);
    return result;
}

PV *pl_ucollate_view_sort_key(PV *collator, PV *s) {
    BColl *c = bglue_collator(collator);
    BStr view = {0};
    bcoll_view_sort_key(c, pv_s(s), pv_len(s), &view);
    PV *result = pv_strn(bstr_cstr(&view), view.length);
    bstr_free(&view);
    return result;
}

PV *pl_ucollate_getlocale(PV *collator) {
    BColl *c = bglue_collator(collator);
    return pv_str(bcoll_getlocale(c));
}

PV *pl_ucollate_version(PV *collator) {
    BColl *c = bglue_collator(collator);
    return pv_str(bcoll_version(c));
}

/* ---- Text::BibTeX and Biber::LaTeX::Recode: the run's state ----
 * The context holds libbtparse's macro table (global to a run, as in the library), its recovery flag and its stderr; the sets
 * are Recode->init_sets'. Both live from bglue_init_globals to bglue_end. */
static BbtContext *bglue_bt = NULL;
static BrecSets *bglue_sets = NULL;

static BbtContext *bglue_context(void) {
    if (bglue_bt == NULL) {
        bglue_bt = bbt_context_new();
    }
    return bglue_bt;
}

void pl_latex_init_sets(PV *decode_set, PV *encode_set) {
    if (bglue_sets != NULL) {
        brec_sets_free(bglue_sets);
    }
    bglue_sets = brec_sets_new(pv_s(decode_set), pv_s(encode_set));
}

static const BrecSets *bglue_recode_sets(void) {
    if (bglue_sets == NULL) {
        pl_die("Recode.pm:85", "Biber::LaTeX::Recode is used before init_sets");
    }
    return bglue_sets;
}

PV *pl_latex_decode(PV *s) {
    size_t out_n = 0;
    const char *error = NULL;
    char *decoded = brec_latex_decode(bglue_recode_sets(), pv_s(s), pv_len(s), &out_n, &error);
    if (decoded == NULL) {
        pl_not_implemented(error);
    }
    PV *result = pv_strn(decoded, out_n);
    free(decoded);
    return result;
}

PV *pl_latex_encode(PV *s) {
    size_t out_n = 0;
    char *encoded = brec_latex_encode(bglue_recode_sets(), pv_s(s), pv_len(s), &out_n);
    PV *result = pv_strn(encoded, out_n);
    free(encoded);
    return result;
}

/* ---- Text::BibTeX::Entry ----
 * A PV hash blessed "Text::BibTeX::Entry": metatype, type, key, parse_ok, value, fields (name => value, NFD) and fieldlist
 * (the names in order, a name possibly twice, as Text::BibTeX keeps them). */
static PV *bglue_entry(PV *e) {
    if (!pv_isa(e, "Text::BibTeX::Entry")) {
        pl_die("bibtex.pm:1522", "Can't call a Text::BibTeX::Entry method on something that is not an entry");
    }
    return e;
}

PV *tbe_new(void) {
    PV *e = pv_hash();
    pv_set(e, "metatype", pv_undef());
    pv_set(e, "type", pv_undef());
    pv_set(e, "key", pv_undef());
    pv_set(e, "parse_ok", K("0"));
    pv_set(e, "value", pv_undef());
    pv_set(e, "fields", pv_hash());
    pv_set(e, "fieldlist", pv_array());
    pv_bless(e, "Text::BibTeX::Entry");
    return e;
}

PV *tbe_clone(PV *e) {
    return pv_deep_copy(bglue_entry(e));
}

PV *tbe_metatype(PV *e) {
    return pv_get(bglue_entry(e), "metatype");
}

void tbe_set_metatype(PV *e, PV *metatype) {
    pv_set(bglue_entry(e), "metatype", metatype);
}

PV *tbe_type(PV *e) {
    return pl_nfd(pv_get(bglue_entry(e), "type"));
}

void tbe_set_type(PV *e, PV *type) {
    pv_set(bglue_entry(e), "type", type);
}

PV *tbe_key(PV *e) {
    PV *key = pv_get(bglue_entry(e), "key");
    if (!pv_defined(key)) {
        return key;
    }
    return pl_nfd(key);
}

void tbe_set_key(PV *e, PV *key) {
    pv_set(bglue_entry(e), "key", key);
}

PV *tbe_fieldlist(PV *e) {
    return pv_array_copy(pv_get(bglue_entry(e), "fieldlist"));
}

PV *tbe_get(PV *e, PV *field) {
    PV *value = pv_get(pv_get(bglue_entry(e), "fields"), pv_s(field));
    if (!pv_defined(value)) {
        return pv_undef();
    }
    return pl_nfd(value);
}

void tbe_set(PV *e, PV *field, PV *value) {
    PV *fields = pv_get(bglue_entry(e), "fields");
    if (!pv_exists(fields, pv_s(field))) {
        pv_push(pv_get(e, "fieldlist"), field);
    }
    pv_set(fields, pv_s(field), value);
}

void tbe_delete(PV *e, PV *field) {
    PV *fields = pv_get(bglue_entry(e), "fields");
    pv_delete(fields, pv_s(field));
    PV *list = pv_get(e, "fieldlist");
    PV *kept = pv_array();
    for (size_t i = 0; i < pv_count(list); ++i) {
        PV *name = pv_at(list, i);
        if (strcmp(pv_s(name), pv_s(field)) != 0) {
            pv_push(kept, name);
        }
    }
    pv_set(e, "fieldlist", kept);
}

bool tbe_exists(PV *e, PV *field) {
    return pv_exists(pv_get(bglue_entry(e), "fields"), pv_s(field));
}

bool tbe_parse_ok(PV *e) {
    return pv_true(pv_get(bglue_entry(e), "parse_ok"));
}

PV *tbe_value(PV *e) {
    PV *value = pv_get(bglue_entry(e), "value");
    if (!pv_defined(value)) {
        return value;
    }
    return pl_nfd(value);
}

static const char *bglue_metatype_name(BbtMetatype metatype) {
    switch (metatype) {
    case BBT_META_UNKNOWN:
        return "unknown";
    case BBT_META_REGULAR:
        return "regular";
    case BBT_META_COMMENT:
        return "comment";
    case BBT_META_PREAMBLE:
        return "preamble";
    case BBT_META_MACRODEF:
        return "macrodef";
    }
    return "unknown";
}

static PV *bglue_entry_from(const BbtEntry *b) {
    PV *e = tbe_new();
    pv_set(e, "metatype", K(bglue_metatype_name(b->metatype)));
    if (b->type != NULL) {
        pv_set(e, "type", pv_str(b->type));
    }
    if (b->key != NULL) {
        pv_set(e, "key", pv_str(b->key));
    }
    if (b->parse_ok) {
        pv_set(e, "parse_ok", K("1"));
    }
    if (b->value != NULL) {
        pv_set(e, "value", pv_str(b->value));
    }
    PV *fields = pv_get(e, "fields");
    PV *list = pv_get(e, "fieldlist");
    for (size_t i = 0; i < b->field_count; ++i) {
        const BbtField *f = &b->fields[i];
        PV *name = pv_str(f->name);
        pv_push(list, name);
        if (f->value != NULL) {
            pv_set(fields, f->name, pv_str(f->value));
        } else {
            pv_set(fields, f->name, pv_undef());
        }
    }
    return e;
}

/* The file's bytes, through the recorded file layer; the run ends with Biber's error when they cannot be read. */
static void bglue_file_bytes(PV *path, PV *encoding, const char **bytes, size_t *n) {
    const uint8_t *data = NULL;
    size_t length = 0;
    if (!nbio_read(pv_s(path), &data, &length)) {
        biber_error(pv_fmt("Data file '%s' cannot be read in encoding '%s': cannot open the file", pv_s(path),
                           pv_s(encoding)), false);
        *bytes = "";
        *n = 0;
        return;
    }
    *bytes = (const char *)data;
    *n = length;
}

bool tbe_check_file(PV *path, PV *encoding) {
    const char *bytes = NULL;
    size_t n = 0;
    bglue_file_bytes(path, encoding, &bytes, &n);
    char *message = NULL;
    BbtReadStatus status = bbt_check_file(pv_s(path), bytes, n, pv_s(encoding), &message);
    PV *text = pv_str("");
    if (message != NULL) {
        text = pv_str(message);
        free(message);
    }
    switch (status) {
    case BBT_READ_OK:
        return true;
    case BBT_READ_EMPTY:
        biber_warn(text, pv_undef());
        return false;
    case BBT_READ_NO_AT:
        biber_warn(text, pv_undef());
        return false;
    case BBT_READ_ERROR:
        biber_error(text, false);
        return false;
    case BBT_READ_FATAL:
        pl_die("bibtex.pm:126", "%s", pv_s(text));
    case BBT_READ_UNSUPPORTED:
        pl_not_implemented(pv_s(text));
    }
    return false;
}

PV *tbe_read_file(PV *path, PV *encoding) {
    PV *benc = encoding;
    if (pv_eq(encoding, "ascii")) {
        pl_info("bibtex.pm:1668", "Reading ascii input as UTF-8");
        benc = K("UTF-8");
    }
    const char *bytes = NULL;
    size_t n = 0;
    bglue_file_bytes(path, benc, &bytes, &n);
    /* parse_decode's verbatim fields: Biber::Config->get_dm_helpers->{verbs} */
    PV *verbs = pv_get(bcfg_get_dm_helpers(), "verbs");
    size_t verb_count = pv_count(verbs);
    const char **verbatim = pv_alloc((verb_count + 1) * sizeof *verbatim);
    for (size_t i = 0; i < verb_count; ++i) {
        verbatim[i] = pv_s(pv_at(verbs, i));
    }
    BbtOptions options;
    memset(&options, 0, sizeof options);
    options.verbatim_fields = verbatim;
    options.verbatim_count = verb_count;
    options.nostdmacros = pv_true(bcfg_getoption(K("nostdmacros")));
    options.recode = bglue_recode_sets();
    /* Biber's temporary copy is "<tempdir>/<md5 of the NFC file name>_<pid>.utf8"; libbtparse names it in its messages.
     * NuTeX keeps the md5 and writes "nutex" for the temporary directory and the process id, so that the messages are the
     * same in every run (DEVIATIONS.md). */
    PV *base = pl_nfc(path);
    const char *slash = strrchr(pv_s(base), '/');
    PV *file_name = base;
    if (slash != NULL) {
        file_name = pv_str(slash + 1);
    }
    PV *btparse_name = pv_fmt("nutex/%s_nutex.utf8", pv_s(pl_md5_hex(file_name)));
    /* parse_decode logs this before its parse. The read before it cannot fail here: extract_entries has read the file in the
     * same encoding (ascii as itself, which accepts less than UTF-8). */
    pl_info("bibtex.pm:1713", "LaTeX decoding ...");
    BbtFile file;
    bbt_read_file(bglue_context(), pv_s(path), bytes, n, pv_s(benc), pv_s(btparse_name), &options, &file);
    PV *message = pv_str("");
    if (file.message != NULL) {
        message = pv_str(file.message);
    }
    PV *entries = pv_array();
    switch (file.status) {
    case BBT_READ_OK:
        for (size_t i = 0; i < file.entry_count; ++i) {
            pv_push(entries, bglue_entry_from(&file.entries[i]));
        }
        bbt_file_free(&file);
        return entries;
    case BBT_READ_EMPTY:
        /* extract_entries has made this check already */
        bbt_file_free(&file);
        return entries;
    case BBT_READ_NO_AT:
        bbt_file_free(&file);
        return entries;
    case BBT_READ_ERROR:
        bbt_file_free(&file);
        biber_error(message, false);
        return entries;
    case BBT_READ_FATAL:
        bbt_file_free(&file);
        pl_die("bibtex.pm:1700", "%s", pv_s(message));
    case BBT_READ_UNSUPPORTED:
        bbt_file_free(&file);
        pl_not_implemented(pv_s(message));
    }
    bbt_file_free(&file);
    return entries;
}

PV *tbe_stderr_take(void) {
    size_t n = 0;
    char *text = bbt_stderr_take(bglue_context(), &n);
    /* as Perl reads the captured file: one element per line, each with its "\n" (a last line without one as it is) */
    PV *lines = pv_array();
    size_t start = 0;
    for (size_t i = 0; i < n; ++i) {
        if (text[i] == '\n') {
            pv_push(lines, pv_strn(text + start, i + 1 - start));
            start = i + 1;
        }
    }
    if (start < n) {
        pv_push(lines, pv_strn(text + start, n - start));
    }
    free(text);
    return lines;
}

PV *tbe_split_list(PV *value, PV *delim) {
    size_t count = 0;
    bool fatal = false;
    char **parts = bbt_split_list(bglue_context(), pv_s(value), pv_s(delim), &count, &fatal);
    if (fatal) {
        pl_die("bibtex.pm:961", "libbtparse ends the run: internal error splitting the list '%s'", pv_s(value));
    }
    PV *result = pv_array();
    for (size_t i = 0; i < count; ++i) {
        pv_push(result, pv_str(parts[i]));
    }
    bbt_parts_free(parts, count);
    return result;
}

void tbe_delete_all_macros(void) {
    bbt_delete_all_macros(bglue_context());
}

void tbe_delete_macro(PV *macro) {
    bbt_delete_macro(bglue_context(), pv_s(macro));
}

void tbe_add_macro_text(PV *macro, PV *text) {
    if (!bbt_add_macro_text(bglue_context(), pv_s(macro), pv_s(text))) {
        pl_die("Biber.pm:4594", "libbtparse ends the run: sym: string table overflow");
    }
}

/* ---- Business::ISBN, as _literal uses it (Biber/Input/file/bibtex.pm:1068) ----
 * An object is a PV_PTR to a BIsbn in the arena; undef is Perl's undef. */
enum { BGLUE_ISBN = 0x4953424e };

static PV *bglue_isbn_object(const BIsbn *isbn) {
    BIsbn *copy = pv_alloc(sizeof *copy);
    *copy = *isbn;
    return pv_ptr(copy, BGLUE_ISBN);
}

/* The object a method is called on; Perl dies calling a method on undef. */
static const BIsbn *bglue_isbn(PV *isbn, const char *method) {
    const BIsbn *b = pv_pointer(isbn, BGLUE_ISBN);
    if (b == NULL) {
        pl_die("bibtex.pm:1089", "Can't call method \"%s\" on an undefined value", method);
    }
    return b;
}

PV *pl_isbn_new(PV *value) {
    BIsbn isbn;
    if (!bisbn_new(pv_s(value), pv_len(value), &isbn)) {
        return pv_undef();
    }
    return bglue_isbn_object(&isbn);
}

bool pl_isbn_is_valid(PV *isbn) {
    return bisbn_is_valid(bglue_isbn(isbn, "is_valid"));
}

PV *pl_isbn_as_isbn13(PV *isbn) {
    BIsbn converted;
    if (!bisbn_as_isbn13(bglue_isbn(isbn, "as_isbn13"), &converted)) {
        /* Perl: new(undef) gives undef, and fix_checksum is then called on it */
        pl_die("ISBN.pm:48", "Can't call method \"fix_checksum\" on an undefined value");
    }
    return bglue_isbn_object(&converted);
}

PV *pl_isbn_as_isbn10(PV *isbn) {
    BIsbn converted;
    if (!bisbn_as_isbn10(bglue_isbn(isbn, "as_isbn10"), &converted)) {
        return pv_undef();
    }
    return bglue_isbn_object(&converted);
}

PV *pl_isbn_isbn(PV *isbn) {
    char *text = bisbn_isbn(bglue_isbn(isbn, "isbn"));
    PV *result = pv_str(text);
    free(text);
    return result;
}

PV *pl_isbn_as_string(PV *isbn) {
    char *text = bisbn_as_string(bglue_isbn(isbn, "as_string"));
    if (text == NULL) {
        return pv_undef();
    }
    PV *result = pv_str(text);
    free(text);
    return result;
}

/* ---- names (Biber/Input/file/bibtex.pm parsename and parsename_x) ---- */

static char *bglue_malloc_copy(const char *s) {
    size_t n = strlen(s);
    char *copy = malloc(n + 1);
    if (copy == NULL) {
        pl_die("bibtex.pm:1822", "out of memory copying a name part");
    }
    memcpy(copy, s, n + 1);
    return copy;
}

static char *bglue_strip_noinit(void *ctx, const char *string) {
    (void)ctx;
    PV *stripped = butil_strip_noinit(pv_str(string));
    return bglue_malloc_copy(pv_s(stripped));
}

static bool bglue_is_name_option(void *ctx, const char *option) {
    (void)ctx;
    PV *scope = pv_get(bconst_CONFIG_SCOPEOPT_BIBLATEX, "NAME");
    return pv_exists(scope, option);
}

/* The configuration both subs read; `nameparts` is the data model's constant (parsename_x only, else NULL). */
static void bglue_name_config(BNameConfig *config, PV *nameparts) {
    memset(config, 0, sizeof *config);
    if (nameparts != NULL) {
        size_t count = pv_count(nameparts);
        const char **names = pv_alloc((count + 1) * sizeof *names);
        for (size_t i = 0; i < count; ++i) {
            names[i] = pv_s(pv_at(nameparts, i));
        }
        config->nameparts = names;
        config->namepart_count = count;
    }
    config->xnamesep = pv_s(bcfg_getoption(K("xnamesep")));
    config->fixinits = pv_true(bcfg_getoption(K("fixinits")));
    config->strip_noinit = bglue_strip_noinit;
    config->is_name_option = bglue_is_name_option;
    config->ctx = NULL;
}

/* The messages of a parse, in order: biber_warn for Biber's own, the stderr capture for libbtparse's. */
static void bglue_name_messages(const BNameResult *r) {
    for (size_t i = 0; i < r->message_count; ++i) {
        const BNameMessage *m = &r->messages[i];
        switch (m->kind) {
        case BNAME_MSG_WARN:
            biber_warn(pv_str(m->text), pv_undef());
            break;
        case BNAME_MSG_BTPARSE:
            bbt_stderr_add(bglue_context(), m->text);
            break;
        }
    }
}

/* A part as Name->new receives it, and its lengths for Section->set_np_length (each only when true in Perl). */
static PV *bglue_name_part(PV *section, const BNamePart *part) {
    PV *info = pv_hash();
    if (!part->present) {
        pv_set(info, "string", pv_undef());
        pv_set(info, "initial", pv_undef());
        return info;
    }
    PV *string = pv_str(part->string);
    PV *initials = pv_array();
    for (size_t i = 0; i < part->initial_count; ++i) {
        pv_push(initials, pv_str(part->initials[i]));
    }
    pv_set(info, "string", string);
    pv_set(info, "initial", initials);
    if (pv_true(string)) {
        bsec_set_np_length(section, pv_str(part->name), pv_int((long long)pl_length(string)));
    }
    /* the initials are an array reference, which is always true */
    PV *joined = pl_join("", initials);
    bsec_set_np_length(section, pv_fmt("%s-i", part->name), pv_int((long long)pl_length(joined)));
    return info;
}

PV *bin_parsename(PV *section, PV *namestr, PV *fieldname) {
    (void)fieldname;
    BNameConfig config;
    bglue_name_config(&config, NULL);
    BNameResult r;
    memset(&r, 0, sizeof r);
    char *error = NULL;
    bool ok = bname_parsename(&config, pv_s(namestr), &r, &error);
    if (!ok) {
        PV *message = pv_str(error);
        free(error);
        bname_result_free(&r);
        pl_die("bibtex.pm:1799", "BibTeX subsystem: %s", pv_s(message));
    }
    bglue_name_messages(&r);
    PV *params = pv_hash();
    PV *strip = pv_hash();
    for (size_t i = 0; i < r.part_count; ++i) {
        const BNamePart *part = &r.parts[i];
        pv_set(params, part->name, bglue_name_part(section, part));
        if (part->strip < 0) {
            pv_set(strip, part->name, pv_undef());
        } else {
            pv_set(strip, part->name, pv_int(part->strip));
        }
    }
    if (r.has_strip) {
        pv_set(params, "strip", strip);
    }
    bname_result_free(&r);
    return bename_new(params);
}

PV *bin_parsename_x(PV *section, PV *namestr, PV *fieldname, PV *key) {
    PV *nameparts = bdm_get_constant_value(bcfg_get_dm(), K("nameparts"));
    BNameConfig config;
    bglue_name_config(&config, nameparts);
    BNameResult r;
    memset(&r, 0, sizeof r);
    char *error = NULL;
    bool ok = bname_parsename_x(&config, pv_s(namestr), pv_s(fieldname), pv_s(key), &r, &error);
    if (!ok) {
        PV *message = pv_str(error);
        free(error);
        bname_result_free(&r);
        pl_not_implemented(pv_s(message));
    }
    bglue_name_messages(&r);
    /* %pernameopts: each option expanded, later ones overwriting earlier ones */
    PV *pernameopts = pv_hash();
    PV *name_options = pv_get(bconst_CONFIG_BIBLATEX_OPTIONS, "NAME");
    for (size_t i = 0; i < r.option_count; ++i) {
        PV *option = pv_str(r.options[i].name);
        PV *input = pv_get(pv_get(name_options, pv_s(option)), "INPUT");
        PV *expanded = butil_expand_option_input(option, pv_str(r.options[i].value), input);
        /* undef when there are none: Perl's foreach over $oo->@* then runs no times */
        for (size_t j = 0; j < pv_count(expanded); ++j) {
            PV *pair = pv_at(expanded, j);
            pv_set(pernameopts, pv_s(pv_at(pair, 0)), pv_at(pair, 1));
        }
    }
    /* Perl: hash order. Biber walks `keys %nps`; the order changes only the order of Name->new's arguments. */
    PV *params = pv_hash();
    for (size_t i = 0; i < r.part_count; ++i) {
        const BNamePart *part = &r.parts[i];
        pv_set(params, part->name, bglue_name_part(section, part));
    }
    if (r.hashid != NULL) {
        pv_set(params, "hashid", pv_str(r.hashid));
    }
    for (size_t i = 0; i < pv_keys_count(pernameopts); ++i) {
        pv_set(params, pv_key_at(pernameopts, i), pv_value_at(pernameopts, i));
    }
    bname_result_free(&r);
    return bename_new(params);
}

/* ---- dates (Biber/Input/file/bibtex.pm _datetime) ---- */

PV *bin__datetime(PV *bibentry, PV *entry, PV *field, PV *key) {
    PV *secnum = bb_get_current_section(bb_MASTER);
    PV *section = bsecs_get_section(bb_sections(bb_MASTER), secnum);
    BDateOptions options;
    memset(&options, 0, sizeof options);
    options.julian = pv_true(bcfg_getblxoption(pv_undef(), K("julian"), pv_undef(), pv_undef()));
    PV *gregorianstart = bcfg_getblxoption(pv_undef(), K("gregorianstart"), pv_undef(), pv_undef());
    if (pv_defined(gregorianstart)) {
        options.gregorianstart = pv_s(gregorianstart);
    }
    PV *value = tbe_get(entry, pl_nfc(field));
    PV *year = tbe_get(entry, K("year"));
    PV *month = tbe_get(entry, K("month"));
    BDateInput input;
    memset(&input, 0, sizeof input);
    input.field = pv_s(field);
    if (pv_defined(value)) {
        input.value = pv_s(value);
    }
    input.entrytype = pv_s(bent_get_field(bibentry, K("entrytype")));
    input.key = pv_s(key);
    input.datasource = pv_s(bsec_get_keytods(section, key));
    if (pv_defined(year)) {
        input.entry_year = pv_s(year);
    }
    if (pv_defined(month)) {
        input.entry_month = pv_s(month);
    }
    BDateResult r;
    memset(&r, 0, sizeof r);
    char *error = NULL;
    bool ok = bdate_datetime(&options, &input, &r, &error);
    if (!ok) {
        PV *message = pv_str(error);
        free(error);
        bdate_result_free(&r);
        pl_not_implemented(pv_s(message));
    }
    /* The sets log nothing, so setting them all before giving the warnings keeps Biber's output. */
    for (size_t i = 0; i < r.set_count; ++i) {
        const BDateSet *set = &r.sets[i];
        switch (set->kind) {
        case BDATE_SET_FIELD:
            bent_set_field(bibentry, pv_str(set->name), pv_str(set->value));
            break;
        case BDATE_SET_DATAFIELD:
            bent_set_datafield(bibentry, pv_str(set->name), pv_str(set->value));
            break;
        }
    }
    for (size_t i = 0; i < r.warning_count; ++i) {
        const BDateWarning *w = &r.warnings[i];
        if (w->with_entry) {
            biber_warn(pv_str(w->text), bibentry);
        } else {
            biber_warn(pv_str(w->text), pv_undef());
        }
    }
    bdate_result_free(&r);
    return pv_undef();
}

/* ---- the glue's run state ---- */
static void bglue_free_bibtex(void) {
    bbt_context_free(bglue_bt);
    bglue_bt = NULL;
    brec_sets_free(bglue_sets);
    bglue_sets = NULL;
}

void bglue_init_globals(void) {
    bglue_free_collators();
    bglue_free_bibtex();
}

void bglue_end(void) {
    bglue_free_collators();
    bglue_free_bibtex();
}
