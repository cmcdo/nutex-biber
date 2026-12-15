/* nutex-biber, a C port of Biber 2.21 for NuTeX: Artistic License 2.0 (LICENSE), with the notices in NOTICE.
 * This file: written for nutex-biber. */
/* nutex-biber: a C port of Biber 2.21 (Philip Kime and François Charette), made for NuTeX. Artistic License 2.0 (LICENSE).
 *
 * The one public header of libnutexbiber.a. A run reads a control file (.bcf) that biblatex wrote and gives the .bbl, the
 * .blg and the terminal text that `biber FILE.bcf` would give; it writes no file. Every question it asks of the file system
 * (does a path exist, is a file empty, what does a file hold, where does kpsewhich find a name) goes through the caller's
 * NbIo, so that the caller can record the answers and know when a later run would give the same result.
 *
 * A run is not reentrant: one run at a time per process. */
#ifndef NUTEX_BIBER_H
#define NUTEX_BIBER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* The file system as a run sees it. Every function must be given. */
typedef struct NbIo {
    void *context;                                                        /* passed to each function */
    bool (*exists)(void *context, const char *path);                      /* Perl's -e */
    bool (*nonempty)(void *context, const char *path);                    /* Perl's -s */
    /* The bytes of the regular file at path, false when it cannot be read. They must stay valid until the run returns. */
    bool (*read)(void *context, const char *path, const uint8_t **data, size_t *length);
    /* kpsewhich NAME in the TeX tree (BIBINPUTS for a .bib name, TEXINPUTS else; not the working directory, which Biber looks in
     * itself): the path, or NULL. The string must stay valid until the run returns. */
    const char *(*kpsewhich)(void *context, const char *name);
} NbIo;

typedef enum {
    NB_RUN_OK,                  /* the .bbl was made (perhaps with warnings) */
    NB_RUN_ERROR,               /* Biber stopped with an error: no .bbl */
    NB_RUN_NOT_IMPLEMENTED      /* a feature the port does not have: no .bbl */
} NbRunStatus;

typedef struct {
    NbRunStatus status;
    char *bbl;                  /* the .bbl's bytes (NB_RUN_OK; empty when there are no data sources), NUL-terminated */
    size_t bbl_length;
    bool remove_bbl;            /* NB_RUN_ERROR: Biber deleted the .bbl (a malformed control file); otherwise it had already
                                 * truncated it, as Biber opens it before reading the control file */
    char *blg;                  /* the .blg's bytes, NUL-terminated */
    size_t blg_length;
    char *screen;               /* what Biber prints on the terminal, NUL-terminated */
    size_t screen_length;
    char *bbl_path;             /* where the .bbl goes (the control file's name with .bbl, in the output directory) */
    char *blg_path;
    char feature[512];          /* NB_RUN_NOT_IMPLEMENTED: the feature */
    int warnings;
    int errors;
} NbRunResult;

/* One run of Biber on a control file (FILE or FILE.bcf), as `biber [--output-directory DIR] FILE` runs in the working directory
 * (output_dir NULL: none). The result is filled in whatever happens; free it with nutex_biber_result_free. */
void nutex_biber_run(const char *bcf_name, const char *output_dir, const NbIo *io, NbRunResult *result);
void nutex_biber_result_free(NbRunResult *result);

/* "2.21": the Biber this is a port of, and whose .bbl it gives. */
extern const char nutex_biber_version[];

/* ---- Collation for other programs ----
 *
 * The collation Biber sorts with, for programs that sort words the way a bibliography is sorted (NuTeX's index program,
 * nuindex). Any number of collators may exist; as with a run, one call at a time per process (the Unicode tables are made
 * on first use). */

typedef struct NbCollator NbCollator;

/* The collator Biber 2.21 sorts a list with for a sorting locale under biblatex's defaults (sortcase, sortupper):
 * Unicode::Collate::Locale->new(locale => L) changed to level 4, variable non-ignorable, upper_before_lower 1, text normalised
 * to NFD. `language` is a language name of babel or polyglossia, which Biber's map turns into a locale ("swedish" is sv-SE),
 * or a locale ("sv", "de-DE", "de_phonebook", "es_traditional"). A locale that Unicode::Collate::Locale does not tailor gives
 * the order of the DUCET (nutex_biber_collator_locale says "default"). NULL, with the reason in error (NUL-terminated, cut to
 * error_size), when it cannot be made: a locale whose tailoring is not implemented (Chinese, Japanese, Korean). */
NbCollator *nutex_biber_collator_new(const char *language, char *error, size_t error_size);
void nutex_biber_collator_free(NbCollator *collator);

/* The tailoring the collator uses, as Unicode::Collate::Locale's getlocale names it ("sv", "de__phonebook"), or "default". */
const char *nutex_biber_collator_locale(const NbCollator *collator);

/* The sort key of `length` bytes of UTF-8 text (malloc'd, with a NUL after its *key_length bytes): two texts collate as their
 * keys compare with nutex_biber_key_compare. The key is Unicode::Collate's getSortKey, so equal keys are texts that the
 * collation does not tell apart (canonically equivalent texts, for example). */
char *nutex_biber_sort_key(const NbCollator *collator, const char *text, size_t length, size_t *key_length);

/* -1, 0 or 1 as key a sorts before, with or after key b (bytes compared, then the shorter first). */
int nutex_biber_key_compare(const char *a, size_t a_length, const char *b, size_t b_length);

/* The letter group of a text, for the headings of an index (written for nutex-biber; Biber has no such thing). A text that
 * begins with a letter (\p{L}) whose collation gives it a primary weight belongs to the group of its first primary weight:
 * texts that differ only in accents or case are in one group (É with E in French), a letter that the locale sorts as a letter
 * of its own makes its own group (Swedish Ä after Z, Czech Č after C), and so does a contraction (Czech ch, after h).
 * True with *group the primary weight and, when heading is not NULL, *heading (malloc'd UTF-8, NFC) the name of the group: the
 * first of a to z whose collation is that weight alone (Éclair: "e"; Swedish words with w are under v), else, of the text's
 * first one to four characters, the longest whose collation is that weight alone, first without accents, then as written
 * (Swedish Äpple: "ä"; Czech chata: "ch"), else the text's first letter with its accents; titlecased when `upper` (the first
 * letter in titlecase, the rest in lowercase: "E", "Ä", "Ch"), else in lowercase. False when the text does not begin with
 * such a letter. */
bool nutex_biber_letter_group(const NbCollator *collator, const char *text, size_t length, bool upper, uint32_t *group,
                              char **heading);

#endif
