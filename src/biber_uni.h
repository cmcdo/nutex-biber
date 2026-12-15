/* nutex-biber, a C port of Biber 2.21 for NuTeX: Artistic License 2.0 (LICENSE), with the notices in NOTICE.
 * Ported from Perl 5.38's Unicode database (the Unicode Character Database 15.0.0) and sombok 2.4.0 (IKEDA Soji). */
/* Unicode for NuTeX's Biber, exactly as Biber 2.21 sees it through the Perl it is built with (Perl 5.38, whose database is
 * Unicode 15.0.0, read from the oracle's data/unicore by tools/make_biber_tables.py into src/biber_unitab.c):
 *
 * - normalization as Unicode::Normalize 1.32 (NFD, NFC, NFKD, NFKC);
 * - Perl's lc, uc, ucfirst, lcfirst and fc (full mappings with SpecialCasing's unconditional entries; like Perl, no
 *   context-sensitive mapping: lc of a final capital sigma is always U+03C3);
 * - the character properties Perl's regular expressions use (\w, \s, \d, \h, \v, \p{...}, [[:punct:]]);
 * - Perl's \X (extended grapheme clusters of Unicode 15.0, UAX #29);
 * - grapheme clusters as Unicode::GCString 2013.10 counts them (sombok 2.4.0 with its own Unicode 8.0.0 data, the default
 *   options of Unicode::GCString->new($string)), which Biber uses for its substr and length in labels.
 *
 * Strings are UTF-8 (Perl character strings: a surrogate is three bytes, as Perl writes it). A byte that does not start a
 * well-formed sequence is read as U+FFFD and skipped alone; nothing is ever read past the given length. Every function that
 * returns text returns a malloc'd string with a NUL after its *out_n bytes (it never returns NULL: running out of memory ends
 * the process, as xalloc.h does). */
#ifndef NUTEX_TEX_BIBER_UNI_H
#define NUTEX_TEX_BIBER_UNI_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* General categories (Perl's \p{Gc=...}); unassigned code points are BU_GC_CN. */
typedef enum {
    BU_GC_LU, BU_GC_LL, BU_GC_LT, BU_GC_LM, BU_GC_LO,
    BU_GC_MN, BU_GC_MC, BU_GC_ME,
    BU_GC_ND, BU_GC_NL, BU_GC_NO,
    BU_GC_PC, BU_GC_PD, BU_GC_PS, BU_GC_PE, BU_GC_PI, BU_GC_PF, BU_GC_PO,
    BU_GC_SM, BU_GC_SC, BU_GC_SK, BU_GC_SO,
    BU_GC_ZS, BU_GC_ZL, BU_GC_ZP,
    BU_GC_CC, BU_GC_CF, BU_GC_CS, BU_GC_CO, BU_GC_CN,
    BU_GC_COUNT
} BuGeneralCategory;

/* Sets of general categories, as bit masks over BuGeneralCategory (1u << category). */
#define BU_GCM(category) (1u << (category))
#define BU_GCM_L (BU_GCM(BU_GC_LU) | BU_GCM(BU_GC_LL) | BU_GCM(BU_GC_LT) | BU_GCM(BU_GC_LM) | BU_GCM(BU_GC_LO))
#define BU_GCM_LC (BU_GCM(BU_GC_LU) | BU_GCM(BU_GC_LL) | BU_GCM(BU_GC_LT))
#define BU_GCM_M (BU_GCM(BU_GC_MN) | BU_GCM(BU_GC_MC) | BU_GCM(BU_GC_ME))
#define BU_GCM_N (BU_GCM(BU_GC_ND) | BU_GCM(BU_GC_NL) | BU_GCM(BU_GC_NO))
#define BU_GCM_P (BU_GCM(BU_GC_PC) | BU_GCM(BU_GC_PD) | BU_GCM(BU_GC_PS) | BU_GCM(BU_GC_PE) | BU_GCM(BU_GC_PI) | \
                  BU_GCM(BU_GC_PF) | BU_GCM(BU_GC_PO))
#define BU_GCM_S (BU_GCM(BU_GC_SM) | BU_GCM(BU_GC_SC) | BU_GCM(BU_GC_SK) | BU_GCM(BU_GC_SO))
#define BU_GCM_Z (BU_GCM(BU_GC_ZS) | BU_GCM(BU_GC_ZL) | BU_GCM(BU_GC_ZP))
#define BU_GCM_C (BU_GCM(BU_GC_CC) | BU_GCM(BU_GC_CF) | BU_GCM(BU_GC_CS) | BU_GCM(BU_GC_CO) | BU_GCM(BU_GC_CN))

/* The general category of `cp` (a BuGeneralCategory; BU_GC_CN past U+10FFFF). */
int bu_general_category(uint32_t cp);
/* Whether the general category of `cp` is in `mask` (BU_GCM_...): \p{L} is bu_in_categories(cp, BU_GCM_L). */
bool bu_in_categories(uint32_t cp, uint32_t mask);
/* The short name of a general category ("Lu", ... "Cn"), or NULL for a value out of range. */
const char *bu_category_name(int category);

/* Perl's classes (with Unicode rules, as Biber's `use v5.24` strings have them). */
bool bu_is_word(uint32_t cp);        /* \w = \p{Word} */
bool bu_is_space(uint32_t cp);       /* \s = \p{XPerlSpace} */
bool bu_is_digit(uint32_t cp);       /* \d = \p{Nd} */
bool bu_is_hspace(uint32_t cp);      /* \h = \p{Blank} */
bool bu_is_vspace(uint32_t cp);      /* \v = [\x0A-\x0D\x85\x{2028}\x{2029}] */
bool bu_is_letter(uint32_t cp);      /* \p{L} */
bool bu_is_upper(uint32_t cp);       /* \p{Lu} */
bool bu_is_lower(uint32_t cp);       /* \p{Ll} */
bool bu_is_title(uint32_t cp);       /* \p{Lt} */
bool bu_is_mark(uint32_t cp);        /* \p{M} */
bool bu_is_number(uint32_t cp);      /* \p{N} */
bool bu_is_punct(uint32_t cp);       /* \p{P} (Perl's \p{Punct} is the same) */
bool bu_is_symbol(uint32_t cp);      /* \p{S} */
bool bu_is_separator(uint32_t cp);   /* \p{Z} */
bool bu_is_other(uint32_t cp);       /* \p{C} (unassigned code points included) */
bool bu_is_alpha(uint32_t cp);       /* \p{Alpha} = \p{Alphabetic} = [[:alpha:]] */
bool bu_is_alnum(uint32_t cp);       /* \p{Alnum} = [[:alnum:]] = \p{XPosixAlnum} */
bool bu_is_posix_punct(uint32_t cp); /* [[:punct:]] = \p{XPosixPunct}: \p{P} and the ASCII symbols */
bool bu_is_uppercase(uint32_t cp);   /* \p{Upper} = \p{Uppercase} = [[:upper:]] (not only Lu) */
bool bu_is_lowercase(uint32_t cp);   /* \p{Lower} = \p{Lowercase} = [[:lower:]] (not only Ll) */
bool bu_is_dash(uint32_t cp);        /* \p{Dash} */
bool bu_is_diacritic(uint32_t cp);   /* \p{Dia} = \p{Diacritic} */
bool bu_is_hex_digit(uint32_t cp);   /* \p{ASCII_Hex_Digit} = [0-9A-Fa-f] */
bool bu_is_ext_pict(uint32_t cp);    /* \p{Extended_Pictographic} */

/* The canonical combining class of `cp` (0 past U+10FFFF). */
int bu_ccc(uint32_t cp);

/* Normalization forms (Unicode::Normalize 1.32: NFD, NFC, NFKD, NFKC). */
char *bu_nfd(const char *s, size_t n, size_t *out_n);
char *bu_nfc(const char *s, size_t n, size_t *out_n);
char *bu_nfkd(const char *s, size_t n, size_t *out_n);
char *bu_nfkc(const char *s, size_t n, size_t *out_n);

/* Perl's lc, uc, fc, and ucfirst/lcfirst (the first character titlecased/lowercased, the rest untouched). */
char *bu_lc(const char *s, size_t n, size_t *out_n);
char *bu_uc(const char *s, size_t n, size_t *out_n);
char *bu_fc(const char *s, size_t n, size_t *out_n);
char *bu_ucfirst(const char *s, size_t n, size_t *out_n);
char *bu_lcfirst(const char *s, size_t n, size_t *out_n);

/* The simple (one code point) mappings: Perl's simple lowercase, uppercase, titlecase and case folding of `cp` (itself when
 * it has none). The simple fold is what /i compares for characters whose full fold is one character. */
uint32_t bu_simple_lower(uint32_t cp);
uint32_t bu_simple_upper(uint32_t cp);
uint32_t bu_simple_title(uint32_t cp);
uint32_t bu_simple_fold(uint32_t cp);

/* Decodes the character at s[*pos] (*pos < n) and moves *pos past it. A byte that does not start a well-formed sequence
 * gives U+FFFD and moves one byte; surrogates and noncharacters are read as themselves (Perl allows them in strings). */
uint32_t bu_decode(const char *s, size_t n, size_t *pos);

/* Perl's \X: the byte offset of the end of the extended grapheme cluster (Unicode 15.0) that starts at byte `pos`
 * (pos < n; returns n at most). */
size_t bu_perl_gcb_end(const char *s, size_t n, size_t pos);

/* Unicode::GCString (sombok 2.4.0, Unicode 8.0.0) of the n bytes at s: the number of grapheme clusters
 * (Unicode::GCString->new($s)->length) and the byte offset where cluster `index` begins (n when index >= the count). */
size_t bu_gcs_length(const char *s, size_t n);
size_t bu_gcs_offset(const char *s, size_t n, size_t index);

/* Unicode::GCString->new($s)->substr($offset, $length)->as_string, with sombok's rules: a negative offset counts from the
 * end (and, past the start, shortens the length), a negative length leaves that many clusters off the end, and a range out
 * of the string gives "". Both are counted in clusters. */
char *bu_gcs_substr(const char *s, size_t n, long offset, long length, size_t *out_n);

#endif
