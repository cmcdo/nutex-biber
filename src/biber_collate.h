/* nutex-biber, a C port of Biber 2.21 for NuTeX: Artistic License 2.0 (LICENSE), with the notices in NOTICE.
 * Ported from Unicode::Collate 1.31 and Unicode::Collate::Locale 1.31 (SADAHIRO Tomoyuki). */
/* Collation for NuTeX's Biber, exactly as Biber 2.21 collates through Unicode::Collate 1.31 (DUCET 13.0.0, UCA_Version 43,
 * the XS build) and Unicode::Collate::Locale 1.31: the same sort keys (byte for byte), so the same orders and ties, and the
 * same viewSortKey text.
 *
 * A collator is made as Unicode::Collate::Locale->new(locale => L) or ->new(locale => L, level => N), then changed with
 * ->change(key => value, ...) as Perl would: option values are the Perl strings (NULL for undef). Typical use, as Biber's
 * UCollate.pm does:
 *
 *     BColl *c = bcoll_new("en-US", 0, &err);              Unicode::Collate::Locale->new(locale => 'en-US')
 *     bcoll_option(c, "variable", &old)                     the value before ->change() ("shifted"), for the log
 *     BCollOption o[] = {{"level", "4"}, {"variable", "non-ignorable"}, {"normalization", "prenormalized"}, ...};
 *     bcoll_change(c, o, 3, &err);                          ->change(%collopts)
 *     bcoll_sort_key(c, text, length, &key);                ->getSortKey($text)
 *
 * Keys compare as Perl's `cmp` compares them (bytewise, then the shorter first): bcoll_key_compare.
 *
 * Not implemented, each an explicit error: the locales whose tailoring sets overrideCJK (ja, ko, zh__big5han, zh__gb2312han,
 * zh__pinyin, zh__stroke, zh__zhuyin), the options whose values are Perl code or arrays (preprocess, rearrange, overrideCJK,
 * overrideHangul and overrideOut other than undef), a UCA_Version other than 43, and the normalization forms FCD and FCC. */
#ifndef NUTEX_TEX_BIBER_COLLATE_H
#define NUTEX_TEX_BIBER_COLLATE_H

#include "biber_str.h"

#include <stdbool.h>
#include <stddef.h>

typedef struct BColl BColl;

typedef struct {
    const char *key;
    const char *value;  /* the Perl string, NULL for undef */
} BCollOption;

/* Unicode::Collate::Locale->new(locale => locale, level => level): level 0 leaves it out (the collator's level is then 4).
 * locale NULL or "" is the default locale. Returns NULL with a message in *err when it cannot be made (Perl would croak,
 * or the feature is not implemented). */
BColl *bcoll_new(const char *locale, int level, BStr *err);

/* ->change(key => value, ...) with the options in this order (Perl takes them from a hash, so order only matters for
 * alternate/variable, which this resolves as change() does). Keys Unicode::Collate does not know are ignored, as it ignores
 * them; the keys it refuses to change make an error, as Perl's croak does. After an error the collator is half-changed, as
 * Perl's is after the croak: free it, do not use it again. */
bool bcoll_change(BColl *c, const BCollOption *options, size_t count, BStr *err);

/* The value of option `key` as Perl holds it in the collator (for example "4" for level, "shifted" for variable, "NFD" for
 * normalization), written to *value; false (and *value empty) when it is undef or not an option of change(). This is what
 * ->change() returns as the old value of `key`, so Biber's "Overriding locale ... defaults 'K = V'" uses it. */
bool bcoll_option(const BColl *c, const char *key, BStr *value);

/* ->getlocale: the accepted locale ("default" when the locale has no tailoring), and whether it is "default". */
const char *bcoll_getlocale(const BColl *c);
bool bcoll_is_default_locale(const BColl *c);

/* ->version: the DUCET version, "13.0.0". */
const char *bcoll_version(const BColl *c);

/* ->getSortKey(text), replacing *key's contents. Text is UTF-8 (biber_uni.h's reading). */
void bcoll_sort_key(const BColl *c, const char *text, size_t length, BStr *key);

/* ->viewSortKey(text): the sort key shown as Unicode::Collate writes it ("[0A15 | 0020 | 0002 |]" and so on). */
void bcoll_view_sort_key(const BColl *c, const char *text, size_t length, BStr *out);

/* Perl's cmp of two sort keys: -1, 0 or 1. */
int bcoll_key_compare(const char *a, size_t a_length, const char *b, size_t b_length);

/* ->cmp(a, b): -1, 0 or 1. */
int bcoll_compare(const BColl *c, const char *a, size_t a_length, const char *b, size_t b_length);

void bcoll_free(BColl *c);

#endif
