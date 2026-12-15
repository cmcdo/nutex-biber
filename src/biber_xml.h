/* nutex-biber, a C port of Biber 2.21 for NuTeX: Artistic License 2.0 (LICENSE), with the notices in NOTICE.
 * This file: written for nutex-biber (the tree XML::LibXML::Simple gives Biber 2.21 for its control file). */
/* A small strict XML reader for NuTeX's Biber, giving the tree XML::LibXML::Simple 1.01's XMLin gives Biber for its control file
 * (biber_xml.c). */
#ifndef NUTEX_TEX_BIBER_XML_H
#define NUTEX_TEX_BIBER_XML_H

#include "biber_pv.h"

#include <stdbool.h>
#include <stddef.h>

/* Parses `text` (UTF-8) as one XML document and collapses its root element as XMLin does with ForceContent => 1,
 * NsStrip => 1, KeyAttr => [] and ForceArray => the names for which force_array returns true: an element is a hash of its
 * attributes (by local name; namespace declarations keep their names, such as "xmlns:bcf") and its child elements (by local
 * name), a name seen twice or forced becoming an array; its text, all text nodes joined, is the key "content" when it has no
 * child elements. Returns NULL with a message in `error` when the text is not well-formed XML (or uses a DTD, which a control
 * file never has). */
PV *bxml_simple(const char *text, size_t length, bool (*force_array)(const char *name), char *error, size_t error_size);

/* Whether `text` is well-formed XML (the check Biber makes before it reads the control file). */
bool bxml_well_formed(const char *text, size_t length, char *error, size_t error_size);

#endif
