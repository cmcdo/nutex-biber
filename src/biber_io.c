/* nutex-biber, a C port of Biber 2.21 for NuTeX: Artistic License 2.0 (LICENSE), with the notices in NOTICE.
 * This file: written for nutex-biber. */
/* The file system of a run, through the caller's NbIo (biber_io.h). */
#include "biber_io.h"

#include <stddef.h>

static const NbIo *current;

void nbio_set(const NbIo *io) {
    current = io;
}

bool nbio_exists(const char *path) {
    if (current == NULL || path == NULL) {
        return false;
    }
    return current->exists(current->context, path);
}

bool nbio_nonempty(const char *path) {
    if (current == NULL || path == NULL) {
        return false;
    }
    return current->nonempty(current->context, path);
}

bool nbio_read(const char *path, const uint8_t **data, size_t *length) {
    *data = NULL;
    *length = 0;
    if (current == NULL || path == NULL) {
        return false;
    }
    if (!current->read(current->context, path, data, length)) {
        *data = NULL;
        *length = 0;
        return false;
    }
    /* (a caller's answer crosses a boundary: a file that holds bytes must come with them) */
    if (*data == NULL && *length != 0) {
        *length = 0;
        return false;
    }
    return true;
}

const char *nbio_kpsewhich(const char *name) {
    if (current == NULL || name == NULL) {
        return NULL;
    }
    return current->kpsewhich(current->context, name);
}
