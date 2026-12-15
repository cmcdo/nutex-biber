/* nutex-biber, a C port of Biber 2.21 for NuTeX: Artistic License 2.0 (LICENSE), with the notices in NOTICE.
 * Ported from Biber 2.21's lib/Biber/Output/base.pm and lib/Biber/Output/bbl.pm. */
/* Biber::Output::base and Biber::Output::bbl (Biber 2.21, lib/Biber/Output/base.pm and bbl.pm): the .bbl writer.
 *
 * The output object is a PV hash blessed "Biber::Output::bbl" with Biber's keys: output_data {HEAD, TAIL, ENTRIES,
 * MISSING_ENTRIES, ALIAS_ENTRIES}, section, output_target_file, output_target. Biber keeps each entry's text as a scalar
 * reference (\$acc); the port keeps the string PV itself in output_data{ENTRIES}{secnum}{index}{key}, and passes that PV as
 * `$entry` to bdl_instantiate_entry (whose `$$entry` is then the PV).
 *
 * Writing the file is the caller's: bob_set_output_target_file only records the name (Biber opens the file there), and
 * bobbl_output returns the whole .bbl as a PV holding its bytes in the output encoding (UTF-8; ISO-8859-1 and ASCII under
 * any of the names Perl's Encode knows them by; any other encoding ends the run with pl_not_implemented). It logs what
 * Biber logs, with the name given to bob_set_output_target_file. */
#ifndef NUTEX_TEX_BIBER_OUTPUT_H
#define NUTEX_TEX_BIBER_OUTPUT_H

#include "biber_pv.h"

/* ---- Biber::Output::base ---- */
/* Biber::Output::base::new($class, $obj): a "Biber::Output::base" object (obj, a hash, is blessed and used when given) */
PV *bob_new(PV *obj);
/* Biber::Output::base::set_output_target_file: records the file name; Biber returns the opened IO::File, the port opens
 * nothing and returns undef */
PV *bob_set_output_target_file(PV *self, PV *file, PV *init);
/* Biber::Output::base::get_output_target_file */
PV *bob_get_output_target_file(PV *self);
/* Biber::Output::base::set_output_target (returns nothing) */
void bob_set_output_target(PV *self, PV *target);
/* Biber::Output::base::set_output_head (returns nothing) */
void bob_set_output_head(PV *self, PV *data);
/* Biber::Output::base::set_output_tail (returns nothing) */
void bob_set_output_tail(PV *self, PV *data);
/* Biber::Output::base::get_output_head */
PV *bob_get_output_head(PV *self);
/* Biber::Output::base::get_output_tail */
PV *bob_get_output_tail(PV *self);
/* Biber::Output::base::add_output_head (returns nothing) */
void bob_add_output_head(PV *self, PV *data);
/* Biber::Output::base::add_output_tail (returns nothing) */
void bob_add_output_tail(PV *self, PV *data);
/* Biber::Output::base::set_output_section (returns nothing) */
void bob_set_output_section(PV *self, PV *secnum, PV *section);
/* Biber::Output::base::get_output_section */
PV *bob_get_output_section(PV *self, PV *secnum);
/* Biber::Output::base::get_output_entries: an array of the entries' strings (Biber's tests use it) */
PV *bob_get_output_entries(PV *self, PV *section, PV *list);
/* Biber::Output::base::get_output_entry: the instantiated entry in NFC, or undef (Biber's tests use it) */
PV *bob_get_output_entry(PV *self, PV *key, PV *list, PV *secnum);
/* Biber::Output::base::create_output_section (returns nothing): the current section's entries, undefined keys and key
 * aliases, through the .bbl writer's methods (the only output class NuTeX has) */
void bob_create_output_section(PV *self);

/* ---- Biber::Output::bbl ---- */
/* Biber::Output::bbl::new($class, $obj): a "Biber::Output::bbl" object with the .bbl's head */
PV *bobbl_new(PV *obj);
/* Biber::Output::bbl::create_output_misc (returns nothing): \preamble and \endinput */
void bobbl_create_output_misc(PV *self);
/* Biber::Output::bbl::_printfield (a plain sub): the .bbl line(s) of a field */
PV *bobbl__printfield(PV *be, PV *field, PV *str);
/* Biber::Output::bbl::set_output_keyalias (returns nothing) */
void bobbl_set_output_keyalias(PV *self, PV *alias, PV *key, PV *section);
/* Biber::Output::bbl::set_output_undefkey (returns nothing) */
void bobbl_set_output_undefkey(PV *self, PV *key, PV *section);
/* Biber::Output::bbl::set_output_entry (returns nothing) */
void bobbl_set_output_entry(PV *self, PV *be, PV *section, PV *dm);
/* Biber::Output::bbl::output: the whole .bbl, as bytes in the output encoding (see above), with Biber's log lines */
PV *bobbl_output(PV *self);

/* ---- the Perl modules the writer calls, exactly as the versions Biber 2.21 bundles ---- */
/* URI->new($s)->as_string of URI 5.27 (without URI_HAS_RESERVED_SQUARE_BRACKETS): the escaped URI, ASCII. A geo: URI ends
 * the run with pl_not_implemented. */
PV *bob_uri_as_string(PV *s);
/* Text::Wrap 2021.0814's wrap($initial_tab, $subsequent_tab, $text) with $Text::Wrap::columns = columns and the module's
 * other defaults (one text argument, as Biber calls it) */
PV *bob_text_wrap(PV *initial_tab, PV *subsequent_tab, PV *text, long columns);

#endif
