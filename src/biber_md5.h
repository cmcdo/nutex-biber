/* nutex-biber, a C port of Biber 2.21 for NuTeX: Artistic License 2.0 (LICENSE), with the notices in NOTICE.
 * This file: written for nutex-biber (MD5, RFC 1321). */
/* MD5 (RFC 1321), for Perl's Digest::MD5 md5_hex in the port (biber_md5.c). */
#ifndef NUTEX_BIBER_MD5_H
#define NUTEX_BIBER_MD5_H

#include <stddef.h>
#include <stdint.h>

void bmd5(const uint8_t *data, size_t length, uint8_t digest[16]);

#endif
