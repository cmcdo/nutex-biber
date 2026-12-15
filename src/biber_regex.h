/* nutex-biber, a C port of Biber 2.21 for NuTeX: Artistic License 2.0 (LICENSE), with the notices in NOTICE.
 * This file: written for nutex-biber (Perl 5.38's regular expressions as Biber 2.21 uses them). */
/* Perl 5.38's regular expressions for NuTeX's Biber: the patterns of \DeclareSourcemap steps (Biber::Utils imatch and
 * ireplace) and of the noinit, nosort, nolabel, nolabelwidthcount and nonamestring options, matched on UTF-8 text with
 * Perl's Unicode rules (Biber's `use v5.24` turns on unicode_strings).
 *
 * A pattern compiles once (bre_compile) into an immutable BRe that any number of threads may match at the same time. The
 * matcher backtracks on an explicit stack with a step budget, so that a catastrophic pattern ends with an error instead
 * of running for ever. Positions are byte offsets into the subject, always on character boundaries.
 *
 * What is not implemented is an explicit error naming the construct, at compile time where it can be known then: code
 * blocks (?{...}), recursion (?R) (?1) (?&name), conditionals (?(1)...), branch reset (?|...), verbs (*...), \G, \K,
 * \N{name}, \b{...}, script properties such as \p{Latin}, /a /l /xx, variable-length lookbehind other than an alternation of
 * fixed lengths, duplicate group names, code points above U+10FFFF, and, under /i, characters whose full case folding is
 * several characters (ß, ﬁ, ...).
 *
 * Captures follow Perl 5.38 where it differs from a plain backtracking engine: leaving an alternative unsets the groups
 * in it, a quantified group of a fixed length (CURLYN, CURLYM) is unset after no iteration, and a negative lookahead
 * whose body failed leaves the groups it set as Perl does.
 */
#ifndef NUTEX_TEX_BIBER_REGEX_H
#define NUTEX_TEX_BIBER_REGEX_H

#include "biber_str.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Flags of bre_compile, as Perl's pattern modifiers. Note that `m/$qr/xms` with a compiled qr// does not apply the outer
 * modifiers to it: Biber's imatch and ireplace match with /i or nothing (and /g), whatever their /xms says. */
#define BRE_I 1u /* /i: case-insensitive, by Unicode simple case folding */
#define BRE_M 2u /* /m: ^ and $ also at line ends */
#define BRE_S 4u /* /s: . also matches \n */
#define BRE_X 8u /* /x: white space and # comments outside classes are ignored */

#define BRE_UNSET SIZE_MAX /* the offsets of a group that took no part in the match (Perl's undef) */

typedef struct BRe BRe;

typedef struct {
    size_t start; /* byte offset, or BRE_UNSET */
    size_t end;   /* byte offset after the last byte, or BRE_UNSET */
} BReSpan;

typedef struct {
    BReSpan *spans; /* spans[0] is the whole match, spans[n] capture group n */
    size_t count;   /* 1 + bre_group_count(re) once bre_match has filled it */
} BReMatch;

/* Compiles a pattern given as UTF-8. Returns NULL with a message in `error` when the pattern is not valid Perl or uses
 * what is not implemented. */
BRe *bre_compile(const char *pattern, size_t length, unsigned flags, char *error, size_t error_size);

void bre_free(BRe *re);

/* The number of capture groups ($1, $2, ...). */
size_t bre_group_count(const BRe *re);

/* The leftmost match that starts at or after byte `start` (whose lookbehinds may see what is before it). Returns 1 with the
 * spans in *out (allocated or grown here; free with bre_match_free), 0 when there is none, -1 with a message (the subject
 * is not well-formed UTF-8, the step budget ran out, ...). */
int bre_match(const BRe *re, const char *subject, size_t length, size_t start, BReMatch *out, char *error, size_t error_size);
/* bre_match in two steps, for many matches in one subject: bre_subject_ok checks the subject (false with a message, as bre_match
 * gives -1), then bre_match_checked finds each match in a subject that was found ok, without checking it again. */
bool bre_subject_ok(const BRe *re, const char *subject, size_t length, char *error, size_t error_size);
int bre_match_checked(const BRe *re, const char *subject, size_t length, size_t start, BReMatch *out, char *error,
                      size_t error_size);

void bre_match_free(BReMatch *match);

/* Perl's `my @list = ($subject =~ m/$re/g)`: every match from the left, a match that is empty where the previous empty
 * match ended being refused (the engine then looks for a longer one there, then moves on). With capture groups, the list
 * holds every group of every match, BRE_UNSET for those that took no part; without, the whole matches. *spans is
 * allocated (free it), *count is its length; an empty list means no match. Returns false with a message on error. */
bool bre_match_all(const BRe *re, const char *subject, size_t length, BReSpan **spans, size_t *count, char *error,
                   size_t error_size);

/* Biber's ireplace: `$subject =~ s/$re/$replacement/eeg` (without /g when `global` is false) where the replacement was
 * wrapped in double quotes, so that each match is replaced by the Perl double-quoted string `replacement` evaluated after
 * that match: $1 ${1} $& $` $' interpolate (an unset group as the empty string), the escapes \t \n \r \f \b \a \e \0..
 * \x.. \x{...} \o{...} \N{U+...} \cX work, \u \l \U \L \F \Q ... \E change case or quote, and any other backslashed
 * character stands for itself. Other Perl code in the string (a variable other than those, such as $'name, a subscript,
 * an array, an unescaped double quote that ends the string) is an error, and so is what Perl refuses to compile ($01; an
 * \L \U or \F right after another case modifier while an \L \U or \F is open). The result is appended to *out; *substitutions (if not
 * NULL) receives the number of matches replaced. Returns false with a message on error, *out then holding part of a
 * result. */
bool bre_substitute(const BRe *re, const char *subject, size_t length, const char *replacement, size_t replacement_length,
                    bool global, BStr *out, size_t *substitutions, char *error, size_t error_size);

#endif
