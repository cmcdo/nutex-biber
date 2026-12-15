/* nutex-biber, a C port of Biber 2.21 for NuTeX: Artistic License 2.0 (LICENSE), with the notices in NOTICE.
 * Ported from Biber 2.21's lib/Biber/Config.pm. */
/* Biber::Config (Biber/Config.pm) over PVs: see biber_config.h. */
#define _XOPEN_SOURCE 700
#include "biber_core.h"

#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

PV *bcfg_CONFIG;
PV *bcfg_VERSION;
PV *bcfg_BETA_VERSION;

/* is_inheritance_path recurses along inheritance records; Biber has no limit (it records no cycles). */
#define BCFG_MAX_INHERITANCE_DEPTH 10000

/* ---- helpers: hashes keyed by PV strings ---- */

static PV *hget(PV *h, PV *k) {
    return pv_getn(h, pv_s(k), pv_len(k));
}

static bool hexists(PV *h, PV *k) {
    return pv_existsn(h, pv_s(k), pv_len(k));
}

static void hset(PV *h, PV *k, PV *v) {
    pv_setn(h, pv_s(k), pv_len(k), v);
}

/* $h->{$k} as a hash, made when it is not one (Perl's autovivification). */
static PV *hviv(PV *h, PV *k) {
    PV *v = hget(h, k);
    if (!pv_is_hash(v)) {
        v = pv_hash();
        hset(h, k, v);
    }
    return v;
}

/* $h->{$k} as an array, made when it is not one. */
static PV *aviv(PV *h, PV *k) {
    PV *v = hget(h, k);
    if (!pv_is_array(v)) {
        v = pv_array();
        hset(h, k, v);
    }
    return v;
}

static PV *state(void) {
    return pv_vivify(bcfg_CONFIG, "state", NULL);
}

static PV *biber_options(void) {
    return pv_vivify(bcfg_CONFIG, "options", "biber", NULL);
}

static PV *biblatex_options(void) {
    return pv_vivify(bcfg_CONFIG, "options", "biblatex", NULL);
}

/* $CONFIG_OPTSCOPE_BIBLATEX{$opt}{$scope} in Config.pm's subs without `no autovivification`: the read makes
 * $CONFIG_OPTSCOPE_BIBLATEX{$opt} an empty hash when absent, which later tests of `$CONFIG_OPTSCOPE_BIBLATEX{$opt}` alone
 * (Internals.pm, Biber.pm) see as true. */
static PV *optscope_vivifying(PV *opt, const char *scope) {
    PV *scopes = hviv(bconst_CONFIG_OPTSCOPE_BIBLATEX, opt);
    return pv_get(scopes, scope);
}

/* The same read under `no autovivification`. */
static PV *optscope(PV *opt, const char *scope) {
    return pv_get(hget(bconst_CONFIG_OPTSCOPE_BIBLATEX, opt), scope);
}

/* ---- package state ---- */

void bcfg_init_globals(void) {
    bcfg_VERSION = pv_str("2.21");
    bcfg_BETA_VERSION = pv_str("0");
    bcfg_CONFIG = pv_hash();
    PV *s = state();
    pv_set(s, "uniqignore", pv_hash());
    pv_set(s, "crossrefkeys", pv_hash());
    pv_set(s, "xrefkeys", pv_hash());
    pv_set(s, "citkey_aliases", pv_hash());
    pv_set(s, "crossref", pv_array());
    pv_set(s, "xdata", pv_array());
    pv_set(s, "graph", pv_hash());
    pv_set(s, "keyorder", pv_hash());
    pv_set(s, "internalkeyorder", pv_hash());
    pv_set(s, "control_file_location", pv_str(""));
    pv_set(s, "datafiles", pv_array());
}

void bcfg__init(void) {
    PV *s = state();
    pv_set(s, "uniqignore", pv_hash());
    pv_set(s, "control_file_location", pv_str(""));
    pv_set(s, "crossrefkeys", pv_hash());
    pv_set(s, "xrefkeys", pv_hash());
    pv_set(s, "datafiles", pv_array());
    pv_set(s, "crossref", pv_array());
    pv_set(s, "xdata", pv_array());
}

/* ---- File::Spec (Unix) and file tests ---- */

/* File::Spec::Unix::canonpath */
static PV *canonpath(PV *path) {
    if (!pv_defined(path)) {
        return pv_undef();
    }
    PV *p = pl_subst(path, "/{2,}", "/", "g", NULL);
    p = pl_subst(p, "(?:/\\.)+(?:/|\\z)", "/", "g", NULL);
    if (!pv_eq(p, "./")) {
        p = pl_subst(p, "^(?:\\./)+", "", "s", NULL);
    }
    p = pl_subst(p, "^/(?:\\.\\./)+", "/", "", NULL);
    p = pl_subst(p, "^/\\.\\.$", "/", "", NULL);
    if (!pv_eq(p, "/")) {
        p = pl_subst(p, "/\\z", "", "", NULL);
    }
    return p;
}

/* File::Spec::Unix::catfile(dirs..., file) for an array of the parts */
static PV *catfile(PV *parts) {
    size_t n = pv_count(parts);
    if (n == 0) {
        return pv_undef();
    }
    PV *file = canonpath(pv_at(parts, n - 1));
    if (n == 1) {
        return file;
    }
    /* catdir: canonpath(join('/', @dirs, '')) */
    BStr joined = {0};
    for (size_t i = 0; i + 1 < n; ++i) {
        bstr_add(&joined, pv_s(pv_at(parts, i)), pv_len(pv_at(parts, i)));
        bstr_addc(&joined, '/');
    }
    PV *dir = canonpath(pv_strn(bstr_cstr(&joined), joined.length));
    bstr_free(&joined);
    if (pv_len(dir) == 0 || pv_s(dir)[pv_len(dir) - 1] != '/') {
        dir = pl_concat(dir, K("/"));
    }
    return pl_concat(dir, file);
}

static PV *catfile2(PV *a, PV *b) {
    PV *parts = pv_array();
    pv_push(parts, a);
    pv_push(parts, b);
    return catfile(parts);
}

/* The file part of File::Spec::Unix::splitpath: what follows the last '/', except that a path ending in "/." or "/.."
 * keeps it in the directory part (`m|^ ( (?: .* / (?: \.\.?\z )? )? ) ([^/]*) |xs`). */
static PV *splitpath_file(PV *path) {
    PV *m = pl_match_captures(path, "^ ( (?: .* / (?: \\.\\.?\\z )? )? ) ([^/]*) ", "xs");
    if (m == NULL) {
        return pv_str("");
    }
    PV *file = pv_at(m, 2);
    if (!pv_defined(file)) {
        return pv_str("");
    }
    return file;
}

/* Perl's -f: an existing plain file (following links). The configuration files Biber looks for are only tested here; finding
 * one ends the run (pl_not_implemented), so no build depends on their contents. */
static bool file_test_f(PV *path) {
    if (!pv_defined(path)) {
        return false;
    }
    struct stat st;
    if (stat(pv_s(path), &st) != 0) {
        /* Absent or unreadable: -f is false, as in Perl. */
        return false;
    }
    return S_ISREG(st.st_mode);
}

/* Cwd::abs_path, or the path itself when it cannot be resolved (only used to name the file in the error). */
static PV *abs_path(PV *path) {
    char *resolved = realpath(pv_s(path), NULL);
    if (resolved == NULL) {
        return path;
    }
    PV *v = pv_str(resolved);
    free(resolved);
    return v;
}

static PV *env(const char *name) {
    const char *v = getenv(name);
    if (v == NULL) {
        return pv_undef();
    }
    return pv_str(v);
}

PV *bcfg_config_file(void) {
    PV *name = bconst_BIBER_CONF_NAME;
    PV *dotname = pl_concat(K("."), name);
    if (file_test_f(name)) {
        return abs_path(name);
    }
    if (file_test_f(dotname)) {
        return abs_path(dotname);
    }
    PV *home = env("HOME");
    PV *candidate = catfile2(home, dotname);
    if (file_test_f(candidate)) {
        return candidate;
    }
    PV *xdg = env("XDG_CONFIG_HOME");
    if (pv_defined(xdg)) {
        PV *parts = pv_array();
        pv_push(parts, xdg);
        pv_push(parts, K("biber"));
        pv_push(parts, name);
        candidate = catfile(parts);
        if (file_test_f(candidate)) {
            return candidate;
        }
    }
    PV *parts = pv_array();
    pv_push(parts, home);
    pv_push(parts, K(".config"));
    pv_push(parts, K("biber"));
    pv_push(parts, name);
    candidate = catfile(parts);
    if (file_test_f(candidate)) {
        return candidate;
    }
    /* The Mac OS ($HOME/Library/biber) and Windows (%APPDATA%) places are not looked at on this system ($^O is linux). */
    /* `kpsewhich biber.conf`, chomped, a trailing ^M removed, undef when empty */
    PV *found = bmain_kpsewhich(name);
    if (!pv_defined(found)) {
        return pv_undef();
    }
    found = pl_subst(found, "\\n\\z", "", "", NULL);
    found = pl_subst(found, "\\cM\\z", "", "xms", NULL);
    if (!pv_true(found)) {
        return pv_undef();
    }
    return found;
}

void bcfg__config_file_set(PV *conf) {
    if (pv_defined(conf)) {
        /* NuTeX reads no Biber configuration file (Biber would read and apply it here). */
        pl_not_implemented(pv_sprintf("a Biber configuration file (%s)", pv_s(conf)));
    }
    /* With no file, $userconf is undef and every loop below in Biber is empty, but
     * `keys $CONFIG_SCOPEOPT_BIBLATEX{NAMELIST}->%*` and `{NAME}` autovivify those two scopes as empty hashes. (The
     * accessors made by mk_accessors there are plain hash reads in the port.) */
    pv_vivify(bconst_CONFIG_SCOPEOPT_BIBLATEX, "NAMELIST", NULL);
    pv_vivify(bconst_CONFIG_SCOPEOPT_BIBLATEX, "NAME", NULL);
}

void bcfg__initopts(PV *opts, PV *argv) {
    if (!pv_is_hash(opts)) {
        opts = pv_hash();
    }

    /* unless (defined($opts->{noconf})): a config file named on the command line overrides the others */
    if (!pv_defined(pv_get(opts, "noconf"))) {
        PV *configfile = pv_get(opts, "configfile");
        if (!(pv_defined(configfile) && file_test_f(configfile))) {
            pv_set(opts, "configfile", bcfg_config_file());
        }
    }

    /* Hard-coded biber option defaults (Perl: `each` in hash order; the keys are distinct, so the order is immaterial). */
    PV *defaults = bconst_CONFIG_DEFAULT_BIBER;
    for (size_t i = 0; i < pv_keys_count(defaults); ++i) {
        PV *k = pv_str(pv_key_at(defaults, i));
        PV *v = pv_value_at(defaults, i);
        if (pv_exists(v, "content")) {
            bcfg_setoption(k, pv_get(v, "content"));
        } else {
            PV *lk = pl_lc(k);
            if (pv_eq(lk, "dot_include") || pv_eq(lk, "collate_options") || pv_eq(lk, "nosort") ||
                pv_eq(lk, "nolabel") || pv_eq(lk, "nolabelwidthcount") || pv_eq(lk, "noinit")) {
                bcfg_setoption(k, pv_get(v, "option"));
            }
        }
    }

    if (pv_true(pv_get(opts, "tool"))) {
        pl_not_implemented("tool mode (--tool)");
    }

    /* Normal user config file */
    bcfg__config_file_set(pv_get(opts, "configfile"));

    /* Hard-coded biblatex option defaults (Perl: hash order; distinct keys) */
    for (size_t i = 0; i < pv_keys_count(bconst_CONFIG_DEFAULT_BIBLATEX); ++i) {
        PV *k = pv_str(pv_key_at(bconst_CONFIG_DEFAULT_BIBLATEX, i));
        bcfg_setblxoption(K("0"), k, pv_value_at(bconst_CONFIG_DEFAULT_BIBLATEX, i), NULL, NULL);
    }

    /* Command-line overrides everything else (Perl: hash order) */
    for (size_t i = 0; i < pv_keys_count(opts); ++i) {
        PV *copt = pv_str(pv_key_at(opts, i));
        PV *value = pv_value_at(opts, i);
        if (pv_eq(pl_lc(copt), "collate_options")) {
            PV *collopts = bcfg_getoption(K("collate_options"));
            if (!pv_is_hash(collopts)) {
                collopts = pv_hash();
            }
            for (size_t j = 0; j < pv_keys_count(value); ++j) {
                pv_set(collopts, pv_key_at(value, j), pv_value_at(value, j));
            }
            bcfg_setconfigfileoption(K("collate_options"), collopts);
        } else {
            bcfg_setcmdlineoption(copt, value);
        }
    }

    /* @ARGV is already characters here. Record the control file name. */
    PV *argv0 = pv_at(argv, 0);
    if (pv_defined(argv0)) {
        PV *bcf = argv0;
        if (!pl_match(bcf, "\\.bcf$", "")) {
            bcf = pl_concat(bcf, K(".bcf"));
        }
        bcfg_setoption(K("bcf"), bcf);
    }

    /* Log file name */
    PV *biberlog = pv_undef();
    PV *log = bcfg_getoption(K("logfile"));
    if (pv_true(log)) {
        log = pl_subst(log, "\\.blg\\z", "", "xms", NULL);
        biberlog = pl_concat(log, K(".blg"));
    } else if (pv_count(argv) == 0) {
        bcfg_setoption(K("nolog"), K("1"));
    } else {
        PV *bcf = pl_subst(pv_at(argv, 0), "\\.bcf\\z", "", "xms", NULL);
        biberlog = pl_concat(bcf, K(".blg"));
    }

    /* prepend output directory for log, if specified */
    PV *outdir = bcfg_getoption(K("output_directory"));
    if (pv_true(outdir)) {
        PV *file = splitpath_file(biberlog);
        biberlog = catfile2(outdir, file);
    }

    /* Parse output-field-replace */
    PV *ofrs = bcfg_getoption(K("output_field_replace"));
    if (pv_true(ofrs)) {
        PV *items = pl_split("\\s*,\\s*", "", ofrs, 0);
        for (size_t i = 0; i < pv_count(items); ++i) {
            PV *m = pl_match_captures(pv_at(items, i), "^([^:]+):([^:]+)$", "");
            PV *f = pv_undef();
            PV *fr = pv_undef();
            if (m != NULL) {
                f = pv_at(m, 1);
                fr = pv_at(m, 2);
            }
            hset(bconst_CONFIG_OUTPUT_FIELDREPLACE, f, fr);
        }
    }

    /* cache meta markers since they are referenced in the oft-called _get_handler */
    pv_set(bconst_CONFIG_META_MARKERS, "annotation", pl_quotemeta(bcfg_getoption(K("annotation_marker"))));
    pv_set(bconst_CONFIG_META_MARKERS, "namedannotation",
           pl_quotemeta(bcfg_getoption(K("named_annotation_marker"))));

    /* Log::Log4perl's set-up (levels from trace/debug/quiet, the .blg appender) is the caller's. */
    PV *vn = bcfg_VERSION;
    if (pv_true(bcfg_BETA_VERSION)) {
        vn = pl_concat(vn, K(" (beta)"));
    }
    const char *tool = "";
    if (pv_true(bcfg_getoption(K("tool")))) {
        tool = " running in TOOL mode";
    }
    if (!pv_true(bcfg_getoption(K("nolog")))) {
        pl_info("Config.pm:328", "This is Biber %s%s", pv_s(vn), tool);
    }
    if (pv_true(pv_get(opts, "configfile"))) {
        pl_info("Config.pm:330", "Config file is '%s'", pv_s(pl_nfc(pv_get(opts, "configfile"))));
    }
    if (!pv_true(bcfg_getoption(K("nolog")))) {
        pl_info("Config.pm:331", "Logfile is '%s'", pv_s(biberlog));
    }
    /* The DEBUG screen message and the Windows code-page log are left out (debug output; not this system). */
}

/* ---- uniqueness ignore ---- */

void bcfg_add_uniq_ignore(PV *key, PV *field, PV *uniqs) {
    if (!pv_true(uniqs)) {
        return;
    }
    PV *parts = pl_split("\\s*,\\s*", "", uniqs, 0);
    PV *byfield = hviv(pv_vivify(state(), "uniqignore", NULL), key);
    for (size_t i = 0; i < pv_count(parts); ++i) {
        pv_push(aviv(byfield, pv_at(parts, i)), field);
    }
}

PV *bcfg_get_uniq_ignore(PV *key) {
    return hget(pv_get(state(), "uniqignore"), key);
}

void bcfg_postprocess_biber_opts(void) {
    /* Turn sortcase and sortupper into booleans if they are not already */
    static const char *const opts[] = {"sortcase", "sortupper"};
    PV *biber = biber_options();
    for (size_t i = 0; i < 2; ++i) {
        const char *opt = opts[i];
        if (!pv_exists(biber, opt)) {
            continue;
        }
        if (pv_eq(pv_get(biber, opt), "true")) {
            pv_set(biber, opt, K("1"));
        } else if (pv_eq(pv_get(biber, opt), "false")) {
            pv_set(biber, opt, K("0"));
        }
        if (!(pv_eq(pv_get(biber, opt), "1") || pv_eq(pv_get(biber, opt), "0"))) {
            biber_error(pv_fmt("Invalid value for option '%s'", opt), false);
        }
    }
}

/* ---- data model and control file ---- */

void bcfg_set_dm(PV *obj) {
    pv_set(bcfg_CONFIG, "dm", obj);
}

PV *bcfg_get_dm(void) {
    return pv_get(bcfg_CONFIG, "dm");
}

PV *bcfg_get_dm_helpers(void) {
    return pv_get(pv_get(bcfg_CONFIG, "dm"), "helpers");
}

void bcfg_set_ctrlfile_path(PV *path) {
    pv_set(bcfg_CONFIG, "control_file_location", path);
}

PV *bcfg_get_ctrlfile_path(void) {
    return pv_get(bcfg_CONFIG, "control_file_location");
}

/* ---- Biber options ---- */

void bcfg_setoption(PV *opt, PV *val) {
    hset(biber_options(), opt, val);
}

PV *bcfg_getoption(PV *opt) {
    return hget(biber_options(), opt);
}

void bcfg_setcmdlineoption(PV *opt, PV *val) {
    /* Command line options are also options ... */
    hset(pv_vivify(bcfg_CONFIG, "cmdlineoptions", NULL), opt, val);
    hset(biber_options(), opt, val);
}

void bcfg_setconfigfileoption(PV *opt, PV *val) {
    /* Config file options are also options ... */
    hset(pv_vivify(bcfg_CONFIG, "configfileoptions", NULL), opt, val);
    hset(biber_options(), opt, val);
    /* Config file options can also be global biblatex options */
    if (pv_true(hget(bconst_CONFIG_OPTSCOPE_BIBLATEX, opt))) {
        hset(pv_vivify(biblatex_options(), "GLOBAL", NULL), opt, val);
    }
}

PV *bcfg_iscmdlineoption(PV *opt) {
    if (pv_defined(hget(pv_vivify(bcfg_CONFIG, "cmdlineoptions", NULL), opt))) {
        return K("1");
    }
    return K("0");
}

PV *bcfg_isconfigfileoption(PV *opt) {
    if (pv_defined(hget(pv_vivify(bcfg_CONFIG, "configfileoptions", NULL), opt))) {
        return K("1");
    }
    return K("0");
}

PV *bcfg_isexplicitoption(PV *opt) {
    if (pv_true(bcfg_iscmdlineoption(opt)) || pv_true(bcfg_isconfigfileoption(opt))) {
        return K("1");
    }
    return K("0");
}

/* ---- biblatex options ---- */

void bcfg_addtoblxoption(PV *secnum, PV *opt, PV *val) {
    (void)secnum;
    if (pv_true(optscope_vivifying(opt, "GLOBAL"))) {
        pv_push(aviv(pv_vivify(biblatex_options(), "GLOBAL", NULL), opt), val);
    }
}

void bcfg_setblxoption(PV *secnum, PV *opt, PV *val, PV *scope, PV *scopeval) {
    /* Map booleans to 1 and 0 for consistent testing */
    val = butil_map_boolean(opt, val, K("tonum"));
    if (!pv_defined(scope)) { /* global is the default */
        if (pv_true(optscope_vivifying(opt, "GLOBAL"))) {
            hset(pv_vivify(biblatex_options(), "GLOBAL", NULL), opt, val);
        }
    } else if (pv_eq(scope, "ENTRY")) {
        if (pv_true(optscope_vivifying(opt, "ENTRY"))) {
            PV *byentry = hviv(pv_vivify(biblatex_options(), "ENTRY", NULL), scopeval);
            hset(hviv(byentry, secnum), opt, val);
        }
    } else {
        if (pv_true(optscope_vivifying(opt, pv_s(scope)))) {
            PV *byscope = hviv(biblatex_options(), scope);
            hset(hviv(byscope, scopeval), opt, val);
        }
    }
}

PV *bcfg_getblxoption(PV *secnum, PV *opt, PV *entrytype, PV *citekey) {
    /* Set impossible defaults: U+10FFFD */
    PV *impossible = K("\xF4\x8F\xBF\xBD");
    if (!pv_defined(secnum)) {
        secnum = impossible;
    }
    if (!pv_defined(opt)) {
        opt = impossible;
    }
    if (!pv_defined(entrytype)) {
        entrytype = impossible;
    }
    if (!pv_defined(citekey)) {
        citekey = impossible;
    }
    PV *blx = pv_get(bcfg_CONFIG, "options");
    blx = pv_get(blx, "biblatex");
    if (pv_true(optscope(opt, "ENTRY"))) {
        PV *v = hget(hget(hget(pv_get(blx, "ENTRY"), citekey), secnum), opt);
        if (pv_defined(v)) {
            return v;
        }
    }
    if (pv_true(optscope(opt, "ENTRYTYPE"))) {
        PV *v = hget(hget(pv_get(blx, "ENTRYTYPE"), pl_lc(entrytype)), opt);
        if (pv_defined(v)) {
            return v;
        }
    }
    if (pv_true(optscope(opt, "GLOBAL"))) {
        return hget(pv_get(blx, "GLOBAL"), opt);
    }
    return pv_undef();
}

PV *bcfg_getblxentryoptions(PV *secnum, PV *key) {
    PV *blx = pv_get(pv_get(bcfg_CONFIG, "options"), "biblatex");
    return pv_keys(hget(hget(pv_get(blx, "ENTRY"), key), secnum));
}

/* ---- inheritance state ---- */

void bcfg_set_graph(PV *type, PV *args) {
    PV *graph = pv_vivify(state(), "graph", NULL);
    if (pv_eq(type, "set")) {
        PV *source_key = pv_at(args, 0);
        PV *target_key = pv_at(args, 1);
        PV *t = hviv(graph, type);
        hset(hviv(pv_vivify(t, "settomem", NULL), source_key), target_key, K("1"));
        hset(pv_vivify(t, "memtoset", NULL), target_key, source_key);
    } else if (pv_eq(type, "xref")) {
        PV *source_key = pv_at(args, 0);
        PV *target_key = pv_at(args, 1);
        hset(hviv(graph, type), source_key, target_key);
    } else if (pv_eq(type, "related")) {
        PV *clone_key = pv_at(args, 0);
        PV *related_key = pv_at(args, 1);
        PV *target_key = pv_at(args, 2);
        PV *t = hviv(graph, type);
        hset(hviv(pv_vivify(t, "reltoclone", NULL), related_key), clone_key, K("1"));
        hset(hviv(pv_vivify(t, "clonetotarget", NULL), clone_key), target_key, K("1"));
    } else {
        PV *source_key = pv_at(args, 0);
        PV *target_key = pv_at(args, 1);
        PV *source_field = pv_at(args, 2);
        PV *target_field = pv_at(args, 3);
        /* source can go to more than one target (and does in default rules) so need array here */
        PV *bysource = hviv(hviv(graph, type), source_key);
        pv_push(aviv(hviv(bysource, source_field), target_key), target_field);
    }
}

PV *bcfg_get_graph(PV *type) {
    return hget(pv_get(state(), "graph"), type);
}

void bcfg_set_inheritance(PV *type, PV *source, PV *target) {
    PV *record = pv_hash();
    pv_set(record, "s", source);
    pv_set(record, "t", target);
    pv_push(aviv(state(), type), record);
}

PV *bcfg_get_inheritance(PV *type, PV *source, PV *target) {
    PV *records = hget(state(), type);
    for (size_t i = 0; i < pv_count(records); ++i) {
        PV *r = pv_at(records, i);
        if (pl_eq(pv_get(r, "s"), source) && pl_eq(pv_get(r, "t"), target)) {
            return r;
        }
    }
    return pv_undef();
}

static bool inheritance_path(PV *type, PV *e1, PV *e2, int depth) {
    if (depth > BCFG_MAX_INHERITANCE_DEPTH) {
        pl_die("Config.pm", "Inheritance chain of '%s' deeper than %d entries", pv_s(e1), BCFG_MAX_INHERITANCE_DEPTH);
    }
    PV *records = hget(state(), type);
    for (size_t i = 0; i < pv_count(records); ++i) {
        PV *r = pv_at(records, i);
        if (!pl_eq(pv_get(r, "s"), e1)) {
            continue;
        }
        if (pl_eq(pv_get(r, "t"), e2)) {
            return true;
        }
        if (inheritance_path(type, pv_get(r, "t"), e2, depth + 1)) {
            return true;
        }
    }
    return false;
}

PV *bcfg_is_inheritance_path(PV *type, PV *e1, PV *e2) {
    if (inheritance_path(type, e1, e2, 0)) {
        return K("1");
    }
    return K("0");
}

/* ---- key order ---- */

void bcfg_set_keyorder(PV *section, PV *key, PV *keyorder) {
    hset(hviv(pv_vivify(state(), "keyorder", NULL), section), key, keyorder);
}

void bcfg_set_internal_keyorder(PV *section, PV *key, PV *intkeyorder) {
    hset(hviv(pv_vivify(state(), "internalkeyorder", NULL), section), key, intkeyorder);
}

PV *bcfg_get_keyorder(PV *section, PV *key) {
    return hget(hget(pv_get(state(), "keyorder"), section), key);
}

PV *bcfg_get_internal_keyorder(PV *section, PV *key) {
    return hget(hget(pv_get(state(), "internalkeyorder"), section), key);
}

PV *bcfg_get_keyorder_max(PV *section) {
    /* `(max values $CONFIG->{state}{keyorder}{$section}->%*) || 0`: List::Util's max is the first of the greatest by <=>;
     * `values` of the absent section autovivifies it. */
    PV *orders = hviv(pv_vivify(state(), "keyorder", NULL), section);
    PV *max = pv_undef();
    for (size_t i = 0; i < pv_keys_count(orders); ++i) {
        PV *v = pv_value_at(orders, i);
        if (i == 0 || pv_num(v) > pv_num(max)) {
            max = v;
        }
    }
    if (!pv_true(max)) {
        return K("0");
    }
    return max;
}

void bcfg_reset_keyorder(PV *section) {
    PV *orders = pv_get(state(), "keyorder");
    if (pv_is_hash(orders)) {
        pv_delete(orders, pv_s(section));
    }
}

/* ---- crossref and xref keys ---- */

PV *bcfg_get_crossrefkeys(void) {
    return pv_keys(pv_get(state(), "crossrefkeys"));
}

PV *bcfg_get_xrefkeys(void) {
    return pv_keys(pv_get(state(), "xrefkeys"));
}

PV *bcfg_get_crossrefkey(PV *k) {
    return hget(pv_get(state(), "crossrefkeys"), k);
}

PV *bcfg_get_xrefkey(PV *k) {
    return hget(pv_get(state(), "xrefkeys"), k);
}

void bcfg_del_crossrefkey(PV *k) {
    PV *keys = pv_get(state(), "crossrefkeys");
    if (hexists(keys, k)) {
        pv_delete(keys, pv_s(k));
    }
}

void bcfg_del_xrefkey(PV *k) {
    PV *keys = pv_get(state(), "xrefkeys");
    if (hexists(keys, k)) {
        pv_delete(keys, pv_s(k));
    }
}

void bcfg_incr_crossrefkey(PV *k) {
    PV *keys = pv_vivify(state(), "crossrefkeys", NULL);
    hset(keys, k, pv_int(pv_iv(hget(keys, k)) + 1));
}

void bcfg_incr_xrefkey(PV *k) {
    PV *keys = pv_vivify(state(), "xrefkeys", NULL);
    hset(keys, k, pv_int(pv_iv(hget(keys, k)) + 1));
}
