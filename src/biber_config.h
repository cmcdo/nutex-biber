/* nutex-biber, a C port of Biber 2.21 for NuTeX: Artistic License 2.0 (LICENSE), with the notices in NOTICE.
 * Ported from Biber 2.21's lib/Biber/Config.pm. */
/* Biber::Config (Biber/Config.pm), ported to C over PVs (biber_config.c).
 *
 * $Biber::Config::CONFIG is the global PV hash bcfg_CONFIG, of the same nested shape: options => {biber => {...},
 * biblatex => {GLOBAL => {...}, ENTRYTYPE => {type => {...}}, ENTRY => {key => {secnum => {...}}}}}, cmdlineoptions,
 * configfileoptions, state => {...}, dm, control_file_location.
 *
 * NuTeX reads no Biber configuration file: where Biber would read one (config_file() finds one, or the caller names one),
 * the run ends with pl_not_implemented. Class methods drop the class argument. Every function takes NULL as undef;
 * functions returning void are those whose Perl return value is never used. */
#ifndef NUTEX_TEX_BIBER_CONFIG_H
#define NUTEX_TEX_BIBER_CONFIG_H

#include "biber_pv.h"

/* $Biber::Config::CONFIG */
extern PV *bcfg_CONFIG;
/* $Biber::Config::VERSION ('2.21') and $BETA_VERSION (0) */
extern PV *bcfg_VERSION;
extern PV *bcfg_BETA_VERSION;

/* Makes bcfg_CONFIG as loading Biber::Config does (the state hashes). Call after bconst_init_globals. */
void bcfg_init_globals(void);

/* Biber::Config::_init: resets the per-run state */
void bcfg__init(void);
/* Biber::Config::_initopts(\%opts), as Biber->new calls it: `opts` is the hash of options bin/biber passes (for a plain
 * `biber FILE`: {collate_options => {}, output_format => 'bbl'}, plus output_directory when given), `argv` the array of
 * @ARGV (the control file argument as given; NULL or empty: none). Logs "This is Biber 2.21" (Config.pm:328) and
 * "Logfile is '...'" (Config.pm:331) unless nolog. Log4perl's set-up is the caller's (biber_log). */
void bcfg__initopts(PV *opts, PV *argv);
/* Biber::Config::_config_file_set: with a file, pl_not_implemented("a Biber configuration file (PATH)"); with undef, what
 * Biber does with no file (it autovivifies %CONFIG_SCOPEOPT_BIBLATEX's NAMELIST and NAME scopes). */
void bcfg__config_file_set(PV *conf);
/* Biber::Config::config_file: the configuration file Biber would read (./biber.conf, ./.biber.conf, $HOME/.biber.conf,
 * $XDG_CONFIG_HOME/biber/biber.conf, $HOME/.config/biber/biber.conf, kpsewhich biber.conf), or undef */
PV *bcfg_config_file(void);

/* Biber::Config::add_uniq_ignore */
void bcfg_add_uniq_ignore(PV *key, PV *field, PV *uniqs);
/* Biber::Config::get_uniq_ignore */
PV *bcfg_get_uniq_ignore(PV *key);
/* Biber::Config::postprocess_biber_opts */
void bcfg_postprocess_biber_opts(void);
/* Biber::Config::set_dm */
void bcfg_set_dm(PV *obj);
/* Biber::Config::get_dm */
PV *bcfg_get_dm(void);
/* Biber::Config::get_dm_helpers */
PV *bcfg_get_dm_helpers(void);
/* Biber::Config::set_ctrlfile_path */
void bcfg_set_ctrlfile_path(PV *path);
/* Biber::Config::get_ctrlfile_path */
PV *bcfg_get_ctrlfile_path(void);

/* Biber::Config::setoption */
void bcfg_setoption(PV *opt, PV *val);
/* Biber::Config::getoption */
PV *bcfg_getoption(PV *opt);
/* Biber::Config::setcmdlineoption */
void bcfg_setcmdlineoption(PV *opt, PV *val);
/* Biber::Config::setconfigfileoption */
void bcfg_setconfigfileoption(PV *opt, PV *val);
/* Biber::Config::iscmdlineoption: K("1") or K("0") */
PV *bcfg_iscmdlineoption(PV *opt);
/* Biber::Config::isconfigfileoption */
PV *bcfg_isconfigfileoption(PV *opt);
/* Biber::Config::isexplicitoption */
PV *bcfg_isexplicitoption(PV *opt);

/* Biber::Config::addtoblxoption */
void bcfg_addtoblxoption(PV *secnum, PV *opt, PV *val);
/* Biber::Config::setblxoption (scope NULL: global) */
void bcfg_setblxoption(PV *secnum, PV *opt, PV *val, PV *scope, PV *scopeval);
/* Biber::Config::getblxoption(secnum, opt, entrytype, citekey) */
PV *bcfg_getblxoption(PV *secnum, PV *opt, PV *entrytype, PV *citekey);
/* Biber::Config::getblxentryoptions: an array of the option names (Perl: hash order; here the order they were set) */
PV *bcfg_getblxentryoptions(PV *secnum, PV *key);

/* Biber::Config::set_graph($type, @rest): `args` is the array of the rest */
void bcfg_set_graph(PV *type, PV *args);
/* Biber::Config::get_graph */
PV *bcfg_get_graph(PV *type);
/* Biber::Config::set_inheritance */
void bcfg_set_inheritance(PV *type, PV *source, PV *target);
/* Biber::Config::get_inheritance: the {s, t} record, or undef */
PV *bcfg_get_inheritance(PV *type, PV *source, PV *target);
/* Biber::Config::is_inheritance_path: K("1") or K("0") (recursive, with a depth limit that is an error) */
PV *bcfg_is_inheritance_path(PV *type, PV *e1, PV *e2);

/* Biber::Config::set_keyorder */
void bcfg_set_keyorder(PV *section, PV *key, PV *keyorder);
/* Biber::Config::set_internal_keyorder */
void bcfg_set_internal_keyorder(PV *section, PV *key, PV *intkeyorder);
/* Biber::Config::get_keyorder */
PV *bcfg_get_keyorder(PV *section, PV *key);
/* Biber::Config::get_internal_keyorder */
PV *bcfg_get_internal_keyorder(PV *section, PV *key);
/* Biber::Config::get_keyorder_max */
PV *bcfg_get_keyorder_max(PV *section);
/* Biber::Config::reset_keyorder */
void bcfg_reset_keyorder(PV *section);

/* Biber::Config::get_crossrefkeys: an array (Perl: hash order; here the order the keys were first counted) */
PV *bcfg_get_crossrefkeys(void);
/* Biber::Config::get_xrefkeys: an array (the same note) */
PV *bcfg_get_xrefkeys(void);
/* Biber::Config::get_crossrefkey */
PV *bcfg_get_crossrefkey(PV *k);
/* Biber::Config::get_xrefkey */
PV *bcfg_get_xrefkey(PV *k);
/* Biber::Config::del_crossrefkey */
void bcfg_del_crossrefkey(PV *k);
/* Biber::Config::del_xrefkey */
void bcfg_del_xrefkey(PV *k);
/* Biber::Config::incr_crossrefkey */
void bcfg_incr_crossrefkey(PV *k);
/* Biber::Config::incr_xrefkey */
void bcfg_incr_xrefkey(PV *k);

#endif
