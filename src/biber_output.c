/* nutex-biber, a C port of Biber 2.21 for NuTeX: Artistic License 2.0 (LICENSE), with the notices in NOTICE.
 * Ported from Biber 2.21's lib/Biber/Output/base.pm and lib/Biber/Output/bbl.pm. */
/* Biber::Output::base and Biber::Output::bbl (Biber 2.21, lib/Biber/Output/base.pm and bbl.pm) over PVs: the .bbl writer,
 * with the parts of URI 5.27 and Text::Wrap 2021.0814 it calls. A close port: line numbers ("bbl.pm:NNN") are those of Biber
 * 2.21's files. */
#include "biber_core.h"
#include "biber_uni.h"

#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/* ---------------------------------------------------------------------------------------------------------------------
 * Small Perl idioms over PVs
 * ------------------------------------------------------------------------------------------------------------------- */

static PV *hget(PV *h, PV *k) {
    return pv_getn(h, pv_s(k), pv_len(k));
}

static void hset(PV *h, PV *k, PV *v) {
    pv_setn(h, pv_s(k), pv_len(k), v);
}

/* $h->{$k} used as a hash, autovivified */
static PV *vivify_hash(PV *h, PV *k) {
    PV *v = hget(h, k);
    if (pv_is_hash(v)) {
        return v;
    }
    PV *made = pv_hash();
    hset(h, k, made);
    return made;
}

static PV *vivify_hash_c(PV *h, const char *k) {
    PV *v = pv_get(h, k);
    if (pv_is_hash(v)) {
        return v;
    }
    PV *made = pv_hash();
    pv_set(h, k, made);
    return made;
}

static PV *nz(PV *v) {
    if (v == NULL) {
        return pv_undef();
    }
    return v;
}

static PV *array_or_empty(PV *v) {
    if (pv_is_array(v)) {
        return v;
    }
    return pv_array();
}

static PV *defined_or(PV *a, PV *b) {
    if (pv_defined(a)) {
        return a;
    }
    return b;
}

static PV *bstr_pv(BStr *b) {
    PV *v = pv_strn(bstr_cstr(b), b->length);
    bstr_free(b);
    return v;
}

static void add_pv(BStr *b, PV *v) {
    bstr_add(b, pv_s(v), pv_len(v));
}

/* ---------------------------------------------------------------------------------------------------------------------
 * Output encodings: UTF-8, ISO-8859-1 and ASCII, under the names Perl's Encode resolves to them
 * ------------------------------------------------------------------------------------------------------------------- */

typedef enum {
    OUT_UTF8,
    OUT_LATIN1,
    OUT_ASCII
} OutEncoding;

static bool name_is(const char *lower, const char *name) {
    return strcmp(lower, name) == 0;
}

/* `^(?:iso[-_]?)?<digits>[-_]?1$` read off the lower-cased name, the form Encode::Alias gives ISO-8859-1 and latin1 */
static bool latin1_name(const char *lower) {
    const char *p = lower;
    if (strncmp(p, "iso", 3) == 0) {
        p += 3;
        if (*p == '-' || *p == '_') {
            p += 1;
        }
    }
    const char *rest = NULL;
    if (strncmp(p, "8859", 4) == 0) {
        rest = p + 4;
    } else if (strncmp(p, "latin", 5) == 0) {
        rest = p + 5;
    } else {
        return false;
    }
    if (*rest == '-' || *rest == '_') {
        rest += 1;
    }
    return strcmp(rest, "1") == 0;
}

static OutEncoding output_encoding(PV *name) {
    if (pv_eq(name, "UTF-8")) {
        return OUT_UTF8;
    }
    PV *lowered = pl_lc(nz(name));
    const char *lower = pv_s(lowered);
    if (name_is(lower, "utf-8") || name_is(lower, "utf8") || name_is(lower, "utf-8-strict")) {
        return OUT_UTF8;
    }
    if (latin1_name(lower)) {
        return OUT_LATIN1;
    }
    if (name_is(lower, "ascii") || name_is(lower, "us-ascii") || name_is(lower, "ansi_x3.4-1968") ||
        name_is(lower, "iso-646-us")) {
        return OUT_ASCII;
    }
    pl_not_implemented(pv_sprintf("the output encoding '%s' (NuTeX's Biber writes UTF-8, ISO-8859-1 and ASCII)",
                                  pv_s(name)));
}

static uint32_t encoding_limit(OutEncoding e) {
    switch (e) {
    case OUT_UTF8:
        return 0x10FFFF;
    case OUT_LATIN1:
        return 0xFF;
    case OUT_ASCII:
        return 0x7F;
    }
    return 0x7F;
}

/* encode($outenc, NFC($s), CHECK) =~ /SUBST/: whether the string, once encoded with the substitution character `subst`
 * for what cannot be encoded, contains that character (so also when it was there to begin with). */
static bool encoding_fails(PV *s, OutEncoding e, char subst) {
    PV *nfc = pl_nfc(nz(s));
    const char *bytes = pv_s(nfc);
    size_t n = pv_len(nfc);
    uint32_t limit = encoding_limit(e);
    size_t at = 0;
    while (at < n) {
        uint32_t cp = bu_decode(bytes, n, &at);
        if (cp == (uint32_t)(unsigned char)subst) {
            return true;
        }
        if (cp > limit) {
            return true;
        }
        if (e == OUT_UTF8 && cp >= 0xD800 && cp <= 0xDFFF) {
            return true;
        }
    }
    return false;
}

/* What PerlIO's :encoding() layer writes for the characters of `text` (NFC already): the bytes of the encoding, and for a
 * character it cannot encode Encode's PERLQQ escape (\x{263a} for the single-byte encodings; \x{D800} for a surrogate in
 * UTF-8, which Encode's UTF-8 writes with capitals). */
static PV *encode_output(BStr *text, OutEncoding e) {
    BStr out = {0};
    const char *bytes = bstr_cstr(text);
    size_t n = text->length;
    uint32_t limit = encoding_limit(e);
    size_t at = 0;
    while (at < n) {
        size_t from = at;
        uint32_t cp = bu_decode(bytes, n, &at);
        if (e == OUT_UTF8) {
            if (cp >= 0xD800 && cp <= 0xDFFF) {
                bstr_printf(&out, "\\x{%04X}", (unsigned)cp);
            } else {
                bstr_add(&out, bytes + from, at - from);
            }
            continue;
        }
        if (cp <= limit) {
            bstr_addc(&out, (char)(unsigned char)cp);
        } else {
            bstr_printf(&out, "\\x{%04x}", (unsigned)cp);
        }
    }
    return bstr_pv(&out);
}

/* ---------------------------------------------------------------------------------------------------------------------
 * URI 5.27: URI->new($s)->as_string
 * ------------------------------------------------------------------------------------------------------------------- */

typedef enum {
    URI_GENERIC,   /* URI::_generic, URI::_foreign and the classes without their own escaping */
    URI_SERVER,    /* the classes under URI::_server, whose _uric_escape IDNA-encodes the host */
    URI_GEO
} UriClass;

/* The implementor class Biber's bundled URI finds for a scheme (lower case): the scheme modules bundled in Biber 2.21's
 * PAR archive; any other scheme is URI::_foreign. */
static UriClass uri_class(PV *scheme) {
    static const char *const server_schemes[] = {"ftp",  "gopher", "http",  "https", "icap",  "icaps",  "ldap", "ldaps",
                                                 "mms",  "news",   "nntp",  "nntps", "pop",   "rlogin", "rsync", "rtsp",
                                                 "rtspu", "sftp",  "sip",   "sips",  "snews", "ssh",    "telnet",
                                                 "tn3270"};
    if (!pv_defined(scheme)) {
        return URI_GENERIC;
    }
    PV *lower = pl_lc(scheme);
    for (size_t i = 0; i < sizeof server_schemes / sizeof server_schemes[0]; ++i) {
        if (pv_eq(lower, server_schemes[i])) {
            return URI_SERVER;
        }
    }
    if (pv_eq(lower, "geo")) {
        return URI_GEO;
    }
    return URI_GENERIC;
}

/* $URI::uric plus '#': the characters _uric_escape leaves alone */
static bool uri_uric_or_hash(uint32_t c) {
    if (c >= 0x80) {
        return false;
    }
    if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) {
        return true;
    }
    return c != 0 && strchr(";/?:@&=+$,-_.!~*'()%#", (int)c) != NULL;
}

/* $URI::uric4host: uric and the square brackets */
static bool uri_uric4host(uint32_t c) {
    if (c == '#') {
        return false;
    }
    if (c == '[' || c == ']') {
        return true;
    }
    return uri_uric_or_hash(c);
}

/* URI::_punycode::encode_punycode (RFC 3492, with `use integer`) of the code points cps[0..n) */
static int64_t punycode_adapt(int64_t delta, int64_t numpoints, bool firsttime) {
    if (firsttime) {
        delta = delta / 700;
    } else {
        delta = delta / 2;
    }
    delta += delta / numpoints;
    int64_t k = 0;
    while (delta > ((36 - 1) * 26) / 2) {
        delta /= 36 - 1;
        k += 36;
    }
    return k + (((36 - 1 + 1) * delta) / (delta + 38));
}

static char punycode_digit(int64_t d) {
    if (d >= 0 && d <= 25) {
        return (char)('a' + d);
    }
    return (char)('0' + d - 26);
}

static PV *punycode_encode(const uint32_t *cps, size_t n) {
    BStr out = {0};
    int64_t code_n = 128;
    int64_t delta = 0;
    int64_t bias = 72;
    size_t basic = 0;
    for (size_t i = 0; i < n; ++i) {
        if (cps[i] < 0x80) {
            bstr_addc(&out, (char)cps[i]);
            basic += 1;
        }
    }
    size_t h = basic;
    if (basic > 0 && h < n) {
        bstr_addc(&out, '-');
    }
    while (h < n) {
        int64_t m = INT64_MAX;
        for (size_t i = 0; i < n; ++i) {
            if ((int64_t)cps[i] >= code_n && (int64_t)cps[i] < m) {
                m = (int64_t)cps[i];
            }
        }
        delta += (m - code_n) * (int64_t)(h + 1);
        code_n = m;
        for (size_t i = 0; i < n; ++i) {
            int64_t c = (int64_t)cps[i];
            if (c < code_n) {
                delta += 1;
            }
            if (c == code_n) {
                int64_t q = delta;
                for (int64_t k = 36;; k += 36) {
                    int64_t t = 0;
                    if (k <= bias) {
                        t = 1;
                    } else if (k >= bias + 26) {
                        t = 26;
                    } else {
                        t = k - bias;
                    }
                    if (q < t) {
                        break;
                    }
                    bstr_addc(&out, punycode_digit(t + ((q - t) % (36 - t))));
                    q = (q - t) / (36 - t);
                }
                bstr_addc(&out, punycode_digit(q));
                bias = punycode_adapt(delta, (int64_t)(h + 1), h == basic);
                delta = 0;
                h += 1;
            }
        }
        delta += 1;
        code_n += 1;
    }
    return bstr_pv(&out);
}

static bool all_ascii(PV *s) {
    const unsigned char *p = (const unsigned char *)pv_s(s);
    for (size_t i = 0; i < pv_len(s); ++i) {
        if (p[i] >= 0x80) {
            return false;
        }
    }
    return true;
}

/* URI::_idna::ToASCII of one label; false where it croaks (an empty label, one longer than 63 characters, or one that
 * already starts with the ACE prefix). nameprep is only lc in URI 5.27. */
static bool idna_to_ascii(PV *label, PV **out) {
    if (!all_ascii(label)) {
        label = pl_lc(label);
    }
    if (!all_ascii(label)) {
        if (pl_match(label, "^xn--", "")) {
            return false;
        }
        const char *bytes = pv_s(label);
        size_t n = pv_len(label);
        uint32_t *cps = xmalloc((n + 1) * sizeof *cps);
        size_t count = 0;
        size_t at = 0;
        while (at < n) {
            cps[count] = bu_decode(bytes, n, &at);
            count += 1;
        }
        label = pl_concat(K("xn--"), punycode_encode(cps, count));
        free(cps);
    }
    size_t length = pl_length(label);
    if (length == 0 || length > 63) {
        return false;
    }
    *out = label;
    return true;
}

/* URI::_idna::encode, inside _host_escape's eval: false when it croaks */
static bool idna_encode(PV *domain, PV **out) {
    PV *labels = pl_split("\\.", "", domain, -1);
    PV *last_empty = NULL;
    if (pv_count(labels) > 1 && pv_eq(pv_last(labels), "")) {
        last_empty = pv_pop(labels);
    }
    PV *encoded = pv_array();
    for (size_t i = 0; i < pv_count(labels); ++i) {
        PV *label = NULL;
        if (!idna_to_ascii(pv_at(labels, i), &label)) {
            return false;
        }
        pv_push(encoded, label);
    }
    if (last_empty != NULL) {
        pv_push(encoded, last_empty);
    }
    *out = pl_join(".", encoded);
    return true;
}

/* URI::_server::_uric_escape's host part (before URI::_uric_escape) */
static PV *uri_server_host_escape(PV *str) {
    PV *caps = pl_match_captures(str, "^((?:[a-zA-Z][a-zA-Z0-9.+\\-]*:)?)//([^/?\\#]*)(.*)$", "s");
    if (caps == NULL) {
        return str;
    }
    PV *scheme = pv_at(caps, 1);
    PV *host = pv_at(caps, 2);
    PV *rest = pv_at(caps, 3);
    PV *ui = K("");
    PV *ui_caps = pl_match_captures(host, "^(.*@)", "");
    if (ui_caps != NULL) {
        ui = pv_at(ui_caps, 1);
        host = pl_subst(host, "(.*@)", "", "", NULL);
    }
    PV *port = K("");
    PV *port_caps = pl_match_captures(host, "(:\\d+)\\z", "");
    if (port_caps != NULL) {
        port = pv_at(port_caps, 1);
        host = pl_subst(host, "(:\\d+)\\z", "", "", NULL);
    }
    /* _host_escape: nothing to do when every character is in uric4host */
    bool needs = false;
    const char *bytes = pv_s(host);
    size_t n = pv_len(host);
    size_t at = 0;
    while (at < n) {
        if (!uri_uric4host(bu_decode(bytes, n, &at))) {
            needs = true;
            break;
        }
    }
    if (!needs) {
        return str;
    }
    PV *encoded = NULL;
    if (!idna_encode(host, &encoded)) {
        return str;
    }
    BStr b = {0};
    add_pv(&b, scheme);
    bstr_adds(&b, "//");
    add_pv(&b, ui);
    add_pv(&b, encoded);
    add_pv(&b, port);
    add_pv(&b, rest);
    return bstr_pv(&b);
}

/* URI::_fix_uric_escape_for_host_part */
static PV *uri_fix_host_part(PV *str) {
    if (strchr(pv_s(str), '%') == NULL) {
        return str;
    }
    if (pl_match(str, "^(?:data|ldapi|urn|sqlite|sqlite3):", "s")) {
        return str;
    }
    if (pl_match(str, "^(?:mailto):", "s")) {
        str = pl_subst(str, "\\%5B", "[", "gi", NULL);
        str = pl_subst(str, "\\%5D", "]", "gi", NULL);
        return str;
    }
    PV *caps = pl_match_captures(str, "^((?:[a-zA-Z][a-zA-Z0-9.+\\-]*:)?)//([^/?\\#]+)(.*)$", "s");
    if (caps == NULL) {
        return str;
    }
    PV *orig = pv_at(caps, 2);
    PV *parts = pl_match_captures(orig, "^(.*@)?([^@]*)$", "");
    PV *user = K("");
    PV *host = K("");
    if (parts != NULL) {
        if (pv_true(pv_at(parts, 1))) {
            user = pv_at(parts, 1);
        }
        host = pv_at(parts, 2);
    }
    PV *port = K("");
    PV *port_caps = pl_match_captures(host, "(:\\d+)$", "");
    if (port_caps != NULL) {
        port = pv_at(port_caps, 1);
        host = pl_subst(host, "(:\\d+)$", "", "", NULL);
    }
    host = pl_subst(host, "\\%5B", "[", "gi", NULL);
    host = pl_subst(host, "\\%5D", "]", "gi", NULL);
    /* s/\Q$orig\E/$user$host$port/: the first occurrence */
    const char *s = pv_s(str);
    const char *found = NULL;
    size_t olen = pv_len(orig);
    for (size_t i = 0; i + olen <= pv_len(str); ++i) {
        if (memcmp(s + i, pv_s(orig), olen) == 0) {
            found = s + i;
            break;
        }
    }
    if (found == NULL) {
        return str;
    }
    BStr b = {0};
    bstr_add(&b, s, (size_t)(found - s));
    add_pv(&b, user);
    add_pv(&b, host);
    add_pv(&b, port);
    bstr_add(&b, found + olen, pv_len(str) - (size_t)(found - s) - olen);
    return bstr_pv(&b);
}

PV *bob_uri_as_string(PV *s) {
    PV *uri = K("");
    if (pv_defined(s)) {
        uri = s;
    }
    uri = pl_subst(uri, "^<(?:URL:)?(.*)>$", "$1", "", NULL);
    uri = pl_subst(uri, "^\"(.*)\"$", "$1", "", NULL);
    uri = pl_subst(uri, "^\\s+", "", "", NULL);
    uri = pl_subst(uri, "\\s+$", "", "", NULL);

    PV *scheme = pv_undef();
    PV *caps = pl_match_captures(uri, "^([a-zA-Z][a-zA-Z0-9.+\\-]*):", "s");
    if (caps != NULL) {
        scheme = pv_at(caps, 1);
    }
    UriClass class = uri_class(scheme);
    if (class == URI_GEO) {
        pl_not_implemented("a geo: URI in a URI field of the .bbl (URI::geo)");
    }
    PV *str = uri;
    if (class == URI_SERVER) {
        str = uri_server_host_escape(str);
    }
    /* URI::_uric_escape: s*([^$uric\#])* URI::Escape::escape_char($1) *ego, each byte of the character's UTF-8 as %XX */
    BStr b = {0};
    const char *bytes = pv_s(str);
    size_t n = pv_len(str);
    size_t at = 0;
    while (at < n) {
        size_t from = at;
        uint32_t cp = bu_decode(bytes, n, &at);
        if (uri_uric_or_hash(cp)) {
            bstr_addc(&b, (char)cp);
        } else {
            for (size_t i = from; i < at; ++i) {
                bstr_printf(&b, "%%%02X", (unsigned)(unsigned char)bytes[i]);
            }
        }
    }
    str = uri_fix_host_part(bstr_pv(&b));
    /* _init's "$scheme:$str" prefix never applies here: a scheme found at the start survives the escaping, and a string
     * without one is URI::_generic, which needs none. */
    return str;
}

/* ---------------------------------------------------------------------------------------------------------------------
 * Text::Wrap 2021.0814 and Text::Tabs (tabstop 8, unexpand on, huge 'wrap', separator "\n")
 * ------------------------------------------------------------------------------------------------------------------- */

typedef struct {
    uint32_t *cps;
    size_t n;
} Cps;

static Cps cps_of(const char *s, size_t n) {
    Cps c;
    c.cps = xmalloc((n + 1) * sizeof *c.cps);
    c.n = 0;
    size_t at = 0;
    while (at < n) {
        c.cps[c.n] = bu_decode(s, n, &at);
        c.n += 1;
    }
    return c;
}

static void add_cps(BStr *b, const uint32_t *cps, size_t from, size_t to) {
    for (size_t i = from; i < to; ++i) {
        bstr_add_cp(b, cps[i]);
    }
}

/* Text::Tabs::expand of one string: each line (split /^/m) has each tab replaced by spaces up to the next tab stop, where
 * the column counts only the \PM characters of the chunk since the previous tab (as the module's own loop does). */
static void tabs_expand(BStr *out, const uint32_t *cps, size_t n) {
    size_t i = 0;
    while (i < n) {
        size_t line_end = i;
        while (line_end < n && cps[line_end] != '\n') {
            line_end += 1;
        }
        if (line_end < n) {
            line_end += 1; /* the newline belongs to the line */
        }
        bool have_offs = false;
        size_t offs = 0;
        size_t chunk = i;
        for (size_t k = i; k <= line_end; ++k) {
            if (k == line_end || cps[k] == '\t') {
                if (have_offs) {
                    size_t pad = 8 - offs % 8;
                    for (size_t p = 0; p < pad; ++p) {
                        bstr_addc(out, ' ');
                    }
                }
                add_cps(out, cps, chunk, k);
                offs = 0;
                for (size_t q = chunk; q < k; ++q) {
                    if (!bu_is_mark(cps[q])) {
                        offs += 1;
                    }
                }
                have_offs = true;
                chunk = k + 1;
            }
        }
        i = line_end;
    }
}

static PV *expand_pv(PV *s) {
    Cps c = cps_of(pv_s(s), pv_len(s));
    BStr b = {0};
    tabs_expand(&b, c.cps, c.n);
    free(c.cps);
    return bstr_pv(&b);
}

/* _xlen: the number of \PM characters */
static long xlen(PV *s) {
    Cps c = cps_of(pv_s(s), pv_len(s));
    long count = 0;
    for (size_t i = 0; i < c.n; ++i) {
        if (!bu_is_mark(c.cps[i])) {
            count += 1;
        }
    }
    free(c.cps);
    return count;
}

/* The end of one \PM\pM* unit at i, or i when a mark (or the end) is there */
static size_t unit_end(const uint32_t *cps, size_t n, size_t i) {
    if (i >= n || bu_is_mark(cps[i])) {
        return i;
    }
    i += 1;
    while (i < n && bu_is_mark(cps[i])) {
        i += 1;
    }
    return i;
}

/* $break = (?=\s)(?:\r\n|\PM\pM*) at i: its end, or i when it does not match */
static size_t break_end(const uint32_t *cps, size_t n, size_t i) {
    if (i >= n || !bu_is_space(cps[i])) {
        return i;
    }
    if (cps[i] == '\r' && i + 1 < n && cps[i + 1] == '\n') {
        return i + 2;
    }
    return unit_end(cps, n, i);
}

/* Text::Tabs::unexpand of one line (no newline): expand, then every whole chunk of 8 units that ends in two or more
 * spaces has them replaced by a tab; the last, partial chunk is kept as it is. */
static void unexpand_line(BStr *out, const uint32_t *line_cps, size_t line_n) {
    BStr expanded = {0};
    tabs_expand(&expanded, line_cps, line_n);
    Cps c = cps_of(bstr_cstr(&expanded), expanded.length);
    bstr_free(&expanded);
    size_t i = 0;
    while (i < c.n) {
        /* the field before a match: marks where no unit starts */
        size_t start = i;
        while (start < c.n && bu_is_mark(c.cps[start])) {
            start += 1;
        }
        size_t end = start;
        size_t units = 0;
        while (units < 8 && end < c.n) {
            size_t next = unit_end(c.cps, c.n, end);
            if (next == end) {
                break;
            }
            end = next;
            units += 1;
        }
        if (units < 8) {
            /* no more matches: the rest is the last field ($lastbit), untouched unless it is 8 spaces */
            add_cps(out, c.cps, i, c.n);
            i = c.n;
            break;
        }
        add_cps(out, c.cps, i, start);
        /* s/  +$/\t/ on the chunk */
        size_t spaces = 0;
        while (spaces < end - start && c.cps[end - 1 - spaces] == ' ') {
            spaces += 1;
        }
        if (spaces >= 2) {
            add_cps(out, c.cps, start, end - spaces);
            bstr_addc(out, '\t');
        } else {
            add_cps(out, c.cps, start, end);
        }
        i = end;
    }
    free(c.cps);
}

static void unexpand(BStr *out, PV *s) {
    Cps c = cps_of(pv_s(s), pv_len(s));
    size_t line_start = 0;
    for (size_t i = 0; i <= c.n; ++i) {
        if (i == c.n || c.cps[i] == '\n') {
            unexpand_line(out, c.cps + line_start, i - line_start);
            if (i < c.n) {
                bstr_addc(out, '\n');
            }
            line_start = i + 1;
        }
    }
    free(c.cps);
}

PV *bob_text_wrap(PV *initial_tab, PV *subsequent_tab, PV *text, long columns) {
    /* `map +( defined $_ ? $_ : '' ), @_` */
    PV *ip = initial_tab;
    if (!pv_defined(ip)) {
        ip = K("");
    }
    PV *xp = subsequent_tab;
    if (!pv_defined(xp)) {
        xp = K("");
    }
    PV *t_pv = expand_pv(nz(text));
    PV *lead = ip;
    long nll = columns - xlen(expand_pv(xp)) - 1;
    if (nll <= 0 && pv_len(xp) > 0) {
        /* "Increasing $Text::Wrap::columns ..." (a warning Biber's log does not show) */
        columns = xlen(expand_pv(xp)) + 2;
        nll = 1;
    }
    long ll = columns - xlen(expand_pv(ip)) - 1;
    if (ll < 0) {
        ll = 0;
    }
    PV *nl = K("");
    BStr r = {0};
    Cps t = cps_of(pv_s(t_pv), pv_len(t_pv));
    BStr remainder = {0};
    size_t pos = 0;

    for (;;) {
        /* while ($t !~ /\G(?:$break)*\Z/gc): on a match pos moves to its end */
        size_t q = pos;
        for (;;) {
            size_t next = break_end(t.cps, t.n, q);
            if (next == q) {
                break;
            }
            q = next;
        }
        if (q == t.n || (q + 1 == t.n && t.cps[q] == '\n')) {
            pos = q;
            break;
        }

        /* the units that may go on this line: (?:(?!\n)\PM\pM*){0,$ll} */
        size_t bounds_count = 0;
        size_t *bounds = xmalloc(((size_t)ll + 1) * sizeof *bounds);
        bounds[0] = pos;
        bounds_count = 1;
        while ((long)(bounds_count - 1) < ll) {
            size_t at = bounds[bounds_count - 1];
            if (at >= t.n || t.cps[at] == '\n') {
                break;
            }
            size_t next = unit_end(t.cps, t.n, at);
            if (next == at) {
                break;
            }
            bounds[bounds_count] = next;
            bounds_count += 1;
        }
        bool matched = false;
        size_t line_end = pos;
        size_t rem_end = pos;
        for (size_t k = bounds_count; k > 0; --k) {
            size_t at = bounds[k - 1];
            size_t b = break_end(t.cps, t.n, at);
            if (b > at) {
                matched = true;
                line_end = at;
                rem_end = b;
                break;
            }
            if (at < t.n && t.cps[at] == '\n') {
                size_t e = at;
                while (e < t.n && t.cps[e] == '\n') {
                    e += 1;
                }
                matched = true;
                line_end = at;
                rem_end = e;
                break;
            }
            if (at == t.n) {
                matched = true;
                line_end = at;
                rem_end = at;
                break;
            }
        }
        BStr piece = {0};
        add_pv(&piece, nl);
        add_pv(&piece, lead);
        if (matched) {
            add_cps(&piece, t.cps, pos, line_end);
            bstr_clear(&remainder);
            add_cps(&remainder, t.cps, line_end, rem_end);
            pos = rem_end;
        } else if ((long)(bounds_count - 1) == ll) {
            /* $huge eq 'wrap': exactly $ll units */
            add_cps(&piece, t.cps, pos, bounds[bounds_count - 1]);
            bstr_clear(&remainder);
            bstr_addc(&remainder, '\n');
            pos = bounds[bounds_count - 1];
        } else {
            free(bounds);
            bstr_free(&piece);
            pl_die("Wrap.pm:69", "This shouldn't happen");
        }
        free(bounds);
        unexpand(&r, bstr_pv(&piece));
        lead = xp;
        ll = nll;
        nl = K("\n");
    }
    bstr_add(&r, bstr_cstr(&remainder), remainder.length);
    bstr_free(&remainder);
    if (pos != t.n) {
        add_pv(&r, lead);
        add_cps(&r, t.cps, pos, t.n);
    }
    free(t.cps);
    return bstr_pv(&r);
}

/* ---------------------------------------------------------------------------------------------------------------------
 * Biber::Output::base
 * ------------------------------------------------------------------------------------------------------------------- */

static PV *output_data(PV *self) {
    return vivify_hash_c(self, "output_data");
}

PV *bob_new(PV *obj) {
    PV *self = NULL;
    if (pv_is_hash(obj) && strcmp(pv_ref(obj), "HASH") == 0) {
        self = pv_bless(obj, "Biber::Output::base");
    } else {
        self = pv_bless(pv_hash(), "Biber::Output::base");
    }
    pv_set(output_data(self), "HEAD", K(""));
    pv_set(output_data(self), "TAIL", K(""));
    return self;
}

PV *bob_set_output_target_file(PV *self, PV *file, PV *init) {
    (void)init;
    pv_set(self, "output_target_file", nz(file));
    /* Biber opens the file here (IO::File, with the output encoding layer); the port's caller writes the .bbl that
     * bobbl_output returns. */
    return pv_undef();
}

PV *bob_get_output_target_file(PV *self) {
    return pv_get(self, "output_target_file");
}

void bob_set_output_target(PV *self, PV *target) {
    pv_set(self, "output_target", nz(target));
}

void bob_set_output_head(PV *self, PV *data) {
    pv_set(output_data(self), "HEAD", nz(data));
}

void bob_set_output_tail(PV *self, PV *data) {
    pv_set(output_data(self), "TAIL", nz(data));
}

PV *bob_get_output_head(PV *self) {
    return pv_get(output_data(self), "HEAD");
}

PV *bob_get_output_tail(PV *self) {
    return pv_get(output_data(self), "TAIL");
}

void bob_add_output_head(PV *self, PV *data) {
    PV *od = output_data(self);
    pv_set(od, "HEAD", pl_concat(pv_get(od, "HEAD"), nz(data)));
}

void bob_add_output_tail(PV *self, PV *data) {
    PV *od = output_data(self);
    pv_set(od, "TAIL", pl_concat(pv_get(od, "TAIL"), nz(data)));
}

void bob_set_output_section(PV *self, PV *secnum, PV *section) {
    hset(vivify_hash_c(self, "section"), nz(secnum), nz(section));
}

PV *bob_get_output_section(PV *self, PV *secnum) {
    return hget(pv_get(self, "section"), nz(secnum));
}

/* $self->{output_data}{KIND}{$secnum}{index}{$key} (without autovivifying) */
static PV *stored_entry(PV *self, const char *kind, PV *secnum, PV *key) {
    PV *by_section = hget(pv_get(pv_get(self, "output_data"), kind), secnum);
    return hget(pv_get(by_section, "index"), key);
}

/* $a || $b || $c over the three indexes */
static PV *any_stored_entry(PV *self, PV *secnum, PV *key) {
    PV *e = stored_entry(self, "ENTRIES", secnum, key);
    if (pv_true(e)) {
        return e;
    }
    e = stored_entry(self, "MISSING_ENTRIES", secnum, key);
    if (pv_true(e)) {
        return e;
    }
    return stored_entry(self, "ALIAS_ENTRIES", secnum, key);
}

PV *bob_get_output_entries(PV *self, PV *section, PV *list) {
    PV *out = pv_array();
    PV *keys = array_or_empty(bdl_get_keys(list));
    for (size_t i = 0; i < pv_count(keys); ++i) {
        pv_push(out, nz(any_stored_entry(self, section, pv_at(keys, i))));
    }
    return out;
}

PV *bob_get_output_entry(PV *self, PV *key, PV *list, PV *secnum) {
    /* defaults - mainly for tests */
    if (!pv_defined(secnum)) {
        if (pv_true(bcfg_getoption(K("tool"))) || pv_eq(bcfg_getoption(K("output_format")), "bibtex")) {
            secnum = K("99999");
        } else {
            secnum = K("0");
        }
    }
    PV *section = bob_get_output_section(self, secnum);

    /* Force a return of undef if there is no output for this key to avoid dereferencing errors in tests */
    PV *out = any_stored_entry(self, secnum, key);
    PV *out_string = out;
    if (pv_true(list)) {
        out_string = bdl_instantiate_entry(list, section, out, key, NULL);
    }

    /* If requested to convert UTF-8 to macros ... */
    if (pv_true(bcfg_getoption(K("output_safechars")))) {
        out_string = butil_latex_recode_output(out_string);
    } else { /* ... or, check for encoding problems and force macros */
        PV *outenc = bcfg_getoption(K("output_encoding"));
        if (!pv_eq(outenc, "UTF-8")) {
            /* Can this entry be represented in the output encoding? (encode's default substitution is '?') */
            if (encoding_fails(out_string, output_encoding(outenc), '?')) {
                out_string = butil_latex_recode_output(out_string);
                biber_warn(pv_fmt("The entry '%s' has characters which cannot be encoded in '%s'. Recoding problematic "
                                  "characters into macros.",
                                  pv_s(key), pv_s(outenc)),
                           NULL);
            }
        }
    }
    if (pv_true(out)) {
        return pl_nfc(out_string);
    }
    return pv_undef();
}

void bob_create_output_section(PV *self) {
    if (!pv_isa(self, "Biber::Output::bbl")) {
        pl_not_implemented(pv_sprintf("the output class %s (NuTeX's Biber writes only .bbl)", pv_ref(self)));
    }
    PV *secnum = bb_get_current_section(bb_MASTER);
    PV *section = bsecs_get_section(bb_sections(bb_MASTER), secnum);

    /* We rely on the order of this array for the order of the output */
    PV *citekeys = array_or_empty(bsec_get_citekeys(section));
    for (size_t i = 0; i < pv_count(citekeys); ++i) {
        PV *k = pv_at(citekeys, i);
        /* Regular entry */
        PV *be = bsec_bibentry(section, k);
        if (!pv_true(be)) {
            biber_error(pv_fmt("Cannot find entry with key '%s' to output", pv_s(k)), false);
            /* with nodieonerror Biber goes on, and dies calling a method on undef */
            pl_die("bbl.pm:198", "Can't call method \"get_field\" on an undefined value");
        }
        bobbl_set_output_entry(self, be, section, bcfg_get_dm());
    }

    /* Make sure the output object knows about the output section */
    bob_set_output_section(self, secnum, section);

    /* undef citekeys are global to a section. Missing citekeys */
    PV *undef_keys = array_or_empty(bsec_get_undef_citekeys(section));
    for (size_t i = 0; i < pv_count(undef_keys); ++i) {
        bobbl_set_output_undefkey(self, pv_at(undef_keys, i), section);
    }

    /* alias citekeys are global to a section (Perl: hash order; the output sorts them) */
    PV *aliases = array_or_empty(bsec_get_citekey_aliases(section));
    for (size_t i = 0; i < pv_count(aliases); ++i) {
        PV *k = pv_at(aliases, i);
        PV *realkey = bsec_get_citekey_alias(section, k);
        bobbl_set_output_keyalias(self, k, realkey, section);
    }
}

/* ---------------------------------------------------------------------------------------------------------------------
 * Biber::Output::bbl
 * ------------------------------------------------------------------------------------------------------------------- */

PV *bobbl_new(PV *obj) {
    PV *self = bob_new(obj);
    pv_bless(self, "Biber::Output::bbl");
    BStr head = {0};
    bstr_adds(&head, "% $ biblatex auxiliary file $\n");
    bstr_printf(&head, "%% $ biblatex bbl format version %s $\n", pv_s(bconst_BBL_VERSION));
    bstr_adds(&head, "% Do not modify the above lines!\n"
                     "%\n"
                     "% This is an auxiliary file used by the 'biblatex' package.\n"
                     "% This file may safely be deleted. It will be recreated by\n"
                     "% biber as required.\n"
                     "%\n"
                     "\\begingroup\n"
                     "\\makeatletter\n"
                     "\\@ifundefined{ver@biblatex.sty}\n"
                     "  {\\@latex@error\n"
                     "     {Missing 'biblatex' package}\n"
                     "     {The bibliography requires the 'biblatex' package.}\n"
                     "      \\aftergroup\\endinput}\n"
                     "  {}\n"
                     "\\endgroup\n"
                     "\n");
    pv_set(output_data(self), "HEAD", bstr_pv(&head));
    return self;
}

void bobbl_create_output_misc(PV *self) {
    PV *od = output_data(self);
    PV *pa = bb_get_preamble(bb_MASTER);
    if (pv_true(pa)) {
        pa = pl_join("%\n", array_or_empty(pa));
        /* If requested to convert UTF-8 to macros ... */
        if (pv_true(bcfg_getoption(K("output_safechars")))) {
            pa = butil_latex_recode_output(pa);
        } else { /* ... or, check for encoding problems and force macros */
            PV *outenc = bcfg_getoption(K("output_encoding"));
            if (!pv_eq(outenc, "UTF-8")) {
                if (encoding_fails(pa, output_encoding(outenc), '\0')) {
                    pa = butil_latex_recode_output(pa);
                }
            }
        }
        BStr b = {0};
        add_pv(&b, pv_get(od, "HEAD"));
        bstr_adds(&b, "\\preamble{%\n");
        add_pv(&b, pa);
        bstr_adds(&b, "%\n}\n\n");
        pv_set(od, "HEAD", bstr_pv(&b));
    }
    pv_set(od, "TAIL", pl_concat(pv_get(od, "TAIL"), K("\\endinput\n\n")));
}

/* Perl's abs() of a string that looks like a number, printed as Perl prints the result: an integer string stays an
 * integer (unsigned past the signed range), anything else is a double. */
static PV *perl_abs(PV *y) {
    PV *caps = pl_match_captures(y, "\\A\\s*[+-]?([0-9]+)\\s*\\z", "");
    if (caps != NULL) {
        PV *digits = pv_at(caps, 1);
        const char *d = pv_s(digits);
        size_t n = pv_len(digits);
        while (n > 1 && d[0] == '0') {
            d += 1;
            n -= 1;
        }
        /* up to 18446744073709551615 Perl keeps the integer */
        if (n < 20 || (n == 20 && strcmp(d, "18446744073709551615") <= 0)) {
            return pv_strn(d, n);
        }
    }
    double v = fabs(pv_num(y));
    return pl_num_str(v);
}

PV *bobbl__printfield(PV *be, PV *field, PV *str) {
    const char *field_type = "field";
    PV *dm = bcfg_get_dm();
    PV *outfield = bdm_get_outcase(dm, field);

    if (pv_true(butil_is_null(str)) && !pv_true(bdm_field_is_nullok(dm, field))) {
        return K("");
    }

    /* crossref and xref are of type 'strng' in the .bbl */
    if (pv_eq(pl_lc(field), "crossref") || pv_eq(pl_lc(field), "xref")) {
        field_type = "strng";
    }

    /* Output absolute astronomical year by default (with year 0); biblatex will adjust the years when printed with
     * BCE/CE eras. m/^(.*)(?!end)year$/: the lookahead is always true before "year", so every field ending in "year". */
    PV *caps = pl_match_captures(field, "^(.*)(?!end)year$", "");
    if (caps != NULL) {
        PV *y = bent_get_field(be, pl_concat(pv_at(caps, 1), K("year")));
        if (pv_true(y)) {
            if (pv_looks_like_number(y)) {
                str = perl_abs(y);
            }
        }
    }

    /* auto-escape TeX special chars if the entry is not a BibTeX entry and it's not a string field */
    if (strcmp(field_type, "strng") != 0 && !pv_eq(bent_get_field(be, K("datatype")), "bibtex")) {
        str = pl_subst(str, "(?<!\\\\)(\\#|\\&|\\%)", "\\\\$1", "gxms", NULL);
    }

    PV *wraplines = bcfg_getoption(K("wraplines"));
    BStr b = {0};
    if (pv_true(wraplines)) {
        long columns = (long)pv_iv(wraplines);
        /* 16 is the length of '      \field{}{}' or '      \strng{}{}' */
        double width = 16 + (double)pl_gc_length(outfield) + (double)pl_gc_length(str);
        if (width > 2 * (double)columns) {
            bstr_printf(&b, "      \\%s{", field_type);
            add_pv(&b, outfield);
            bstr_adds(&b, "}{%\n");
            add_pv(&b, bob_text_wrap(K("      "), K("      "), str, columns));
            bstr_adds(&b, "%\n      }\n");
            return bstr_pv(&b);
        }
        if (width > (double)columns) {
            BStr line = {0};
            bstr_printf(&line, "\\%s{", field_type);
            add_pv(&line, outfield);
            bstr_adds(&line, "}{");
            add_pv(&line, str);
            bstr_adds(&line, "}");
            add_pv(&b, bob_text_wrap(K("      "), K("      "), bstr_pv(&line), columns));
            bstr_addc(&b, '\n');
            return bstr_pv(&b);
        }
    }
    bstr_printf(&b, "      \\%s{", field_type);
    add_pv(&b, outfield);
    bstr_adds(&b, "}{");
    add_pv(&b, str);
    bstr_adds(&b, "}\n");
    return bstr_pv(&b);
}

void bobbl_set_output_keyalias(PV *self, PV *alias, PV *key, PV *section) {
    PV *secnum = bsec_number(section);
    BStr b = {0};
    bstr_adds(&b, "  \\keyalias{");
    add_pv(&b, alias);
    bstr_adds(&b, "}{");
    add_pv(&b, key);
    bstr_adds(&b, "}\n");
    /* Create an index by keyname for easy retrieval */
    PV *index = vivify_hash_c(vivify_hash(vivify_hash_c(output_data(self), "ALIAS_ENTRIES"), secnum), "index");
    hset(index, alias, bstr_pv(&b));
}

void bobbl_set_output_undefkey(PV *self, PV *key, PV *section) {
    PV *secnum = bsec_number(section);
    BStr b = {0};
    bstr_adds(&b, "  \\missing{");
    add_pv(&b, key);
    bstr_adds(&b, "}\n");
    PV *index = vivify_hash_c(vivify_hash(vivify_hash_c(output_data(self), "MISSING_ENTRIES"), secnum), "index");
    hset(index, key, bstr_pv(&b));
}

static void bds(BStr *acc, const char *name) {
    bstr_printf(acc, "      <BDS>%s</BDS>\n", name);
}

static void bds_pv(BStr *acc, PV *prefix, const char *name) {
    bstr_adds(acc, "      <BDS>");
    add_pv(acc, prefix);
    bstr_printf(acc, "%s</BDS>\n", name);
}

/* $be->get_field("${d}suffix") */
static PV *field_with(PV *be, PV *d, const char *suffix) {
    return bent_get_field(be, pl_concat(d, pv_str(suffix)));
}

/* `lc($l->[-1]) eq others_string` then `pop $l->@*` (Biber removes "others" from the entry's own list) */
static bool pop_others(PV *list) {
    PV *last = pv_last(list);
    PV *others = bcfg_getoption(K("others_string"));
    if (pl_eq(pl_lc(nz(last)), nz(others))) {
        pv_pop(list);
        return true;
    }
    return false;
}

static void output_annotations(BStr *acc, PV *key) {
    PV *fields = array_or_empty(bann_get_annotated_fields(K("field"), key));
    for (size_t i = 0; i < pv_count(fields); ++i) {
        PV *f = pv_at(fields, i);
        PV *names = array_or_empty(bann_get_annotations(K("field"), key, f));
        for (size_t j = 0; j < pv_count(names); ++j) {
            PV *n = pv_at(names, j);
            PV *v = bann_get_annotation(K("field"), key, f, n, NULL, NULL);
            PV *l = bann_is_literal_annotation(K("field"), key, f, n, NULL, NULL);
            bstr_adds(acc, "      \\annotation{field}{");
            add_pv(acc, f);
            bstr_adds(acc, "}{");
            add_pv(acc, n);
            bstr_adds(acc, "}{}{}{");
            add_pv(acc, l);
            bstr_adds(acc, "}{");
            add_pv(acc, v);
            bstr_adds(acc, "}\n");
        }
    }

    fields = array_or_empty(bann_get_annotated_fields(K("item"), key));
    for (size_t i = 0; i < pv_count(fields); ++i) {
        PV *f = pv_at(fields, i);
        PV *names = array_or_empty(bann_get_annotations(K("item"), key, f));
        for (size_t j = 0; j < pv_count(names); ++j) {
            PV *n = pv_at(names, j);
            PV *items = array_or_empty(bann_get_annotated_items(K("item"), key, f, n));
            for (size_t k = 0; k < pv_count(items); ++k) {
                PV *c = pv_at(items, k);
                PV *v = bann_get_annotation(K("item"), key, f, n, c, NULL);
                PV *l = bann_is_literal_annotation(K("item"), key, f, n, c, NULL);
                bstr_adds(acc, "      \\annotation{item}{");
                add_pv(acc, f);
                bstr_adds(acc, "}{");
                add_pv(acc, n);
                bstr_adds(acc, "}{");
                add_pv(acc, c);
                bstr_adds(acc, "}{}{");
                add_pv(acc, l);
                bstr_adds(acc, "}{");
                add_pv(acc, v);
                bstr_adds(acc, "}\n");
            }
        }
    }

    fields = array_or_empty(bann_get_annotated_fields(K("part"), key));
    for (size_t i = 0; i < pv_count(fields); ++i) {
        PV *f = pv_at(fields, i);
        PV *names = array_or_empty(bann_get_annotations(K("part"), key, f));
        for (size_t j = 0; j < pv_count(names); ++j) {
            PV *n = pv_at(names, j);
            PV *items = array_or_empty(bann_get_annotated_items(K("part"), key, f, n));
            for (size_t k = 0; k < pv_count(items); ++k) {
                PV *c = pv_at(items, k);
                PV *parts = array_or_empty(bann_get_annotated_parts(K("part"), key, f, n, c));
                for (size_t q = 0; q < pv_count(parts); ++q) {
                    PV *p = pv_at(parts, q);
                    PV *v = bann_get_annotation(K("part"), key, f, n, c, p);
                    PV *l = bann_is_literal_annotation(K("part"), key, f, n, c, p);
                    bstr_adds(acc, "      \\annotation{part}{");
                    add_pv(acc, f);
                    bstr_adds(acc, "}{");
                    add_pv(acc, n);
                    bstr_adds(acc, "}{");
                    add_pv(acc, c);
                    bstr_adds(acc, "}{");
                    add_pv(acc, p);
                    bstr_adds(acc, "}{");
                    add_pv(acc, l);
                    bstr_adds(acc, "}{");
                    add_pv(acc, v);
                    bstr_adds(acc, "}\n");
                }
            }
        }
    }
}

/* The set parent's few lines (bbl.pm:227-266) */
static void output_set_parent(BStr *acc, PV *be, PV *bee, PV *key) {
    bds(acc, "ENTRYSET");
    /* Set parents need this - it is the labelalpha from the first entry */
    if (pv_true(bcfg_getblxoption(NULL, K("labelalpha"), bee, key))) {
        bds(acc, "LABELALPHA");
        bds(acc, "EXTRAALPHA");
    }
    bds(acc, "SORTINIT");
    bds(acc, "SORTINITHASH");
    /* labelprefix is list-specific. It is only defined if there is no shorthand */
    bds(acc, "LABELPREFIX");
    /* Label can be in set parents */
    PV *lab = bent_get_field(be, K("label"));
    if (pv_true(lab)) {
        bstr_adds(acc, "      \\field{label}{");
        add_pv(acc, lab);
        bstr_adds(acc, "}\n");
    }
    /* Annotation can be in set parents */
    PV *ann = bent_get_field(be, K("annotation"));
    if (pv_true(ann)) {
        bstr_adds(acc, "      \\field{annotation}{");
        add_pv(acc, ann);
        bstr_adds(acc, "}\n");
    }
    /* Sets can have shorthands */
    PV *sh = bent_get_field(be, K("shorthand"));
    if (pv_true(sh)) {
        bstr_adds(acc, "      \\field{shorthand}{");
        add_pv(acc, sh);
        bstr_adds(acc, "}\n");
    }
    /* Keyword is necessary in some cases */
    PV *k = bent_get_field(be, K("keywords"));
    if (pv_true(k)) {
        bstr_adds(acc, "      \\keyw{");
        add_pv(acc, pl_join(",", array_or_empty(k)));
        bstr_adds(acc, "}\n");
    }
}

void bobbl_set_output_entry(PV *self, PV *be, PV *section, PV *dm) {
    PV *bee = bent_get_field(be, K("entrytype"));
    PV *outtype = defined_or(bdm_get_outcase(dm, bee), bee);
    PV *secnum = bsec_number(section);
    PV *key = bent_get_field(be, K("citekey"));
    BStr acc = {0};
    PV *dmh = pv_get(dm, "helpers");
    PV *un = bcfg_getblxoption(secnum, K("uniquename"), bee, key);
    PV *ul = bcfg_getblxoption(secnum, K("uniquelist"), bee, key);
    PV *lni = bent_get_labelname_info(be);
    PV *nl = bent_get_field(be, lni);

    /* Per-namelist uniquelist */
    if (pv_defined(lni) && pv_true(bnames_get_option(nl, K("uniquelist")))) {
        ul = bnames_get_option(nl, K("uniquelist"));
    }
    /* Per-namelist uniquename */
    if (pv_defined(lni) && pv_true(bnames_get_option(nl, K("uniquename")))) {
        un = bnames_get_option(nl, K("uniquename"));
    }

    /* Skip entrytypes we don't want to output according to datamodel */
    if (pv_true(bdm_entrytype_is_skipout(dm, bee))) {
        return;
    }
    PV *kc = bsec_get_citecount(section, key);
    bstr_adds(&acc, "    \\entry{");
    add_pv(&acc, key);
    bstr_adds(&acc, "}{");
    add_pv(&acc, outtype);
    bstr_adds(&acc, "}{");
    add_pv(&acc, pl_join(",", array_or_empty(butil_filter_entry_options(secnum, be))));
    bstr_adds(&acc, "}{");
    if (!(pv_num(kc) == -1)) {
        add_pv(&acc, kc);
    }
    bstr_adds(&acc, "}\n");

    /* Generate set information. Set parents are special and need very little */
    if (pv_eq(bee, "set")) {
        output_set_parent(&acc, be, bee, key);
        /* Skip everything else; labelnumber is generated by biblatex after reading the .bbl */
        goto ENDENTRY;
    }
    /* Everything else that isn't a set parent gets a \inset if it's a set member */
    PV *es = bent_get_field(be, K("entryset"));
    if (pv_true(es)) {
        bstr_adds(&acc, "      \\inset{");
        add_pv(&acc, pl_join(",", array_or_empty(es)));
        bstr_adds(&acc, "}\n");
    }

    /* Output name fields */
    PV *namelists = array_or_empty(pv_get(dmh, "namelists"));
    for (size_t i = 0; i < pv_count(namelists); ++i) {
        PV *namefield = pv_at(namelists, i);
        PV *nf = bent_get_field(be, namefield);
        if (!pv_true(nf)) {
            continue;
        }
        PV *nlid = bnames_get_id(nf);
        bool is_labelname = pv_defined(lni) && pl_eq(lni, namefield);

        /* Did we have "and others" in the data? */
        if (pv_true(bnames_get_morenames(nf))) {
            bstr_adds(&acc, "      \\true{more");
            add_pv(&acc, namefield);
            bstr_adds(&acc, "}\n");
            /* Is this name labelname? If so, provide \morelabelname */
            if (is_labelname) {
                bstr_adds(&acc, "      \\true{morelabelname}\n");
            }
        }

        /* Per-name uniquename if this is labelname */
        if (is_labelname) {
            if (pv_defined(bnames_get_option(nf, K("uniquename")))) {
                un = bnames_get_option(nf, K("uniquename"));
            }
        }

        PV *total = bnames_count(nf);
        PV *nfv = K("");
        if (is_labelname) {
            PV *plo = pv_array();
            /* Add uniquelist if requested */
            if (!pv_eq(ul, "false")) {
                pv_push(plo, pl_concat3(K("<BDS>UL-"), nlid, K("</BDS>")));
            }
            /* Add per-namelist options. Perl: hash order (keys of $CONFIG_SCOPEOPT_BIBLATEX{NAMELIST}); here the order
             * Biber::Constants lists them. */
            PV *scope = pv_get(bconst_CONFIG_SCOPEOPT_BIBLATEX, "NAMELIST");
            for (size_t k = 0; k < pv_keys_count(scope); ++k) {
                PV *nlo = pv_str(pv_key_at(scope, k));
                PV *nlov = bnames_get_option(nf, nlo);
                if (!pv_defined(nlov)) {
                    continue;
                }
                PV *spec = hget(pv_get(bconst_CONFIG_BIBLATEX_OPTIONS, "NAMELIST"), nlo);
                if (pv_true(pv_get(spec, "OUTPUT"))) {
                    pv_push(plo, pl_concat3(nlo, K("="), butil_map_boolean(nlo, nlov, K("tostring"))));
                }
            }
            nfv = pl_join(",", plo);
        }

        bstr_adds(&acc, "      \\name{");
        add_pv(&acc, namefield);
        bstr_adds(&acc, "}{");
        add_pv(&acc, total);
        bstr_adds(&acc, "}{");
        add_pv(&acc, nfv);
        bstr_adds(&acc, "}{%\n");
        PV *all = array_or_empty(bnames_names(nf));
        for (size_t k = 0; k < pv_count(all); ++k) {
            add_pv(&acc, bename_name_to_bbl(pv_at(all, k), un));
        }
        bstr_adds(&acc, "      }\n");
    }

    /* Output list fields */
    PV *lists = array_or_empty(pv_get(dmh, "lists"));
    for (size_t i = 0; i < pv_count(lists); ++i) {
        PV *listfield = pv_at(lists, i);
        PV *lf = bent_get_field(be, listfield);
        if (!pv_true(lf)) {
            continue;
        }
        if (pop_others(lf)) {
            bstr_adds(&acc, "      \\true{more");
            add_pv(&acc, listfield);
            bstr_adds(&acc, "}\n");
        }
        bstr_adds(&acc, "      \\list{");
        add_pv(&acc, listfield);
        bstr_printf(&acc, "}{%zu}{%%\n", pv_count(lf));
        for (size_t k = 0; k < pv_count(lf); ++k) {
            bstr_adds(&acc, "        {");
            add_pv(&acc, pv_at(lf, k));
            bstr_adds(&acc, "}%\n");
        }
        bstr_adds(&acc, "      }\n");
    }

    /* Output labelname hashes */
    bds(&acc, "NAMEHASH");
    bds(&acc, "FULLHASH");
    bds(&acc, "FULLHASHRAW");
    bds(&acc, "BIBNAMEHASH");

    /* Output namelist hashes */
    for (size_t i = 0; i < pv_count(namelists); ++i) {
        PV *namefield = pv_at(namelists, i);
        if (!pv_true(bent_get_field(be, namefield))) {
            continue;
        }
        bds_pv(&acc, namefield, "BIBNAMEHASH");
        bds_pv(&acc, namefield, "NAMEHASH");
        bds_pv(&acc, namefield, "FULLHASH");
        bds_pv(&acc, namefield, "FULLHASHRAW");
    }

    /* Output extraname if there is a labelname */
    if (pv_true(lni)) {
        bds(&acc, "EXTRANAME");
    }

    if (pv_true(bcfg_getblxoption(NULL, K("labelalpha"), bee, key))) {
        bds(&acc, "LABELALPHA");
    }

    bds(&acc, "SORTINIT");
    bds(&acc, "SORTINITHASH");

    /* The labeldateparts option determines whether "extradate" is output */
    if (pv_true(bcfg_getblxoption(NULL, K("labeldateparts"), bee, key))) {
        bds(&acc, "EXTRADATE");
        PV *edscope = bent_get_field(be, K("extradatescope"));
        if (pv_true(edscope)) {
            bstr_adds(&acc, "      \\field{extradatescope}{");
            add_pv(&acc, edscope);
            bstr_adds(&acc, "}\n");
        }
        if (pv_true(bent_field_exists(be, K("labeldatesource")))) {
            bstr_adds(&acc, "      \\field{labeldatesource}{");
            add_pv(&acc, bent_get_field(be, K("labeldatesource")));
            bstr_adds(&acc, "}\n");
        }
    }

    /* labelprefix is list-specific. It is only defined if there is no shorthand */
    if (!pv_true(bent_get_field(be, K("shorthand")))) {
        bds(&acc, "LABELPREFIX");
    }

    /* The labeltitle option determines whether "extratitle" is output */
    if (pv_true(bcfg_getblxoption(NULL, K("labeltitle"), bee, key))) {
        bds(&acc, "EXTRATITLE");
    }
    /* The labeltitleyear option determines whether "extratitleyear" is output */
    if (pv_true(bcfg_getblxoption(NULL, K("labeltitleyear"), bee, key))) {
        bds(&acc, "EXTRATITLEYEAR");
    }
    /* The labelalpha option determines whether "extraalpha" is output */
    if (pv_true(bcfg_getblxoption(NULL, K("labelalpha"), bee, key))) {
        bds(&acc, "EXTRAALPHA");
    }

    if (pv_defined(bent_get_field(be, K("crossrefsource")))) {
        bstr_adds(&acc, "      \\true{crossrefsource}\n");
    }
    if (pv_defined(bent_get_field(be, K("xrefsource")))) {
        bstr_adds(&acc, "      \\true{xrefsource}\n");
    }

    bds(&acc, "SINGLETITLE");
    bds(&acc, "UNIQUETITLE");
    bds(&acc, "UNIQUEBARETITLE");
    bds(&acc, "UNIQUEWORK");
    bds(&acc, "UNIQUEPRIMARYAUTHOR");

    /* The source field for labelname */
    if (pv_true(lni)) {
        bstr_adds(&acc, "      \\field{labelnamesource}{");
        add_pv(&acc, lni);
        bstr_adds(&acc, "}\n");
    }
    /* The source field for labeltitle */
    PV *lti = bent_get_labeltitle_info(be);
    if (pv_true(lti)) {
        bstr_adds(&acc, "      \\field{labeltitlesource}{");
        add_pv(&acc, lti);
        bstr_adds(&acc, "}\n");
    }
    PV *ck = bent_get_field(be, K("clonesourcekey"));
    if (pv_true(ck)) {
        bstr_adds(&acc, "      \\field{clonesourcekey}{");
        add_pv(&acc, ck);
        bstr_adds(&acc, "}\n");
    }

    PV *fields = array_or_empty(pv_get(dmh, "fields"));
    for (size_t i = 0; i < pv_count(fields); ++i) {
        PV *field = pv_at(fields, i);
        PV *val = bent_get_field(be, field);
        /* length() catches '0' values, which we want */
        bool has_length = pv_defined(val) && pv_len(val) > 0;
        if (!pv_is_str(val) && pv_defined(val)) {
            has_length = true; /* a reference stringifies to something long */
        }
        if (!(has_length || (pv_true(bdm_field_is_nullok(dm, field)) && pv_true(bent_field_exists(be, field))))) {
            continue;
        }
        /* we skip outputting the crossref or xref when the parent is not cited; sets are a special case so always output
         * crossref/xref for them since their children will always be in the .bbl otherwise they make no sense. */
        if (!pv_eq(bee, "set")) {
            if (pv_eq(field, "crossref") && !pv_true(bsec_has_citekey(section, bent_get_field(be, K("crossref"))))) {
                continue;
            }
            if (pv_eq(field, "xref") && !pv_true(bsec_has_citekey(section, bent_get_field(be, K("xref"))))) {
                continue;
            }
        }
        add_pv(&acc, bobbl__printfield(be, field, val));
    }

    /* Date meta-information. `$d =~ s/date$//` changes the data model helpers' own array (foreach aliases it), as in
     * Biber: after the first entry its elements no longer end in "date". */
    PV *datefields = array_or_empty(pv_get(dmh, "datefields"));
    for (size_t i = 0; i < pv_count(datefields); ++i) {
        PV *d = pl_subst(pv_at(datefields, i), "date$", "", "", NULL);
        pv_set_at(datefields, i, d);

        /* Unspecified granularity */
        PV *unspec = field_with(be, d, "dateunspecified");
        if (pv_true(unspec)) {
            bstr_adds(&acc, "      \\field{");
            add_pv(&acc, d);
            bstr_adds(&acc, "dateunspecified}{");
            add_pv(&acc, unspec);
            bstr_adds(&acc, "}\n");
        }
        static const char *const flags[][2] = {
            {"datejulian", "datejulian"},           {"enddatejulian", "enddatejulian"},
            {"dateapproximate", "datecirca"},       {"enddateapproximate", "enddatecirca"},
            {"dateuncertain", "dateuncertain"},     {"enddateuncertain", "enddateuncertain"},
            {"dateunknown", "dateunknown"},         {"enddateunknown", "enddateunknown"},
        };
        for (size_t k = 0; k < sizeof flags / sizeof flags[0]; ++k) {
            if (pv_true(field_with(be, d, flags[k][0]))) {
                bstr_adds(&acc, "      \\true{");
                add_pv(&acc, d);
                bstr_adds(&acc, flags[k][1]);
                bstr_adds(&acc, "}\n");
            }
        }

        /* Output enddateera (an exists test as it could be year 0000) */
        if (pv_true(bent_field_exists(be, pl_concat(d, K("endyear"))))) {
            PV *era = field_with(be, d, "endera");
            if (pv_true(era)) {
                bstr_adds(&acc, "      \\field{");
                add_pv(&acc, d);
                bstr_adds(&acc, "enddateera}{");
                add_pv(&acc, era);
                bstr_adds(&acc, "}\n");
            }
        }
        /* Only output era for date if the field is "year" and it came from splitting a date, or any other startyear */
        if (pv_true(bent_field_exists(be, pl_concat(d, K("year"))))) {
            if (!pv_true(field_with(be, d, "datesplit"))) {
                continue;
            }
            PV *era = field_with(be, d, "era");
            if (pv_true(era)) {
                bstr_adds(&acc, "      \\field{");
                add_pv(&acc, d);
                bstr_adds(&acc, "dateera}{");
                add_pv(&acc, era);
                bstr_adds(&acc, "}\n");
            }
        }
    }

    /* XSV fields */
    PV *xsv = array_or_empty(pv_get(dmh, "xsv"));
    for (size_t i = 0; i < pv_count(xsv); ++i) {
        PV *field = pv_at(xsv, i);
        /* keywords is by default field/xsv/keyword but it is in fact output with its own special macro below */
        if (pv_eq(field, "keywords")) {
            continue;
        }
        PV *f = bent_get_field(be, field);
        if (pv_true(f)) {
            add_pv(&acc, bobbl__printfield(be, field, pl_join(",", array_or_empty(f))));
        }
    }

    /* Output nocite boolean */
    if (pv_true(bent_get_field(be, K("nocite")))) {
        bstr_adds(&acc, "      \\true{nocite}\n");
    }

    PV *ranges = array_or_empty(pv_get(dmh, "ranges"));
    for (size_t i = 0; i < pv_count(ranges); ++i) {
        PV *rfield = pv_at(ranges, i);
        PV *rf = bent_get_field(be, rfield);
        if (!pv_true(rf)) {
            continue;
        }
        /* range fields are an array ref of two-element array refs [range_start, range_end]; range_end can be empty for
         * an open-ended range or undef */
        PV *pr = pv_array();
        for (size_t k = 0; k < pv_count(rf); ++k) {
            PV *f = pv_at(rf, k);
            PV *start = pv_at(f, 0);
            PV *end = pv_at(f, 1);
            if (pv_defined(end)) {
                BStr p = {0};
                add_pv(&p, start);
                bstr_adds(&p, "\\bibrangedash");
                if (pv_true(end)) {
                    bstr_addc(&p, ' ');
                    add_pv(&p, end);
                }
                pv_push(pr, bstr_pv(&p));
            } else {
                pv_push(pr, nz(start));
            }
        }
        bstr_adds(&acc, "      \\field{");
        add_pv(&acc, rfield);
        bstr_adds(&acc, "}{");
        add_pv(&acc, pl_join("\\bibrangessep ", pr));
        bstr_adds(&acc, "}\n");
        bstr_adds(&acc, "      \\range{");
        add_pv(&acc, rfield);
        bstr_adds(&acc, "}{");
        add_pv(&acc, butil_rangelen(rf));
        bstr_adds(&acc, "}\n");
    }

    /* verbatim fields */
    PV *vfields = array_or_empty(pv_get(dmh, "vfields"));
    for (size_t i = 0; i < pv_count(vfields); ++i) {
        PV *vfield = pv_at(vfields, i);
        PV *vf = bent_get_field(be, vfield);
        if (!pv_true(vf)) {
            continue;
        }
        if (pv_eq(bdm_get_datatype(dm, vfield), "uri")) {
            bstr_adds(&acc, "      \\verb{");
            add_pv(&acc, vfield);
            bstr_adds(&acc, "raw}\n");
            bstr_adds(&acc, "      \\verb ");
            add_pv(&acc, vf);
            bstr_adds(&acc, "\n      \\endverb\n");
            /* Unicode NFC boundary (before hex encoding) */
            vf = bob_uri_as_string(pl_nfc(vf));
        }
        bstr_adds(&acc, "      \\verb{");
        add_pv(&acc, vfield);
        bstr_adds(&acc, "}\n");
        bstr_adds(&acc, "      \\verb ");
        add_pv(&acc, vf);
        bstr_adds(&acc, "\n      \\endverb\n");
    }

    /* verbatim lists */
    PV *vlists = array_or_empty(pv_get(dmh, "vlists"));
    for (size_t i = 0; i < pv_count(vlists); ++i) {
        PV *vlist = pv_at(vlists, i);
        PV *vlf = bent_get_field(be, vlist);
        if (!pv_true(vlf)) {
            continue;
        }
        if (pop_others(vlf)) {
            bstr_adds(&acc, "      \\true{more");
            add_pv(&acc, vlist);
            bstr_adds(&acc, "}\n");
        }
        size_t total = pv_count(vlf);
        bool is_uri = pv_eq(bdm_get_datatype(dm, vlist), "uri");
        /* Raw URL list - special case */
        if (is_uri) {
            bstr_adds(&acc, "      \\lverb{");
            add_pv(&acc, vlist);
            bstr_printf(&acc, "raw}{%zu}\n", total);
            for (size_t k = 0; k < pv_count(vlf); ++k) {
                bstr_adds(&acc, "      \\lverb ");
                add_pv(&acc, pv_at(vlf, k));
                bstr_adds(&acc, "\n");
            }
            bstr_adds(&acc, "      \\endlverb\n");
        }
        bstr_adds(&acc, "      \\lverb{");
        add_pv(&acc, vlist);
        bstr_printf(&acc, "}{%zu}\n", total);
        for (size_t k = 0; k < pv_count(vlf); ++k) {
            PV *f = pv_at(vlf, k);
            /* Encode URL lists: Unicode NFC boundary (before hex encoding). Biber assigns to the foreach variable, which
             * changes the entry's own list. */
            if (is_uri) {
                f = bob_uri_as_string(pl_nfc(f));
                pv_set_at(vlf, k, f);
            }
            bstr_adds(&acc, "      \\lverb ");
            add_pv(&acc, f);
            bstr_adds(&acc, "\n");
        }
        bstr_adds(&acc, "      \\endlverb\n");
    }

    PV *kw = bent_get_field(be, K("keywords"));
    if (pv_true(kw)) {
        bstr_adds(&acc, "      \\keyw{");
        add_pv(&acc, pl_join(",", array_or_empty(kw)));
        bstr_adds(&acc, "}\n");
    }

    /* Output annotations */
    output_annotations(&acc, key);

    /* Append any warnings to the entry, if any */
    PV *w = bent_get_field(be, K("warnings"));
    if (pv_true(w)) {
        for (size_t i = 0; i < pv_count(w); ++i) {
            bstr_adds(&acc, "      \\warn{\\item ");
            add_pv(&acc, pv_at(w, i));
            bstr_adds(&acc, "}\n");
        }
    }

ENDENTRY:
    bstr_adds(&acc, "    \\endentry\n");

    /* Create an index by keyname for easy retrieval */
    PV *index = vivify_hash_c(vivify_hash(vivify_hash_c(output_data(self), "ENTRIES"), secnum), "index");
    hset(index, key, bstr_pv(&acc));
}

static int compare_sortingtemplatename(const PV *a, const PV *b, void *context) {
    (void)context;
    return pl_cmp(bdl_get_sortingtemplatename((PV *)a), bdl_get_sortingtemplatename((PV *)b));
}

PV *bobbl_output(PV *self) {
    PV *data = output_data(self);
    PV *target_string = K("Target"); /* Default */
    if (pv_true(pv_get(self, "output_target_file"))) {
        target_string = pv_get(self, "output_target_file");
    }
    PV *outenc_name = bcfg_getoption(K("output_encoding"));
    OutEncoding outenc_kind = output_encoding(outenc_name);

    pl_info("bbl.pm:676", "Writing '%s' with encoding '%s'", pv_s(target_string), pv_s(outenc_name));
    if (pv_true(bcfg_getoption(K("output_safechars")))) {
        pl_info("bbl.pm:677", "Converting UTF-8 to TeX macros on output to .bbl");
    }

    BStr text = {0};
    butil_out(&text, pv_get(data, "HEAD"));

    PV *global_template = bcfg_getblxoption(NULL, K("sortingtemplatename"), NULL, NULL);
    PV *secnums = pv_keys_sorted(pv_get(data, "ENTRIES"));
    for (size_t s = 0; s < pv_count(secnums); ++s) {
        PV *secnum = pv_at(secnums, s);
        BStr line = {0};
        bstr_adds(&line, "\n\\refsection{");
        add_pv(&line, secnum);
        bstr_adds(&line, "}\n");
        butil_out(&text, bstr_pv(&line));
        PV *section = bob_get_output_section(self, secnum);

        /* This sort is cosmetic, just to order the lists in a predictable way in the .bbl but omit global sort lists so
         * that we can add them last */
        PV *lists = pv_array();
        PV *for_section = pv_array_copy(array_or_empty(bdls_get_lists_for_section(bb_datalists(bb_MASTER), secnum)));
        pv_sort(for_section, compare_sortingtemplatename, NULL);
        for (size_t i = 0; i < pv_count(for_section); ++i) {
            PV *list = pv_at(for_section, i);
            if (pl_eq(bdl_get_sortingtemplatename(list), global_template) && pv_eq(bdl_get_type(list), "entry")) {
                continue;
            }
            pv_push(lists, list);
        }
        /* biblatex requires the last list in the .bbl to be the global sort list */
        PV *attrs = pv_hash();
        pv_set(attrs, "section", secnum);
        pv_set(attrs, "type", K("entry"));
        pv_set(attrs, "sortingtemplatename", nz(global_template));
        PV *globals = array_or_empty(bdls_get_lists_by_attrs(bb_datalists(bb_MASTER), attrs));
        for (size_t i = 0; i < pv_count(globals); ++i) {
            pv_push(lists, pv_at(globals, i));
        }

        for (size_t i = 0; i < pv_count(lists); ++i) {
            PV *list = pv_at(lists, i);
            if (!pv_true(bdl_count_keys(list))) {
                continue; /* skip empty lists */
            }
            PV *listtype = bdl_get_type(list);
            PV *listname = bdl_get_name(list);
            BStr head = {0};
            bstr_adds(&head, "  \\datalist[");
            add_pv(&head, listtype);
            bstr_adds(&head, "]{");
            add_pv(&head, listname);
            bstr_adds(&head, "}\n");
            butil_out(&text, bstr_pv(&head));

            /* The order of this array is the sorted order */
            PV *keys = array_or_empty(bdl_get_keys(list));
            for (size_t k = 0; k < pv_count(keys); ++k) {
                PV *key = pv_at(keys, k);
                PV *entry = stored_entry(self, "ENTRIES", secnum, key);

                /* Instantiate any dynamic, list specific entry information */
                PV *entry_string = bdl_instantiate_entry(list, section, entry, key, NULL);

                /* If requested to convert UTF-8 to macros ... */
                if (pv_true(bcfg_getoption(K("output_safechars")))) {
                    entry_string = butil_latex_recode_output(entry_string);
                } else { /* ... or, check for encoding problems and force macros */
                    if (!pv_eq(outenc_name, "UTF-8")) {
                        /* the substitution is ASCII NUL, which is unlikely to be in the string */
                        if (encoding_fails(entry_string, outenc_kind, '\0')) {
                            entry_string = butil_latex_recode_output(entry_string);
                            biber_warn(pv_fmt("The entry '%s' has characters which cannot be encoded in '%s'. Recoding "
                                              "problematic characters into macros.",
                                              pv_s(key), pv_s(outenc_name)),
                                       NULL);
                        }
                    }
                }

                /* If requested, add a printable sorting key to the output - useful for debugging */
                if (pv_true(bcfg_getoption(K("sortdebug")))) {
                    BStr debug = {0};
                    bstr_adds(&debug, "    % sorting key for '");
                    add_pv(&debug, key);
                    bstr_adds(&debug, "':\n    % ");
                    add_pv(&debug, pv_at(bdl_get_sortdata_for_key(list, key), 0));
                    bstr_adds(&debug, "\n");
                    add_pv(&debug, entry_string);
                    entry_string = bstr_pv(&debug);
                }
                butil_out(&text, entry_string);
            }
            butil_out(&text, K("  \\enddatalist\n"));
        }

        /* Aliases. Use sort to guarantee deterministic order for things like latexmk */
        PV *alias_index = pv_get(hget(pv_get(data, "ALIAS_ENTRIES"), secnum), "index");
        PV *alias_keys = pv_keys_sorted(alias_index);
        for (size_t k = 0; k < pv_count(alias_keys); ++k) {
            butil_out(&text, hget(alias_index, pv_at(alias_keys, k)));
        }
        /* Missing keys */
        PV *missing_index = pv_get(hget(pv_get(data, "MISSING_ENTRIES"), secnum), "index");
        PV *missing_keys = pv_keys_sorted(missing_index);
        for (size_t k = 0; k < pv_count(missing_keys); ++k) {
            butil_out(&text, hget(missing_index, pv_at(missing_keys, k)));
        }
        butil_out(&text, K("\\endrefsection\n"));
    }

    butil_out(&text, pv_get(data, "TAIL"));
    PV *bytes = encode_output(&text, outenc_kind);
    bstr_free(&text);

    pl_info("bbl.pm:779", "Output to %s", pv_s(target_string));
    return bytes;
}
