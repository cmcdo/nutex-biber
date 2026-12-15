/* nutex-biber, a C port of Biber 2.21 for NuTeX: Artistic License 2.0 (LICENSE), with the notices in NOTICE.
 * Ported from Biber 2.21's lib/Biber/LaTeX/Recode.pm. */
/* Biber::LaTeX::Recode of Biber 2.21: latex_decode (LaTeX macros to Unicode, applied to every non-verbatim field of a .bib
 * file) and latex_encode (Unicode to LaTeX macros, for --output-safechars), with the maps of Biber's recode_data.xml
 * (src/biber_recodetab.c, made by tools/make_biber_recode.py). Each regular expression of Recode.pm is reproduced by
 * hand, with the same order of substitutions, the same alternation order (decode: longest macro first; encode: keys in code
 * point order) and the same backtracking, so that its quirks come out the same.
 *
 * Text is UTF-8 (Perl character strings). */
#ifndef NUTEX_TEX_BIBER_RECODE_H
#define NUTEX_TEX_BIBER_RECODE_H

#include <stddef.h>

/* The decode and encode maps for a pair of set names, as Recode->init_sets(decodecharsset, output_safecharsset) builds
 * them. recode_data.xml has the sets "base" and "full"; any other name (such as "null") selects no map, which leaves only
 * the generic steps of latex_decode and makes latex_encode return its input. */
typedef struct BrecSets BrecSets;

BrecSets *brec_sets_new(const char *decode_set, const char *encode_set);
void brec_sets_free(BrecSets *sets);

/* latex_decode($text) with its default options (normalize to NFD). Returns a malloc'd string (its length in *out_n), or NULL
 * when the text asks for something this module does not do (a \char beyond U+10FFFF), with *error set to a static message
 * naming it. */
char *brec_latex_decode(const BrecSets *sets, const char *s, size_t n, size_t *out_n, const char **error);

/* latex_encode($text). Returns a malloc'd string (its length in *out_n). */
char *brec_latex_encode(const BrecSets *sets, const char *s, size_t n, size_t *out_n);

#endif
