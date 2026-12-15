/* nutex-biber, a C port of Biber 2.21 for NuTeX: Artistic License 2.0 (LICENSE), with the notices in NOTICE.
 * This file: written for nutex-biber. */
/* The file system as a run of the port sees it: every question goes to the caller's NbIo (nutex_biber.h), set for the length
 * of a run (biber_io.c). */
#ifndef NUTEX_BIBER_IO_H
#define NUTEX_BIBER_IO_H

#include "nutex_biber.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* The NbIo of the run (NULL between runs: every question is then answered "no"). */
void nbio_set(const NbIo *io);

bool nbio_exists(const char *path);
bool nbio_nonempty(const char *path);
/* The bytes of the regular file at path, valid until the run ends; false when it cannot be read. */
bool nbio_read(const char *path, const uint8_t **data, size_t *length);
/* kpsewhich NAME: the path, valid until the run ends, or NULL. */
const char *nbio_kpsewhich(const char *name);

#endif
