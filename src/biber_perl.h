/* nutex-biber, a C port of Biber 2.21 for NuTeX: Artistic License 2.0 (LICENSE), with the notices in NOTICE.
 * This file: written for nutex-biber (Perl's built-ins as Biber 2.21 uses them). */
/* Perl's built-ins as NuTeX's Biber uses them, over PVs (biber_pv.h): strings by character, case and normalisation, regular
 * expressions with Perl's syntax and semantics, MD5, numbers, and the Biber logger. Implemented in biber_perl.c on top of
 * biber_uni (Unicode), biber_regex (patterns) and biber_collate (sorting).
 *
 * Every function takes and returns PVs from the run's arena; a NULL PV is taken as undef. Strings are UTF-8 Perl character
 * strings: lengths and offsets given in characters are code points, as Perl's are. */
#ifndef NUTEX_TEX_BIBER_PERL_H
#define NUTEX_TEX_BIBER_PERL_H

#include "biber_pv.h"

#include <stdbool.h>
#include <stddef.h>

/* ---- strings ---- */
PV *pl_lc(PV *s);
PV *pl_uc(PV *s);
PV *pl_fc(PV *s);
PV *pl_ucfirst(PV *s);
PV *pl_lcfirst(PV *s);
PV *pl_nfd(PV *s);
PV *pl_nfc(PV *s);
PV *pl_nfkd(PV *s);
size_t pl_length(PV *s);                                  /* characters */
PV *pl_substr(PV *s, long offset, long length);           /* Perl's substr with a length (negative values as in Perl) */
PV *pl_substr_from(PV *s, long offset);                   /* substr($s, $offset) */
long pl_index(PV *s, PV *needle, long position);          /* characters; -1 when absent */
PV *pl_concat(PV *a, PV *b);
PV *pl_concat3(PV *a, PV *b, PV *c);
PV *pl_join(const char *separator, PV *array);
PV *pl_repeat(PV *s, size_t times);                       /* the x operator */
PV *pl_sprintf(const char *format, ...);                  /* C's printf formats; use %s with pv_s() for strings */
bool pl_eq(PV *a, PV *b);                                 /* eq */
int pl_cmp(PV *a, PV *b);                                 /* cmp */
PV *pl_num_str(double n);                                 /* a number as Perl prints it ("%.15g") */
bool pl_is_ascii_digit_string(PV *s);                     /* /\A\d+\z/ with ASCII digits only */
PV *pl_md5_hex(PV *s);                                    /* Digest::MD5::md5_hex of the UTF-8 encoding of s */
PV *pl_trim(PV *s);                                       /* s/\A\s+//xms; s/\s+\z//xms (Biber::Utils' strip-style trims) */

/* Grapheme clusters (Unicode::GCString). */
size_t pl_gc_length(PV *s);
PV *pl_gc_substr(PV *s, long offset, long length);

/* ---- regular expressions with Perl's syntax ----
 * `flags` is a string of Perl's modifiers: any of "i", "m", "s", "x", "g". Patterns are compiled once and cached (a pattern
 * given as a C string literal is cached by its address; a PV pattern by its text). A pattern that does not compile, or that
 * runs past the step budget, is a Biber error naming the pattern (pl_regex_error). */
bool pl_match(PV *subject, const char *pattern, const char *flags);
bool pl_match_pv(PV *subject, PV *pattern, const char *flags);
/* A match that also returns its captures: $1.. in captures[1..] ($& in captures[0]), an array; NULL when no match. With "g",
 * every capture of every match in order (list context m//g), and captures[0] is not included. */
PV *pl_match_captures(PV *subject, const char *pattern, const char *flags);
PV *pl_match_captures_pv(PV *subject, PV *pattern, const char *flags);
/* s/pattern/replacement/flags: the replacement is a template as in a Perl replacement part: $1..$9, ${1}, $& and the
 * escapes \\ \$ \n \t; it is not code (no /e). Returns the new string; *count (if not NULL) gets the number of substitutions. */
PV *pl_subst(PV *subject, const char *pattern, const char *replacement, const char *flags, size_t *count);
PV *pl_subst_pv(PV *subject, PV *pattern, PV *replacement, const char *flags, size_t *count);
/* s///ee as Biber's Utils::ireplace does it: the replacement is evaluated as a Perl double-quoted string. */
PV *pl_subst_ee(PV *subject, PV *pattern, PV *replacement, const char *flags, size_t *count);
/* split(/pattern/, subject, limit) with Perl's rules (limit 0: trailing empty fields removed; a pattern with captures returns
 * them too; a leading empty field is kept unless the match was empty). */
PV *pl_split(const char *pattern, const char *flags, PV *subject, long limit);
PV *pl_split_pv(PV *pattern, const char *flags, PV *subject, long limit);
/* m/$pattern/g in list context, giving where each match is: an array of [start, end] arrays, offsets in characters ($-[0]
 * and $+[0] of each match, as a `while (m//g)` loop sees them; without "g", the first match only). Empty when nothing
 * matches. */
PV *pl_match_offsets_pv(PV *subject, PV *pattern, const char *flags);
/* quotemeta */
PV *pl_quotemeta(PV *s);

/* ---- the logger and Biber's warnings and errors ----
 * `where` is the Perl source position Biber's .blg names, such as "Biber.pm:421" (the file's base name and the line of the
 * logger call in Biber 2.21). Debug and trace messages are not written (Biber's default level is INFO), so the port leaves
 * them out. */
void pl_info(const char *where, const char *format, ...) __attribute__((format(printf, 2, 3)));
void pl_warn(const char *where, const char *format, ...) __attribute__((format(printf, 2, 3)));    /* $logger->warn */
void pl_error_log(const char *where, const char *format, ...) __attribute__((format(printf, 2, 3))); /* $logger->error */
/* Biber::Utils::biber_warn($warning, $entry): the warning is kept for the end of the run (and added to the entry's warnings
 * when an entry is given, through bent_add_warning). */
void biber_warn(PV *warning, PV *entry);
/* Biber::Utils::biber_error($error, $nodie): logs the error, counts it and, unless nodie or the nodieonerror option, ends the
 * run (a longjmp to the driver, which writes no .bbl). */
void biber_error(PV *error, bool nodie);
/* $logger->logdie / croak: an internal error that ends the run with the message. */
void pl_die(const char *where, const char *format, ...) __attribute__((format(printf, 2, 3))) __attribute__((noreturn));

/* An explicit error for a feature of Biber that NuTeX does not implement: ends the run with
 * "Not implemented: <feature>". */
void pl_not_implemented(const char *feature) __attribute__((noreturn));

#endif
