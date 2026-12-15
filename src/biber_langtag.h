/* nutex-biber, a C port of Biber 2.21 for NuTeX: Artistic License 2.0 (LICENSE), with the notices in NOTICE.
 * Ported from Biber 2.21's lib/Biber/LangTags.pm and lib/Biber/LangTag.pm. */
/* Biber::LangTags and Biber::LangTag (Biber/LangTags.pm, Biber/LangTag.pm), ported to C over PVs (biber_langtag.c).
 *
 * Biber parses BCP47 language tags with a Parse::RecDescent grammar. biber_langtag.c parses with a hand-written recursive
 * descent that follows Parse::RecDescent's rules for that grammar exactly (alternatives in order, greedy repetitions that do
 * not backtrack, \s* skipped before every terminal, ALPHA being /[a-zA-z]/ with its six extra characters), builds the same
 * tree that the grammar's autoaction [@item] builds, and splits it with Biber's own _bcp47extract.
 *
 * Both packages share the prefix: LangTags' subs are blt_langtags_*, LangTag's blt_langtag_*. */
#ifndef NUTEX_TEX_BIBER_LANGTAG_H
#define NUTEX_TEX_BIBER_LANGTAG_H

#include "biber_pv.h"

/* Biber::LangTags->new: a PV hash blessed "Biber::LangTags" */
PV *blt_langtags_new(void);
/* Biber::LangTags::parse: a Biber::LangTag object, or undef when the tag does not parse */
PV *blt_langtags_parse(PV *self, PV *tag);
/* Biber::LangTags::_bcp47extract(tree, part, tag): `tag` is the hash being filled (NULL: a new one); returns it, or undef
 * where Biber's sub returns nothing */
PV *blt__bcp47extract(PV *tree, PV *part, PV *tag);

/* Biber::LangTag->new($parts): blesses `parts` (a hash) "Biber::LangTag". Its accessors (get_language, get_extlang,
 * get_script, get_region, get_variant, get_extension, get_privateuse, get_grandfathered) are pv_get of those keys. */
PV *blt_langtag_new(PV *parts);
/* Biber::LangTag::dump: a new hash of the defined parts */
PV *blt_langtag_dump(PV *self);

#endif
