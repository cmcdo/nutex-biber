/* nutex-biber, a C port of Biber 2.21 for NuTeX: Artistic License 2.0 (LICENSE), with the notices in NOTICE.
 * Ported from Biber 2.21's lib/Biber.pm and bin/biber. */
/* Biber (Biber.pm lines 1-1177 and prepare) and the driver of a run (bin/biber), for NuTeX's Biber: the Biber object, the
 * control file, the sections and data lists, the run from the control file to the .bbl; and the subs of Biber::Utils that
 * touch the file system, all through biber_io.c so that a build knows what a run read. */
#include "biber_main.h"
#include "biber_core.h"
#include "biber_io.h"
#include "biber_log.h"
#include "biber_xml.h"
#include "biber_uni.h"

#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

PV *bb_MASTER = NULL;

/* ---- the Biber object ---- */

PV *bb_new(PV *opts, PV *argv) {
    PV *self = pv_bless(pv_hash(), "Biber");
    bcfg__initopts(opts, argv);
    /* (no temporary directory: NuTeX's Biber writes no intermediate files) */
    pl_latex_init_sets(bcfg_getoption(K("decodecharsset")), bcfg_getoption(K("output_safecharsset")));
    bb_MASTER = self;
    pv_set(self, "langtags", blt_langtags_new());
    return self;
}

void bb_display_end(PV *self) {
    PV *warnings = pv_get(self, "warnings");
    if (pv_true(warnings)) {
        for (size_t i = 0; i < pv_count(warnings); ++i) {
            PV *w = pl_nfc(pv_at(warnings, i));
            pl_warn("Biber.pm:132", "%s", pv_s(w));
        }
        pl_info("Biber.pm:134", "WARNINGS: %zu", pv_count(warnings));
    }
    if (pv_true(pv_get(self, "errors"))) {
        pl_info("Biber.pm:137", "ERRORS: %s", pv_s(pv_get(self, "errors")));
    }
}

PV *bb_sections(PV *self) {
    return pv_get(self, "sections");
}

void bb_add_sections(PV *self, PV *sections) {
    pv_set(self, "sections", sections);
}

PV *bb_datalists(PV *self) {
    return pv_get(self, "datalists");
}

PV *bb_langtags(PV *self) {
    return pv_get(self, "langtags");
}

void bb_set_output_obj(PV *self, PV *obj) {
    pv_set(self, "output_obj", obj);
}

PV *bb_get_preamble(PV *self) {
    return pv_get(self, "preamble");
}

PV *bb_get_output_obj(PV *self) {
    return pv_get(self, "output_obj");
}

void bb_set_current_section(PV *self, PV *secnum) {
    pv_set(self, "current_section", secnum);
}

PV *bb_get_current_section(PV *self) {
    return pv_get(self, "current_section");
}

/* ---- Biber::Utils' warnings and errors ---- */

void biber_warn(PV *warning, PV *entry) {
    if (pv_true(entry)) {
        bent_add_warning(entry, warning);
    }
    PV *list = pv_get(bb_MASTER, "warnings");
    if (!pv_is_array(list)) {
        list = pv_array();
        pv_set(bb_MASTER, "warnings", list);
    }
    pv_push(list, warning);
}

void biber_error(PV *error, bool nodie) {
    pl_error_log("Utils.pm:479", "%s", pv_s(error));
    pv_set(bb_MASTER, "errors", pv_int(pv_iv(pv_get(bb_MASTER, "errors")) + 1));
    if (!nodie && !pv_true(bcfg_getoption(K("nodieonerror")))) {
        bb_display_end(bb_MASTER);
        blog_abort();
    }
}

/* ---- the file subs of Biber::Utils ---- */

static bool is_valid_utf8(const char *s, size_t n) {
    const uint8_t *u = (const uint8_t *)s;
    size_t i = 0;
    while (i < n) {
        uint8_t c = u[i];
        size_t extra = 0;
        uint32_t cp = 0;
        if (c < 0x80) {
            i += 1;
            continue;
        }
        if (c >= 0xC2 && c <= 0xDF) {
            extra = 1;
            cp = c & 0x1F;
        } else if (c >= 0xE0 && c <= 0xEF) {
            extra = 2;
            cp = c & 0x0F;
        } else if (c >= 0xF0 && c <= 0xF4) {
            extra = 3;
            cp = c & 0x07;
        } else {
            return false;
        }
        if (i + extra >= n + 0 && i + extra > n - 1) {
            if (i + extra >= n) {
                return false;
            }
        }
        for (size_t k = 1; k <= extra; ++k) {
            if ((u[i + k] & 0xC0) != 0x80) {
                return false;
            }
            cp = (cp << 6) | (u[i + k] & 0x3F);
        }
        if ((extra == 2 && cp < 0x800) || (extra == 3 && (cp < 0x10000 || cp > 0x10FFFF)) || (cp >= 0xD800 && cp <= 0xDFFF)) {
            return false;
        }
        i += extra + 1;
    }
    return true;
}

static PV *latin1_to_utf8(const uint8_t *data, size_t length) {
    BStr b = {0};
    for (size_t i = 0; i < length; ++i) {
        bstr_add_cp(&b, data[i]);
    }
    PV *v = pv_strn(bstr_cstr(&b), b.length);
    bstr_free(&b);
    return v;
}

/* Biber::Utils::slurp_switchr: the file decoded from `encoding` (UTF-8 by default), as a reference to the text; File::Slurper
 * croaks on bytes that are not in the encoding, which here is an undef result (callers turn it into Biber's error). */
PV *butil_slurp_switchr(PV *filename, PV *encoding) {
    const uint8_t *data = NULL;
    size_t length = 0;
    if (!nbio_read(pv_s(filename), &data, &length)) {
        return pv_undef();
    }
    const char *enc = "UTF-8";
    if (pv_defined(encoding)) {
        enc = pv_s(encoding);
    }
    if (pl_match(pv_str(enc), "\\Autf-?8\\z", "i") || strcmp(enc, "ascii") == 0) {
        if (!is_valid_utf8((const char *)data, length)) {
            return pv_undef();
        }
        return pv_strn((const char *)data, length);
    }
    if (pl_match(pv_str(enc), "\\A(?:latin-?1|iso-?8859-?1)\\z", "i")) {
        return latin1_to_utf8(data, length);
    }
    pl_not_implemented(pv_s(pv_fmt("reading a data file in the encoding '%s' (UTF-8 and latin1 are)", enc)));
}

void butil_slurp_switchw(PV *filename, PV *string) {
    (void)filename;
    (void)string;
    pl_not_implemented("writing a file from within Biber");
}

PV *butil_file_exist_check(PV *filename) {
    if (nbio_exists(pv_s(filename))) {
        return filename;
    }
    PV *nfc = pl_nfc(filename);
    if (nbio_exists(pv_s(nfc))) {
        return nfc;
    }
    PV *nfd = pl_nfd(filename);
    if (nbio_exists(pv_s(nfd))) {
        return nfd;
    }
    return pv_undef();
}

PV *butil_check_empty(PV *filename) {
    if (nbio_nonempty(pv_s(filename))) {
        return K("1");
    }
    return K("0");
}

PV *butil_check_exists(PV *filename) {
    if (nbio_exists(pv_s(filename))) {
        return K("1");
    }
    return K("0");
}

PV *bmain_kpsewhich(PV *name) {
    const char *path = nbio_kpsewhich(pv_s(name));
    if (path == NULL) {
        return pv_undef();
    }
    return pv_str(path);
}

static bool is_remote(PV *source) {
    return pl_match(source, "\\A(?:http|ftp)(s?):\\/\\/", "xms");
}

PV *butil_glob_data_file(PV *source, PV *globflag) {
    PV *sources = pv_array();
    if (is_remote(source) || !pv_true(butil__bool_norm(globflag))) {
        pv_push(sources, source);
        return sources;
    }
    pl_not_implemented("globbing data source names (glob_datasources)");
}

PV *butil_locate_data_file(PV *source) {
    PV *sourcepath = source;
    PV *foundfile = pv_undef();
    if (is_remote(source)) {
        pl_not_implemented("a remote data source (a URL in \\addbibresource)");
    }
    PV *indir = bcfg_getoption(K("input_directory"));
    PV *outdir = bcfg_getoption(K("output_directory"));
    if (pv_true(indir)) {
        foundfile = pv_fmt("%s/%s", pv_s(indir), pv_s(sourcepath));
    } else if (pv_true(outdir)) {
        foundfile = pv_fmt("%s/%s", pv_s(outdir), pv_s(sourcepath));
    }
    if (pv_s(sourcepath)[0] == '/') {
        PV *f = butil_file_exist_check(sourcepath);
        if (pv_true(f)) {
            return f;
        }
    }
    if (pv_defined(foundfile)) {
        PV *f = butil_file_exist_check(foundfile);
        if (pv_true(f)) {
            return f;
        }
    }
    PV *f = butil_file_exist_check(sourcepath);
    if (pv_true(f)) {
        return f;
    }
    PV *cfp = bcfg_get_ctrlfile_path();
    if (pv_true(cfp)) {
        const char *p = pv_s(cfp);
        const char *slash = strrchr(p, '/');
        if (slash != NULL) {
            PV *path = pv_fmt("%.*s/%s", (int)(slash - p), p, pv_s(sourcepath));
            PV *g = butil_file_exist_check(path);
            if (pv_true(g)) {
                return g;
            }
        } else {
            PV *g = butil_file_exist_check(sourcepath);
            if (pv_true(g)) {
                return g;
            }
        }
    }
    PV *found = bmain_kpsewhich(sourcepath);
    if (pv_true(found)) {
        return butil_file_exist_check(found);
    }
    biber_error(pv_fmt("Cannot find '%s'!", pv_s(source)), false);
    return pv_undef();
}

/* ---- the control file ---- */

static bool name_in(const char *name, const char *const *list) {
    for (size_t i = 0; list[i] != NULL; ++i) {
        if (strcmp(name, list[i]) == 0) {
            return true;
        }
    }
    return false;
}

/* parse_ctrlfile's ForceArray list. */
static bool force_array(const char *name) {
    static const char *const names[] = {
        "option", "options", "value", "sortitem", "bibdata", "datasource", "constant", "section", "sortexclusion",
        "sortinclusion", "exclusion", "inclusion", "sort", "mode", "maps", "map", "map_step", "per_type", "per_nottype",
        "keypart", "part", "sortingnamekeytemplate", "sortingtemplate", "per_datasource", "nosort", "nonamestring", "member",
        "noinit", "nolabel", "nolabelwidthcount", "presort", "type_pair", "inherit", "namepart", "fieldor", "fieldxor",
        "field", "scope", "transliteration", "translit", "alias", "alsoset", "constraints", "constraint", "entryfields",
        "entrytype", "datetype", "datalist", "labelpart", "labelelement", "labelalphatemplate", "labelalphanametemplate",
        "uniquenametemplate", "namehashtemplate", "condition", "filter", "filteror", "optionscope", NULL};
    if (name_in(name, names)) {
        return true;
    }
    /* \A(?:no)*citekey(?:count)?\z */
    const char *p = name;
    while (strncmp(p, "no", 2) == 0) {
        p += 2;
    }
    return strcmp(p, "citekey") == 0 || strcmp(p, "citekeycount") == 0;
}

static int cmp_order(const PV *a, const PV *b, void *context) {
    (void)context;
    return pv_cmp_num(pv_get(a, "order"), pv_get(b, "order"), NULL);
}

static PV *sorted_by_order(PV *array) {
    PV *copy = pv_array_copy(array);
    pv_sort(copy, cmp_order, NULL);
    return copy;
}

/* The control file's text as Biber reads it: NFD on every line but those naming a data source. */
static PV *control_text(PV *buf) {
    PV *lines = pl_split("\\R", "", buf, -1);
    PV *out = pv_array();
    for (size_t i = 0; i < pv_count(lines); ++i) {
        PV *line = pv_at(lines, i);
        if (pl_match(line, "<bcf:datasource.+>([^<]+)", "")) {
            pv_push(out, line);
        } else {
            pv_push(out, pl_nfd(line));
        }
    }
    return pl_join("\n", out);
}

static void parse_options(PV *bcfxml) {
    PV *all = pv_get(bcfxml, "options");
    for (size_t i = 0; i < pv_count(all); ++i) {
        PV *bcfopts = pv_at(all, i);
        PV *component = pv_get(bcfopts, "component");
        PV *type = pv_get(bcfopts, "type");
        PV *opts = pv_get(bcfopts, "option");
        if (pv_eq(component, "biber") && pv_eq(type, "global")) {
            for (size_t k = 0; k < pv_count(opts); ++k) {
                PV *bcfopt = pv_at(opts, k);
                PV *key = pv_get(pv_get(bcfopt, "key"), "content");
                if (pv_true(bcfg_isexplicitoption(key))) {
                    continue;
                }
                PV *otype = pv_get(bcfopt, "type");
                if (pv_eq(otype, "singlevalued")) {
                    bcfg_setoption(key, pv_get(pv_at(pv_get(bcfopt, "value"), 0), "content"));
                } else if (pv_eq(otype, "multivalued")) {
                    PV *values = sorted_by_order(pv_get(bcfopt, "value"));
                    PV *list = pv_array();
                    for (size_t v = 0; v < pv_count(values); ++v) {
                        pv_push(list, pv_get(pv_at(values, v), "content"));
                    }
                    bcfg_setoption(key, list);
                }
            }
        }
        if (pv_eq(component, "biblatex")) {
            bool global = pv_eq(type, "global");
            for (size_t k = 0; k < pv_count(opts); ++k) {
                PV *bcfopt = pv_at(opts, k);
                PV *key = pv_get(pv_get(bcfopt, "key"), "content");
                PV *otype = pv_get(bcfopt, "type");
                PV *val = NULL;
                if (pv_eq(otype, "singlevalued")) {
                    val = pv_get(pv_at(pv_get(bcfopt, "value"), 0), "content");
                } else if (pv_eq(otype, "multivalued")) {
                    PV *values = sorted_by_order(pv_get(bcfopt, "value"));
                    val = pv_array();
                    for (size_t v = 0; v < pv_count(values); ++v) {
                        PV *h = pv_at(values, v);
                        pv_delete(h, "order");
                        pv_push(val, h);
                    }
                } else {
                    continue;
                }
                if (global) {
                    bcfg_setblxoption(NULL, key, val, NULL, NULL);
                } else {
                    bcfg_setblxoption(NULL, key, val, K("ENTRYTYPE"), type);
                }
            }
        }
    }
}

/* The lists of no* patterns, shaped as the config file's. */
static void parse_patterns(PV *bcfxml, const char *outer, const char *inner, const char *option, bool named) {
    PV *list = pv_undef();
    PV *items = pv_get(pv_get(bcfxml, outer), inner);
    for (size_t i = 0; i < pv_count(items); ++i) {
        PV *it = pv_at(items, i);
        PV *h = pv_hash();
        if (named) {
            pv_set(h, "name", pv_at(pv_get(it, "field"), 0));
        }
        pv_set(h, "value", pv_at(pv_get(it, "value"), 0));
        if (!pv_is_array(list)) {
            list = pv_array();
        }
        pv_push(list, h);
    }
    if (pv_true(list)) {
        bcfg_setoption(pv_str(option), list);
    }
}

void bb_parse_ctrlfile(PV *self, PV *ctrl_file) {
    PV *ctrl_file_path = butil_locate_data_file(ctrl_file);
    bcfg_set_ctrlfile_path(ctrl_file_path);
    if (!pv_true(ctrl_file_path) || !pv_true(butil_check_exists(ctrl_file_path))) {
        biber_error(pv_fmt("Cannot find control file '%s'! - Did latex run successfully on your .tex file before you ran biber?",
                           pv_s(ctrl_file)), false);
    }
    PV *checkbuf = butil_slurp_switchr(ctrl_file_path, NULL);
    if (!pv_defined(checkbuf)) {
        checkbuf = butil_slurp_switchr(ctrl_file_path, K("latin1"));
        if (!pv_defined(checkbuf)) {
            biber_error(pv_fmt("%s is not UTF-8 or even latin1, please delete it and run latex again or check that biblatex is "
                               "writing a valid .bcf file.", pv_s(ctrl_file_path)), false);
        }
        /* Biber writes the file back as UTF-8; NuTeX leaves the control file alone and reads it as latin1 again below. */
    }
    char why[512];
    PV *nfd_check = pl_nfd(checkbuf);
    if (!bxml_well_formed(pv_s(nfd_check), pv_len(nfd_check), why, sizeof why)) {
        /* Biber also deletes the output file (the .bbl): the caller does (BiberRunResult.remove_bbl) */
        PV *output = bob_get_output_target_file(bb_get_output_obj(self));
        pv_set(self, "remove_output", K("1"));
        biber_error(pv_fmt("%s is malformed, last biblatex run probably failed. Deleted %s", pv_s(ctrl_file_path), pv_s(output)),
                    false);
    }
    if (pv_true(bcfg_getoption(K("validate_control")))) {
        pl_not_implemented("validating the control file (--validate-control)");
    }
    if (pv_true(bcfg_getoption(K("convert_control")))) {
        pl_not_implemented("converting the control file to HTML (--convert-control)");
    }
    pl_info("Biber.pm:421", "Reading '%s'", pv_s(ctrl_file_path));
    PV *buf = control_text(checkbuf);
    PV *bcfxml = bxml_simple(pv_s(buf), pv_len(buf), force_array, why, sizeof why);
    if (bcfxml == NULL) {
        biber_error(pv_fmt("%s is malformed: %s", pv_s(ctrl_file_path), why), false);
    }
    PV *controlversion = pv_get(bcfxml, "version");
    PV *bltxversion = pv_get(bcfxml, "bltxversion");
    bcfg_setblxoption(NULL, K("controlversion"), controlversion, NULL, NULL);
    if (!pl_eq(controlversion, bconst_BCF_VERSION)) {
        biber_error(pv_fmt("Error: Found biblatex control file version %s, expected version %s.\nThis means that your biber (%s) "
                           "and biblatex (%s) versions are incompatible.\nSee compat matrix in biblatex or biber PDF documentation.",
                           pv_s(controlversion), pv_s(bconst_BCF_VERSION), "2.21", pv_s(bltxversion)), false);
    }

    /* Option scope */
    PV *scopes = pv_get(bcfxml, "optionscope");
    for (size_t i = 0; i < pv_count(scopes); ++i) {
        PV *bcfscopeopts = pv_at(scopes, i);
        PV *scope = pv_get(bcfscopeopts, "type");
        PV *opts = pv_get(bcfscopeopts, "option");
        for (size_t k = 0; k < pv_count(opts); ++k) {
            PV *bcfscopeopt = pv_at(opts, k);
            PV *opt = pv_get(bcfscopeopt, "content");
            PV *entry = pv_vivify(bconst_CONFIG_BIBLATEX_OPTIONS, pv_s(scope), pv_s(opt), NULL);
            PV *out = pv_get(bcfscopeopt, "backendout");
            if (!pv_true(out)) {
                out = K("0");
            }
            pv_set(entry, "OUTPUT", out);
            PV *bin = butil_process_backendin(pv_get(bcfscopeopt, "backendin"));
            if (pv_true(bin)) {
                pv_set(entry, "INPUT", bin);
            }
            pv_set(pv_vivify(bconst_CONFIG_OPTSCOPE_BIBLATEX, pv_s(opt), NULL), pv_s(scope), K("1"));
            pv_set(pv_vivify(bconst_CONFIG_SCOPEOPT_BIBLATEX, pv_s(scope), NULL), pv_s(opt), K("1"));
            PV *known = pv_get(bconst_CONFIG_OPTTYPE_BIBLATEX, pv_s(opt));
            PV *datatype = pl_lc(pv_get(bcfscopeopt, "datatype"));
            if (pv_defined(known) && !pl_eq(pl_lc(known), datatype)) {
                biber_warn(pv_fmt("Warning: Datatype for biblatex option '%s' has conflicting values, probably at different "
                                  "scopes. This is not supported.", pv_s(opt)), NULL);
            } else {
                pv_set(bconst_CONFIG_OPTTYPE_BIBLATEX, pv_s(opt), datatype);
            }
        }
    }

    /* OPTIONS */
    parse_options(bcfxml);

    /* DATAFIELD SETS */
    PV *sets = pv_get(bcfxml, "datafieldset");
    if (pv_is_hash(sets)) {
        PV *one = pv_array();
        pv_push(one, sets);
        sets = one;
    }
    for (size_t i = 0; i < pv_count(sets); ++i) {
        PV *s = pv_at(sets, i);
        PV *name = pl_lc(pv_get(s, "name"));
        PV *members = pv_get(s, "member");
        for (size_t k = 0; k < pv_count(members); ++k) {
            PV *m = pv_at(members, k);
            PV *list = pv_get(bconst_DATAFIELD_SETS, pv_s(name));
            if (!pv_is_array(list)) {
                list = pv_array();
                pv_set(bconst_DATAFIELD_SETS, pv_s(name), list);
            }
            PV *field = pv_at(pv_get(m, "field"), 0);
            if (pv_true(field)) {
                pv_push(list, field);
            } else {
                PV *h = pv_hash();
                pv_set(h, "fieldtype", pv_get(m, "fieldtype"));
                pv_set(h, "datatype", pv_get(m, "datatype"));
                pv_push(list, h);
            }
        }
    }

    /* DATASOURCE MAPPING (no Biber configuration file: the document's maps are the option) */
    if (pv_exists(bcfxml, "sourcemap")) {
        bcfg_setoption(K("sourcemap"), pv_get(pv_get(bcfxml, "sourcemap"), "maps"));
    }

    /* LABELALPHA NAME TEMPLATE */
    PV *lants = pv_undef();
    PV *lantlist = pv_get(bcfxml, "labelalphanametemplate");
    for (size_t i = 0; i < pv_count(lantlist); ++i) {
        PV *t = pv_at(lantlist, i);
        PV *lant = pv_array();
        PV *nps = sorted_by_order(pv_get(t, "namepart"));
        for (size_t k = 0; k < pv_count(nps); ++k) {
            PV *np = pv_at(nps, k);
            PV *h = pv_hash();
            pv_set(h, "namepart", pv_get(np, "content"));
            pv_set(h, "use", pv_get(np, "use"));
            pv_set(h, "pre", pv_get(np, "pre"));
            pv_set(h, "substring_compound", pv_get(np, "substring_compound"));
            pv_set(h, "substring_side", pv_get(np, "substring_side"));
            pv_set(h, "substring_width", pv_get(np, "substring_width"));
            pv_push(lant, h);
        }
        if (!pv_is_hash(lants)) {
            lants = pv_hash();
        }
        pv_set(lants, pv_s(pv_get(t, "name")), lant);
    }
    bcfg_setblxoption(NULL, K("labelalphanametemplate"), lants, NULL, NULL);

    /* LABELALPHA TEMPLATE */
    PV *latlist = pv_get(bcfxml, "labelalphatemplate");
    for (size_t i = 0; i < pv_count(latlist); ++i) {
        PV *t = pv_at(latlist, i);
        PV *latype = pv_get(t, "type");
        if (pv_eq(latype, "global")) {
            bcfg_setblxoption(NULL, K("labelalphatemplate"), t, NULL, NULL);
        } else {
            bcfg_setblxoption(NULL, K("labelalphatemplate"), t, K("ENTRYTYPE"), latype);
        }
    }

    /* EXTRADATE specification */
    PV *ed = pv_undef();
    PV *edscopes = pv_get(pv_get(bcfxml, "extradatespec"), "scope");
    for (size_t i = 0; i < pv_count(edscopes); ++i) {
        PV *fields = pv_array();
        PV *fl = sorted_by_order(pv_get(pv_at(edscopes, i), "field"));
        for (size_t k = 0; k < pv_count(fl); ++k) {
            pv_push(fields, pv_get(pv_at(fl, k), "content"));
        }
        if (!pv_is_array(ed)) {
            ed = pv_array();
        }
        pv_push(ed, fields);
    }
    bcfg_setblxoption(NULL, K("extradatespec"), ed, NULL, NULL);

    /* INHERITANCE */
    bcfg_setblxoption(NULL, K("inheritance"), pv_get(bcfxml, "inheritance"), NULL, NULL);

    parse_patterns(bcfxml, "noinits", "noinit", "noinit", false);
    parse_patterns(bcfxml, "nolabels", "nolabel", "nolabel", false);
    parse_patterns(bcfxml, "nolabelwidthcounts", "nolabelwidthcount", "nolabelwidthcount", false);
    parse_patterns(bcfxml, "nosorts", "nosort", "nosort", true);
    parse_patterns(bcfxml, "nonamestrings", "nonamestring", "nonamestring", true);

    /* UNIQUENAME TEMPLATE */
    PV *unts = pv_undef();
    bool checkbase = false;
    PV *untlist = pv_get(bcfxml, "uniquenametemplate");
    for (size_t i = 0; i < pv_count(untlist); ++i) {
        PV *unt = pv_at(untlist, i);
        PV *untval = pv_array();
        PV *nps = sorted_by_order(pv_get(unt, "namepart"));
        for (size_t k = 0; k < pv_count(nps); ++k) {
            PV *np = pv_at(nps, k);
            if (pv_true(pv_get(np, "base"))) {
                checkbase = true;
            }
            PV *h = pv_hash();
            pv_set(h, "namepart", pv_get(np, "content"));
            pv_set(h, "use", pv_get(np, "use"));
            pv_set(h, "disambiguation", pv_get(np, "disambiguation"));
            pv_set(h, "base", pv_get(np, "base"));
            pv_push(untval, h);
        }
        if (!pv_is_hash(unts)) {
            unts = pv_hash();
        }
        pv_set(unts, pv_s(pv_get(unt, "name")), untval);
    }
    if (!checkbase) {
        biber_error(K("The uniquenametemplate must contain at least one 'base' part otherwise name disambiguation is impossible"),
                    false);
    }
    bcfg_setblxoption(NULL, K("uniquenametemplate"), unts, NULL, NULL);

    /* NAME HASH TEMPLATE */
    PV *nhts = pv_undef();
    PV *nhtlist = pv_get(bcfxml, "namehashtemplate");
    for (size_t i = 0; i < pv_count(nhtlist); ++i) {
        PV *nht = pv_at(nhtlist, i);
        PV *nhtval = pv_array();
        PV *nps = sorted_by_order(pv_get(nht, "namepart"));
        for (size_t k = 0; k < pv_count(nps); ++k) {
            PV *np = pv_at(nps, k);
            PV *h = pv_hash();
            pv_set(h, "namepart", pv_get(np, "content"));
            pv_set(h, "hashscope", pv_get(np, "hashscope"));
            pv_push(nhtval, h);
        }
        if (!pv_is_hash(nhts)) {
            nhts = pv_hash();
        }
        pv_set(nhts, pv_s(pv_get(nht, "name")), nhtval);
    }
    bcfg_setblxoption(NULL, K("namehashtemplate"), nhts, NULL, NULL);

    /* SORTING NAME KEY */
    PV *snss = pv_undef();
    PV *snslist = pv_get(bcfxml, "sortingnamekeytemplate");
    for (size_t i = 0; i < pv_count(snslist); ++i) {
        PV *sns = pv_at(snslist, i);
        PV *snkps = pv_undef();
        PV *kps = sorted_by_order(pv_get(sns, "keypart"));
        for (size_t k = 0; k < pv_count(kps); ++k) {
            PV *snps = pv_undef();
            PV *parts = sorted_by_order(pv_get(pv_at(kps, k), "part"));
            for (size_t p = 0; p < pv_count(parts); ++p) {
                PV *snp = pv_at(parts, p);
                PV *np = pv_undef();
                if (pv_eq(pv_get(snp, "type"), "namepart")) {
                    np = pv_hash();
                    pv_set(np, "type", K("namepart"));
                    pv_set(np, "value", pv_get(snp, "content"));
                    if (pv_exists(snp, "use")) {
                        pv_set(np, "use", pv_get(snp, "use"));
                    }
                    if (pv_exists(snp, "inits")) {
                        pv_set(np, "inits", pv_get(snp, "inits"));
                    }
                } else if (pv_eq(pv_get(snp, "type"), "literal")) {
                    np = pv_hash();
                    pv_set(np, "type", K("literal"));
                    pv_set(np, "value", pv_get(snp, "content"));
                }
                if (!pv_is_array(snps)) {
                    snps = pv_array();
                }
                pv_push(snps, np);
            }
            if (!pv_is_array(snkps)) {
                snkps = pv_array();
            }
            pv_push(snkps, snps);
        }
        if (!pv_is_hash(snss)) {
            snss = pv_hash();
        }
        PV *h = pv_vivify(snss, pv_s(pv_get(sns, "name")), NULL);
        pv_set(h, "visibility", pv_get(sns, "visibility"));
        pv_set(h, "template", snkps);
    }
    bcfg_setblxoption(NULL, K("sortingnamekeytemplate"), snss, NULL, NULL);

    /* transliterations */
    PV *trs = pv_get(bcfxml, "transliteration");
    for (size_t i = 0; i < pv_count(trs); ++i) {
        PV *tr = pv_at(trs, i);
        PV *et = pv_at(pv_get(tr, "entrytype"), 0);
        if (pv_eq(et, "*")) {
            bcfg_setblxoption(NULL, K("translit"), pv_get(tr, "translit"), NULL, NULL);
        } else {
            bcfg_setblxoption(NULL, K("translit"), pv_get(tr, "translit"), K("ENTRYTYPE"), et);
        }
    }

    /* sorting excludes and includes */
    PV *sexs = pv_get(bcfxml, "sortexclusion");
    for (size_t i = 0; i < pv_count(sexs); ++i) {
        PV *sex = pv_at(sexs, i);
        PV *excludes = pv_undef();
        PV *exs = pv_get(sex, "exclusion");
        for (size_t k = 0; k < pv_count(exs); ++k) {
            if (!pv_is_hash(excludes)) {
                excludes = pv_hash();
            }
            pv_set(excludes, pv_s(pv_get(pv_at(exs, k), "content")), K("1"));
        }
        bcfg_setblxoption(NULL, K("sortexclusion"), excludes, K("ENTRYTYPE"), pv_get(sex, "type"));
    }
    PV *sins = pv_get(bcfxml, "sortinclusion");
    for (size_t i = 0; i < pv_count(sins); ++i) {
        PV *sin = pv_at(sins, i);
        PV *includes = pv_undef();
        PV *ins = pv_get(sin, "inclusion");
        for (size_t k = 0; k < pv_count(ins); ++k) {
            if (!pv_is_hash(includes)) {
                includes = pv_hash();
            }
            pv_set(includes, pv_s(pv_get(pv_at(ins, k), "content")), K("1"));
        }
        bcfg_setblxoption(NULL, K("sortinclusion"), includes, K("ENTRYTYPE"), pv_get(sin, "type"));
    }

    /* presort defaults */
    PV *presorts = pv_get(bcfxml, "presort");
    for (size_t i = 0; i < pv_count(presorts); ++i) {
        PV *presort = pv_at(presorts, i);
        if (!pv_exists(presort, "type")) {
            bcfg_setblxoption(NULL, K("presort"), pv_get(presort, "content"), NULL, NULL);
        } else {
            bcfg_setblxoption(NULL, K("presort"), pv_get(presort, "content"), K("ENTRYTYPE"), pv_get(presort, "type"));
        }
    }

    PV *sortingtemplates = pv_undef();
    PV *sts = pv_get(bcfxml, "sortingtemplate");
    for (size_t i = 0; i < pv_count(sts); ++i) {
        PV *ss = pv_at(sts, i);
        if (!pv_is_hash(sortingtemplates)) {
            sortingtemplates = pv_hash();
        }
        pv_set(sortingtemplates, pv_s(pv_get(ss, "name")), bb__parse_sort(ss));
    }
    bcfg_setblxoption(NULL, K("sortingtemplate"), sortingtemplates, NULL, NULL);

    /* DATAMODEL */
    bcfg_setblxoption(NULL, K("datamodel"), pv_array(), NULL, NULL);
    bcfg_addtoblxoption(NULL, K("datamodel"), pv_get(bcfxml, "datamodel"));

    /* SECTIONS: data sources */
    PV *bibdatasources = pv_hash();
    PV *bibdata = pv_get(bcfxml, "bibdata");
    for (size_t i = 0; i < pv_count(bibdata); ++i) {
        PV *data = pv_at(bibdata, i);
        PV *secnum = pv_at(pv_get(data, "section"), 0);
        PV *dss = pv_get(data, "datasource");
        for (size_t k = 0; k < pv_count(dss); ++k) {
            PV *datasource = pv_at(dss, k);
            PV *list = pv_get(bibdatasources, pv_s(secnum));
            bool seen = false;
            for (size_t j = 0; j < pv_count(list); ++j) {
                PV *d = pv_at(list, j);
                if (pl_eq(pv_get(d, "type"), pv_get(datasource, "type")) &&
                    pl_eq(pv_get(d, "datatype"), pv_get(datasource, "datatype")) &&
                    pl_eq(pv_get(d, "name"), pv_get(datasource, "content"))) {
                    seen = true;
                }
            }
            if (seen) {
                continue;
            }
            if (!pv_is_array(list)) {
                list = pv_array();
                pv_set(bibdatasources, pv_s(secnum), list);
            }
            PV *h = pv_hash();
            pv_set(h, "type", pv_get(datasource, "type"));
            pv_set(h, "name", pv_get(datasource, "content"));
            pv_set(h, "datatype", pv_get(datasource, "datatype"));
            PV *encoding = pv_get(datasource, "encoding");
            if (!pv_defined(encoding)) {
                encoding = bcfg_getoption(K("input_encoding"));
            }
            pv_set(h, "encoding", encoding);
            PV *glob = pv_get(datasource, "glob");
            if (!pv_defined(glob)) {
                glob = bcfg_getoption(K("glob_datasources"));
            }
            pv_set(h, "glob", glob);
            pv_push(list, h);
        }
    }
    if (pv_keys_count(bibdatasources) == 0) {
        biber_warn(K("No data sources defined!"), NULL);
        pv_set(self, "no_datasources", K("1"));
        return;
    }

    bool key_flag = false;
    PV *bib_sections = bsecs_new();
    PV *sections = pv_get(bcfxml, "section");
    for (size_t i = 0; i < pv_count(sections); ++i) {
        PV *section = pv_at(sections, i);
        PV *secnum = pv_get(section, "number");
        PV *bib_section = bsecs_get_section(bib_sections, secnum);
        if (!pv_true(bib_section)) {
            PV *args = pv_hash();
            pv_set(args, "number", secnum);
            bib_section = bsec_new(args);
        }
        if (!pv_true(bsec_get_datasources(bib_section))) {
            bsec_set_datasources(bib_section, pv_get(bibdatasources, pv_s(secnum)));
        }
        PV *prekeys = pv_array();
        /* Biber looks through @prekeys for each citekey (`first`, `grep`); the prekeys of each key (its NFD form) are kept here so
         * that the search is not quadratic in the number of citekeys. Same result: each search looks at the prekeys of that key
         * alone, in their order. */
        PV *prekeys_of = pv_hash();
        PV *keys = pv_array();
        PV *citekeys = pv_get(section, "citekey");
        for (size_t k = 0; k < pv_count(citekeys); ++k) {
            PV *keyc = pv_at(citekeys, k);
            PV *key = pl_nfd(pv_get(keyc, "content"));
            PV *same = pv_getn(prekeys_of, pv_s(key), pv_len(key));
            if (!pv_defined(same)) {
                same = pv_array();
                pv_setn(prekeys_of, pv_s(key), pv_len(key), same);
            }
            if (pv_true(pv_get(keyc, "nocite"))) {
                if (pv_count(same) == 0) {
                    pv_push(prekeys, keyc);
                    pv_push(same, keyc);
                }
            } else {
                bool nocited = false;
                for (size_t j = 0; j < pv_count(same); ++j) {
                    if (pv_true(pv_get(pv_at(same, j), "nocite"))) {
                        nocited = true;
                        break;
                    }
                }
                if (nocited) {
                    for (size_t j = 0; j < pv_count(same); ++j) {
                        pv_delete(pv_at(same, j), "nocite");
                    }
                } else {
                    pv_push(prekeys, keyc);
                    pv_push(same, keyc);
                }
            }
        }
        for (size_t k = 0; k < pv_count(prekeys); ++k) {
            PV *keyc = pv_at(prekeys, k);
            PV *key = pl_nfd(pv_get(keyc, "content"));
            if (pv_eq(key, "*")) {
                bsec_set_allkeys(bib_section, K("1"));
                bcfg_set_keyorder(secnum, key, pv_get(keyc, "order"));
                if (pv_true(pv_get(keyc, "nocite"))) {
                    bsec_set_allkeys_nocite(bib_section, K("1"));
                }
                key_flag = true;
                bsec_incr_seenkey(bib_section, key);
            } else if (!pv_true(bsec_get_seenkey(bib_section, key))) {
                if (pv_exists(keyc, "type") && pv_eq(pv_get(keyc, "type"), "set")) {
                    bsec_set_dynamic_set(bib_section, key, pl_split("\\s*,\\s*", "", pv_get(keyc, "members"), 0));
                    pv_push(keys, key);
                    key_flag = true;
                } else {
                    if (pv_true(pv_get(keyc, "nocite"))) {
                        bsec_add_nocite(bib_section, key);
                    } else {
                        bsec_add_cite(bib_section, key);
                    }
                    bcfg_set_keyorder(secnum, key, pv_get(keyc, "order"));
                    if (pv_true(pv_get(keyc, "intorder"))) {
                        bcfg_set_internal_keyorder(secnum, key, pv_get(keyc, "intorder"));
                    }
                    pv_push(keys, key);
                    key_flag = true;
                    bsec_incr_seenkey(bib_section, key);
                }
            }
        }
        PV *counts = pv_get(section, "citekeycount");
        for (size_t k = 0; k < pv_count(counts); ++k) {
            PV *keycount = pv_at(counts, k);
            bsec_set_citecount(bib_section, pl_nfd(pv_get(keycount, "content")), pv_get(keycount, "count"));
        }
        if (pv_true(bsec_is_allkeys(bib_section))) {
            bsec_del_citekeys(bib_section);
            pl_info("Biber.pm:999", "Using all citekeys in bib section %s", pv_s(secnum));
        } else {
            pl_info("Biber.pm:1002", "Found %zu citekeys in bib section %s", pv_count(keys), pv_s(secnum));
        }
        if (!pv_true(bsec_is_allkeys(bib_section))) {
            bsec_add_citekeys(bib_section, keys);
        }
        bsecs_add_section(bib_sections, bib_section);
    }
    pv_set(self, "sections", bib_sections);

    /* Read datalists */
    PV *datalists = bdls_new();
    PV *lists = pv_get(bcfxml, "datalist");
    for (size_t i = 0; i < pv_count(lists); ++i) {
        PV *list = pv_at(lists, i);
        PV *ltype = pv_get(list, "type");
        PV *lstn = pv_get(list, "sortingtemplatename");
        PV *lsnksn = pv_get(list, "sortingnamekeytemplatename");
        PV *luntn = pv_get(list, "uniquenametemplatename");
        PV *llantn = pv_get(list, "labelalphanametemplatename");
        PV *lnhtn = pv_get(list, "namehashtemplatename");
        PV *lpn = pv_get(list, "labelprefix");
        PV *lname = pv_get(list, "name");
        PV *lsection = pv_at(pv_get(list, "section"), 0);
        /* Biber passes named arguments to the positional get_list($name, $section, $type), so it asks for the list named
         * "section" in section $lsection of type "name": there is none, and the test is always false. */
        if (pv_true(bdls_get_list(datalists, K("section"), lsection, K("name")))) {
            continue;
        }
        PV *args = pv_hash();
        pv_set(args, "section", lsection);
        pv_set(args, "sortingtemplatename", lstn);
        pv_set(args, "sortingnamekeytemplatename", lsnksn);
        pv_set(args, "uniquenametemplatename", luntn);
        pv_set(args, "labelalphanametemplatename", llantn);
        pv_set(args, "namehashtemplatename", lnhtn);
        pv_set(args, "labelprefix", lpn);
        pv_set(args, "name", lname);
        PV *datalist = bdl_new(args);
        if (pv_true(ltype)) {
            bdl_set_type(datalist, ltype);
        } else {
            bdl_set_type(datalist, K("entry"));
        }
        if (pv_true(lname)) {
            bdl_set_name(datalist, lname);
        } else {
            bdl_set_name(datalist, pv_fmt("%s/%s/%s/%s/%s/%s", pv_s(lstn), pv_s(lsnksn), pv_s(lpn), pv_s(luntn), pv_s(llantn),
                                          pv_s(lnhtn)));
        }
        PV *filters = pv_get(list, "filter");
        for (size_t k = 0; k < pv_count(filters); ++k) {
            PV *filter = pv_at(filters, k);
            PV *h = pv_hash();
            pv_set(h, "type", pv_get(filter, "type"));
            pv_set(h, "value", pv_get(filter, "content"));
            bdl_add_filter(datalist, h);
        }
        PV *orfilters = pv_get(list, "filteror");
        for (size_t k = 0; k < pv_count(orfilters); ++k) {
            PV *orfilts = pv_array();
            PV *fl = pv_get(pv_at(orfilters, k), "filter");
            for (size_t j = 0; j < pv_count(fl); ++j) {
                PV *filter = pv_at(fl, j);
                PV *h = pv_hash();
                pv_set(h, "type", pv_get(filter, "type"));
                pv_set(h, "value", pv_get(filter, "content"));
                pv_push(orfilts, h);
            }
            bdl_add_filter(datalist, orfilts);
        }
        PV *st = pv_get(bcfg_getblxoption(NULL, K("sortingtemplate"), NULL, NULL), pv_s(bdl_get_sortingtemplatename(datalist)));
        bdl_set_sortinit_collator(datalist, pl_ucollate_locale_level1(pv_get(st, "locale")));
        bdls_add_list(datalists, datalist);
    }

    /* each section needs an entry datalist for global sorting */
    for (size_t i = 0; i < pv_count(sections); ++i) {
        PV *secnum = pv_get(pv_at(sections, i), "number");
        PV *globalss = bcfg_getblxoption(NULL, K("sortingtemplatename"), NULL, NULL);
        PV *name = pv_fmt("%s/global//global/global/global", pv_s(globalss));
        PV *attrs = pv_hash();
        pv_set(attrs, "section", secnum);
        pv_set(attrs, "type", K("entry"));
        pv_set(attrs, "sortingtemplatename", globalss);
        pv_set(attrs, "sortingnamekeytemplatename", K("global"));
        pv_set(attrs, "uniquenametemplatename", K("global"));
        pv_set(attrs, "labelalphanametemplatename", K("global"));
        pv_set(attrs, "namehashtemplatename", K("global"));
        pv_set(attrs, "labelprefix", K(""));
        pv_set(attrs, "name", name);
        if (!pv_true(bdls_get_lists_by_attrs(datalists, attrs))) {
            PV *datalist = bdl_new(pv_hash_copy(attrs));
            bdls_add_list(datalists, datalist);
            PV *st = pv_get(bcfg_getblxoption(NULL, K("sortingtemplate"), NULL, NULL),
                            pv_s(bdl_get_sortingtemplatename(datalist)));
            bdl_set_sortinit_collator(datalist, pl_ucollate_locale_level1(pv_get(st, "locale")));
        }
    }
    pv_set(self, "datalists", datalists);

    if (!key_flag) {
        biber_warn(pv_fmt("The file '%s' does not contain any citations!", pv_s(ctrl_file_path)), NULL);
    }
    butil_normalise_utf8();
    if (pv_eq(bcfg_getoption(K("output_format")), "bibtex")) {
        pl_not_implemented("Biber's BibTeX output (output_format=bibtex)");
    }
}

void bb_prepare(PV *self) {
    PV *out = bb_get_output_obj(self);
    bb_process_setup(self);
    PV *sections = bsecs_get_sections(bb_sections(self));
    for (size_t i = 0; i < pv_count(sections); ++i) {
        PV *section = pv_at(sections, i);
        if (!pv_true(bsec_get_citekeys(section)) && !pv_true(bsec_is_allkeys(section))) {
            continue;
        }
        PV *secnum = bsec_number(section);
        pl_info("Biber.pm:4487", "Processing section %s", pv_s(secnum));
        bsec_reset_caches(section);
        bcfg__init();
        bb_set_current_section(self, secnum);
        bb_preprocess_options(self);
        blog_phase("fetch");
        bb_fetch_data(self);
        blog_phase("entries");
        bb_process_citekey_aliases(self);
        bb_instantiate_dynamic(self);
        bb_resolve_alias_refs(self);
        bb_resolve_xdata(self);
        bb_cite_setmembers(self);
        bb_preprocess_sets(self);
        bb_calculate_interentry(self);
        bb_process_interentry(self);
        bb_validate_datamodel(self);
        bb_postprocess_sets(self);
        bb_process_entries_static(self);
        bb_process_lists(self);
        blog_phase("output_section");
        bob_create_output_section(out);
        blog_phase("setup");
    }
    bobbl_create_output_misc(out);
}

/* ---- the run ---- */

static void init_all_globals(void) {
    bglue_init_globals();
    bconst_init_globals();
    bcfg_init_globals();
    butil_init_globals();
    bann_init_globals();
    bdm_init_globals();
    bent_init_globals();
    bnames_init_globals();
    bsec_init_globals();
    bdl_init_globals();
    bin_init_globals();
    bb_lists_init_globals();
}

static char *with_suffix(const char *bcf, const char *output_dir, const char *suffix) {
    size_t n = strlen(bcf);
    BStr b = {0};
    if (n >= 4 && strcmp(bcf + n - 4, ".bcf") == 0) {
        n -= 4;
    }
    const char *base = bcf;
    size_t base_length = n;
    if (output_dir != NULL) {
        const char *slash = NULL;
        for (size_t i = 0; i < n; ++i) {
            if (bcf[i] == '/') {
                slash = bcf + i;
            }
        }
        if (slash != NULL) {
            base = slash + 1;
            base_length = n - (size_t)(base - bcf);
        }
        bstr_adds(&b, output_dir);
        bstr_addc(&b, '/');
    }
    bstr_add(&b, base, base_length);
    bstr_adds(&b, suffix);
    return bstr_take(&b);
}

void biber_run(const char *bcf_name, const char *output_dir, BiberRunResult *result) {
    memset(result, 0, sizeof *result);
    size_t n = strlen(bcf_name);
    BStr bcf = {0};
    bstr_adds(&bcf, bcf_name);
    if (n < 4 || strcmp(bcf_name + n - 4, ".bcf") != 0) {
        bstr_adds(&bcf, ".bcf");
    }
    result->bbl_path = with_suffix(bstr_cstr(&bcf), output_dir, ".bbl");
    result->blg_path = with_suffix(bstr_cstr(&bcf), output_dir, ".blg");
    jmp_buf exit_point;
    pv_arena_begin();
    blog_begin(&exit_point);
    int end = setjmp(exit_point);
    if (end == 0) {
        init_all_globals();
        /* bin/biber's options for `biber [--output-directory DIR] FILE.bcf` */
        PV *opts = pv_hash();
        pv_set(opts, "collate_options", pv_hash());
        pv_set(opts, "output_format", K("bbl"));
        if (output_dir != NULL) {
            pv_set(opts, "output_directory", pv_str(output_dir));
        }
        PV *argv = pv_array();
        pv_push(argv, pv_str(bstr_cstr(&bcf)));
        PV *biber = bb_new(opts, argv);
        PV *output = bobbl_new(NULL);
        bb_set_output_obj(biber, output);
        PV *outfile = pv_str(result->bbl_path);
        bob_set_output_target_file(output, outfile, NULL);
        blog_phase("control");
        bb_parse_ctrlfile(biber, pv_str(bstr_cstr(&bcf)));
        blog_phase("setup");
        if (pv_true(pv_get(biber, "no_datasources"))) {
            /* Biber exits with success and writes nothing */
            bb_display_end(biber);
            result->status = BIBER_RUN_OK;
            result->warnings = (int)pv_count(pv_get(biber, "warnings"));
            pv_set(biber, "no_output", K("1"));
        } else {
            bob_set_output_target_file(output, outfile, K("1"));
            bcfg_postprocess_biber_opts();
            bb_prepare(biber);
            blog_phase("output");
            PV *text = bobbl_output(output);
            bstr_add(&result->bbl, pv_s(text), pv_len(text));
            blog_phase("end");
            bb_display_end(biber);
            result->warnings = (int)pv_count(pv_get(biber, "warnings"));
            result->errors = (int)pv_iv(pv_get(biber, "errors"));
            if (result->errors > 0) {
                result->status = BIBER_RUN_ERROR;
            } else {
                result->status = BIBER_RUN_OK;
            }
        }
    } else if (end == BLOG_NOT_IMPLEMENTED) {
        result->status = BIBER_RUN_NOT_IMPLEMENTED;
        snprintf(result->feature, sizeof result->feature, "%s", blog_feature());
    } else {
        result->status = BIBER_RUN_ERROR;
        result->errors = 1;
        if (bb_MASTER != NULL) {
            result->errors = (int)pv_iv(pv_get(bb_MASTER, "errors"));
            result->remove_bbl = pv_true(pv_get(bb_MASTER, "remove_output"));
        }
    }
    bstr_add(&result->blg, bstr_cstr(blog_blg()), blog_blg()->length);
    bstr_add(&result->screen, bstr_cstr(blog_screen()), blog_screen()->length);
    blog_end();
    bb_MASTER = NULL;
    bglue_end();
    pv_arena_end();
    bstr_free(&bcf);
}

void biber_run_result_free(BiberRunResult *result) {
    bstr_free(&result->bbl);
    bstr_free(&result->blg);
    bstr_free(&result->screen);
    free(result->bbl_path);
    free(result->blg_path);
    result->bbl_path = NULL;
    result->blg_path = NULL;
}
