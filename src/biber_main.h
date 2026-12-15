/* nutex-biber, a C port of Biber 2.21 for NuTeX: Artistic License 2.0 (LICENSE), with the notices in NOTICE.
 * Ported from Biber 2.21's lib/Biber.pm and bin/biber. */
/* Biber (Biber.pm): the Biber object, the driver of a run (bin/biber), parse_ctrlfile and prepare; and the file subs of
 * Biber::Utils, which go through biber_io.c (biber_main.c). */
#ifndef NUTEX_TEX_BIBER_MAIN_H
#define NUTEX_TEX_BIBER_MAIN_H

#include "biber_pv.h"
#include "biber_str.h"

#include <stdbool.h>

/* $Biber::MASTER */
extern PV *bb_MASTER;

PV *bb_new(PV *opts, PV *argv);                         /* Biber->new(%opts) */
void bb_display_end(PV *self);                /* Biber::display_end (does not exit: the driver ends the run) */
PV *bb_sections(PV *self);
void bb_add_sections(PV *self, PV *sections);
PV *bb_datalists(PV *self);
PV *bb_langtags(PV *self);
void bb_set_output_obj(PV *self, PV *obj);
PV *bb_get_preamble(PV *self);
PV *bb_get_output_obj(PV *self);
void bb_set_current_section(PV *self, PV *secnum);
PV *bb_get_current_section(PV *self);
void bb_parse_ctrlfile(PV *self, PV *ctrl_file);
void bb_prepare(PV *self);

/* kpsewhich NAME as Biber runs it (undef when not found). */
PV *bmain_kpsewhich(PV *name);

/* What one run gives. */
typedef enum {
    BIBER_RUN_OK,               /* the .bbl was made (perhaps with warnings) */
    BIBER_RUN_ERROR,            /* Biber stopped with an error: no .bbl */
    BIBER_RUN_NOT_IMPLEMENTED   /* a feature NuTeX's Biber does not have: no .bbl */
} BiberRunStatus;

typedef struct {
    BiberRunStatus status;
    BStr bbl;                   /* the .bbl's bytes (BIBER_RUN_OK; empty when there are no data sources) */
    bool remove_bbl;            /* BIBER_RUN_ERROR: Biber deleted the .bbl (a malformed control file); otherwise it had
                                 * already truncated it, as Biber opens it before reading the control file */
    BStr blg;                   /* the .blg's */
    BStr screen;                /* what Biber prints on the terminal */
    char *bbl_path;             /* where the .bbl goes (the control file's name with .bbl, in the output directory) */
    char *blg_path;
    char feature[512];          /* BIBER_RUN_NOT_IMPLEMENTED: the feature */
    int warnings;
    int errors;
} BiberRunResult;

/* One run of Biber on a control file (FILE or FILE.bcf), as `biber FILE` runs with the working directory as it is and the
 * output directory `output_dir` (NULL: none). Every file it reads goes through biber_io.c (the caller's NbIo). */
void biber_run(const char *bcf_name, const char *output_dir, BiberRunResult *result);
void biber_run_result_free(BiberRunResult *result);

#endif
