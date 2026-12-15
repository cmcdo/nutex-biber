/* nutex-biber, a C port of Biber 2.21 for NuTeX: Artistic License 2.0 (LICENSE), with the notices in NOTICE.
 * This file: written for nutex-biber. */
/* The public entry of libnutexbiber.a (nutex_biber.h): one run of the port (biber_main.c) with the caller's NbIo. */
#include "nutex_biber.h"
#include "biber_io.h"
#include "biber_main.h"
#include "biber_xalloc.h"

#include <string.h>

const char nutex_biber_version[] = "2.21";

/* A NUL-terminated copy of a BStr's bytes. */
static char *copy_bytes(const BStr *from, size_t *length) {
    *length = from->length;
    char *to = xmalloc(from->length + 1);
    if (from->length > 0) {
        memcpy(to, bstr_cstr(from), from->length);
    }
    to[from->length] = 0;
    return to;
}

void nutex_biber_run(const char *bcf_name, const char *output_dir, const NbIo *io, NbRunResult *result) {
    memset(result, 0, sizeof *result);
    nbio_set(io);
    BiberRunResult run;
    biber_run(bcf_name, output_dir, &run);
    nbio_set(NULL);
    switch (run.status) {
    case BIBER_RUN_OK:
        result->status = NB_RUN_OK;
        break;
    case BIBER_RUN_ERROR:
        result->status = NB_RUN_ERROR;
        break;
    case BIBER_RUN_NOT_IMPLEMENTED:
        result->status = NB_RUN_NOT_IMPLEMENTED;
        break;
    }
    result->bbl = copy_bytes(&run.bbl, &result->bbl_length);
    result->blg = copy_bytes(&run.blg, &result->blg_length);
    result->screen = copy_bytes(&run.screen, &result->screen_length);
    result->remove_bbl = run.remove_bbl;
    result->bbl_path = run.bbl_path;
    result->blg_path = run.blg_path;
    run.bbl_path = NULL;
    run.blg_path = NULL;
    memcpy(result->feature, run.feature, sizeof result->feature);
    result->feature[sizeof result->feature - 1] = 0;
    result->warnings = run.warnings;
    result->errors = run.errors;
    biber_run_result_free(&run);
}

void nutex_biber_result_free(NbRunResult *result) {
    free(result->bbl);
    free(result->blg);
    free(result->screen);
    free(result->bbl_path);
    free(result->blg_path);
    memset(result, 0, sizeof *result);
}
