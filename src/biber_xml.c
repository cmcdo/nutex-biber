/* nutex-biber, a C port of Biber 2.21 for NuTeX: Artistic License 2.0 (LICENSE), with the notices in NOTICE.
 * This file: written for nutex-biber (the tree XML::LibXML::Simple gives Biber 2.21 for its control file). */
/* A small strict XML reader for NuTeX's Biber (biber_xml.h).
 *
 * It reads XML 1.0 as biblatex writes a control file: an optional declaration, comments and processing instructions, one root
 * element with attributes, character and entity references (the five predefined ones and numeric ones), CDATA sections. A
 * document type declaration is refused (a control file has none, and entities declared in one are not worth the risk).
 * Everything else that is not well-formed is an error with the line, as libxml2 would refuse it. Nesting is bounded. */
#include "biber_xml.h"
#include "biber_str.h"

#include <stdio.h>
#include <string.h>

enum { MAX_DEPTH = 200 };

typedef struct {
    const char *s;
    size_t n;
    size_t i;
    char *error;
    size_t error_size;
    bool failed;
    bool build;                         /* make the tree (false: only check) */
    bool (*force_array)(const char *name);
} Reader;

static size_t line_of(const Reader *r) {
    size_t line = 1;
    for (size_t k = 0; k < r->i && k < r->n; ++k) {
        if (r->s[k] == '\n') {
            line += 1;
        }
    }
    return line;
}

static bool fail(Reader *r, const char *what) {
    if (!r->failed) {
        snprintf(r->error, r->error_size, "line %zu: %s", line_of(r), what);
        r->failed = true;
    }
    return false;
}

static bool at(const Reader *r, const char *text) {
    size_t m = strlen(text);
    return r->n - r->i >= m && memcmp(r->s + r->i, text, m) == 0;
}

static bool is_space(char c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}

static void skip_space(Reader *r) {
    while (r->i < r->n && is_space(r->s[r->i])) {
        r->i += 1;
    }
}

static bool is_name_start(unsigned char c) {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_' || c == ':' || c >= 0x80;
}

static bool is_name_char(unsigned char c) {
    return is_name_start(c) || (c >= '0' && c <= '9') || c == '-' || c == '.';
}

/* A name; its bytes are s[*start, *start + *length). */
static bool read_name(Reader *r, size_t *start, size_t *length) {
    if (r->i >= r->n || !is_name_start((unsigned char)r->s[r->i])) {
        return fail(r, "a name was expected");
    }
    *start = r->i;
    while (r->i < r->n && is_name_char((unsigned char)r->s[r->i])) {
        r->i += 1;
    }
    *length = r->i - *start;
    return true;
}

/* Comments, processing instructions and white space between markup outside the root element. */
static bool skip_misc(Reader *r) {
    for (;;) {
        skip_space(r);
        if (at(r, "<!--")) {
            const char *end = NULL;
            for (size_t k = r->i + 4; k + 2 < r->n; ++k) {
                if (r->s[k] == '-' && r->s[k + 1] == '-' && r->s[k + 2] == '>') {
                    end = r->s + k;
                    break;
                }
            }
            if (end == NULL) {
                return fail(r, "a comment is not closed");
            }
            r->i = (size_t)(end - r->s) + 3;
            continue;
        }
        if (at(r, "<?")) {
            const char *end = NULL;
            for (size_t k = r->i + 2; k + 1 < r->n; ++k) {
                if (r->s[k] == '?' && r->s[k + 1] == '>') {
                    end = r->s + k;
                    break;
                }
            }
            if (end == NULL) {
                return fail(r, "a processing instruction is not closed");
            }
            r->i = (size_t)(end - r->s) + 2;
            continue;
        }
        if (at(r, "<!DOCTYPE")) {
            return fail(r, "a document type declaration (not supported in a control file)");
        }
        return true;
    }
}

/* A reference after '&': appends its character to out. */
static bool read_reference(Reader *r, BStr *out) {
    r->i += 1;
    size_t start = r->i;
    while (r->i < r->n && r->s[r->i] != ';' && r->i - start < 16) {
        r->i += 1;
    }
    if (r->i >= r->n || r->s[r->i] != ';') {
        return fail(r, "a reference is not ended by ';'");
    }
    size_t length = r->i - start;
    const char *name = r->s + start;
    r->i += 1;
    if (length == 2 && memcmp(name, "lt", 2) == 0) {
        bstr_addc(out, '<');
        return true;
    }
    if (length == 2 && memcmp(name, "gt", 2) == 0) {
        bstr_addc(out, '>');
        return true;
    }
    if (length == 3 && memcmp(name, "amp", 3) == 0) {
        bstr_addc(out, '&');
        return true;
    }
    if (length == 4 && memcmp(name, "quot", 4) == 0) {
        bstr_addc(out, '"');
        return true;
    }
    if (length == 4 && memcmp(name, "apos", 4) == 0) {
        bstr_addc(out, '\'');
        return true;
    }
    if (length >= 2 && name[0] == '#') {
        uint32_t value = 0;
        size_t k = 1;
        int base = 10;
        if (name[1] == 'x') {
            base = 16;
            k = 2;
        }
        if (k >= length) {
            return fail(r, "an empty character reference");
        }
        for (; k < length; ++k) {
            char c = name[k];
            uint32_t digit = 0;
            if (c >= '0' && c <= '9') {
                digit = (uint32_t)(c - '0');
            } else if (base == 16 && c >= 'a' && c <= 'f') {
                digit = (uint32_t)(c - 'a' + 10);
            } else if (base == 16 && c >= 'A' && c <= 'F') {
                digit = (uint32_t)(c - 'A' + 10);
            } else {
                return fail(r, "a bad character reference");
            }
            value = value * (uint32_t)base + digit;
            if (value > 0x10FFFF) {
                return fail(r, "a character reference beyond U+10FFFF");
            }
        }
        if (value == 0 || (value >= 0xD800 && value <= 0xDFFF)) {
            return fail(r, "a character reference to a character XML does not allow");
        }
        bstr_add_cp(out, value);
        return true;
    }
    return fail(r, "a reference to an undeclared entity");
}

/* XMLin's _add_kv. */
static void add_kv(Reader *r, PV *data, const char *key, size_t key_length, PV *value) {
    PV *old = pv_getn(data, key, key_length);
    if (pv_defined(old)) {
        if (pv_is_array(old)) {
            pv_push(old, value);
            return;
        }
        PV *both = pv_array();
        pv_push(both, old);
        pv_push(both, value);
        pv_setn(data, key, key_length, both);
        return;
    }
    if (pv_is_array(value)) {
        /* (push @{$d->{$k}}, $v: an array holding the array) */
        PV *holder = pv_array();
        pv_push(holder, value);
        pv_setn(data, key, key_length, holder);
        return;
    }
    char *name = pv_strndup(key, key_length);
    if (r->force_array != NULL && r->force_array(name)) {
        PV *holder = pv_array();
        pv_push(holder, value);
        pv_setn(data, key, key_length, holder);
        return;
    }
    pv_setn(data, key, key_length, value);
}

/* The local name of a qualified name (NsStrip), except that namespace declarations keep theirs. */
static void local_name(const char *name, size_t length, bool attribute, size_t *start, size_t *local_length) {
    *start = 0;
    *local_length = length;
    if (attribute && length >= 5 && memcmp(name, "xmlns", 5) == 0 && (length == 5 || name[5] == ':')) {
        return;
    }
    for (size_t k = 0; k < length; ++k) {
        if (name[k] == ':') {
            *start = k + 1;
            *local_length = length - k - 1;
        }
    }
}

static bool read_element(Reader *r, int depth, PV **out);

/* The content of an element up to its end tag, whose name must be `name`. */
static bool read_content(Reader *r, int depth, const char *name, size_t name_length, PV *data, size_t *elements, BStr *text,
                         bool *has_text) {
    for (;;) {
        if (r->i >= r->n) {
            return fail(r, "the document ends inside an element");
        }
        char c = r->s[r->i];
        if (c == '<') {
            if (at(r, "</")) {
                r->i += 2;
                size_t start = 0;
                size_t length = 0;
                if (!read_name(r, &start, &length)) {
                    return false;
                }
                if (length != name_length || memcmp(r->s + start, name, length) != 0) {
                    return fail(r, "an end tag does not match its start tag");
                }
                skip_space(r);
                if (r->i >= r->n || r->s[r->i] != '>') {
                    return fail(r, "an end tag is not closed");
                }
                r->i += 1;
                return true;
            }
            if (at(r, "<!--")) {
                size_t k = r->i + 4;
                bool closed = false;
                for (; k + 2 < r->n; ++k) {
                    if (r->s[k] == '-' && r->s[k + 1] == '-') {
                        if (r->s[k + 2] != '>') {
                            return fail(r, "'--' inside a comment");
                        }
                        closed = true;
                        break;
                    }
                }
                if (!closed) {
                    return fail(r, "a comment is not closed");
                }
                r->i = k + 3;
                continue;
            }
            if (at(r, "<![CDATA[")) {
                size_t k = r->i + 9;
                bool closed = false;
                for (; k + 2 < r->n; ++k) {
                    if (r->s[k] == ']' && r->s[k + 1] == ']' && r->s[k + 2] == '>') {
                        closed = true;
                        break;
                    }
                }
                if (!closed) {
                    return fail(r, "a CDATA section is not closed");
                }
                bstr_add(text, r->s + r->i + 9, k - (r->i + 9));
                *has_text = true;
                r->i = k + 3;
                continue;
            }
            if (at(r, "<?")) {
                size_t k = r->i + 2;
                bool closed = false;
                for (; k + 1 < r->n; ++k) {
                    if (r->s[k] == '?' && r->s[k + 1] == '>') {
                        closed = true;
                        break;
                    }
                }
                if (!closed) {
                    return fail(r, "a processing instruction is not closed");
                }
                r->i = k + 2;
                continue;
            }
            if (at(r, "<!")) {
                return fail(r, "markup that is not allowed in content");
            }
            size_t child_start = r->i + 1;
            PV *child = NULL;
            if (!read_element(r, depth + 1, &child)) {
                return false;
            }
            *elements += 1;
            if (r->build) {
                size_t name_end = child_start;
                while (name_end < r->n && is_name_char((unsigned char)r->s[name_end])) {
                    name_end += 1;
                }
                size_t local_start = 0;
                size_t local_length = 0;
                local_name(r->s + child_start, name_end - child_start, false, &local_start, &local_length);
                add_kv(r, data, r->s + child_start + local_start, local_length, child);
            }
            continue;
        }
        if (c == '&') {
            if (!read_reference(r, text)) {
                return false;
            }
            *has_text = true;
            continue;
        }
        if (c == ']' && at(r, "]]>")) {
            return fail(r, "']]>' in content");
        }
        size_t start = r->i;
        while (r->i < r->n && r->s[r->i] != '<' && r->s[r->i] != '&') {
            if (r->s[r->i] == ']' && at(r, "]]>")) {
                break;
            }
            r->i += 1;
        }
        bstr_add(text, r->s + start, r->i - start);
        *has_text = true;
    }
}

static bool read_element(Reader *r, int depth, PV **out) {
    if (depth > MAX_DEPTH) {
        return fail(r, "elements nested too deeply");
    }
    if (r->i >= r->n || r->s[r->i] != '<') {
        return fail(r, "an element was expected");
    }
    r->i += 1;
    size_t name_start = 0;
    size_t name_length = 0;
    if (!read_name(r, &name_start, &name_length)) {
        return false;
    }
    PV *data = NULL;
    if (r->build) {
        data = pv_hash();
    }
    size_t attributes = 0;
    /* attribute names seen, to refuse duplicates */
    size_t seen_starts[256];
    size_t seen_lengths[256];
    for (;;) {
        size_t before = r->i;
        skip_space(r);
        if (r->i >= r->n) {
            return fail(r, "the document ends inside a start tag");
        }
        if (r->s[r->i] == '>' || at(r, "/>")) {
            break;
        }
        if (r->i == before) {
            return fail(r, "attributes must be separated by white space");
        }
        size_t a_start = 0;
        size_t a_length = 0;
        if (!read_name(r, &a_start, &a_length)) {
            return false;
        }
        for (size_t k = 0; k < attributes && k < 256; ++k) {
            if (seen_lengths[k] == a_length && memcmp(r->s + seen_starts[k], r->s + a_start, a_length) == 0) {
                return fail(r, "an attribute is given twice");
            }
        }
        if (attributes >= 256) {
            return fail(r, "too many attributes on one element");
        }
        seen_starts[attributes] = a_start;
        seen_lengths[attributes] = a_length;
        attributes += 1;
        skip_space(r);
        if (r->i >= r->n || r->s[r->i] != '=') {
            return fail(r, "an attribute without '='");
        }
        r->i += 1;
        skip_space(r);
        if (r->i >= r->n || (r->s[r->i] != '"' && r->s[r->i] != '\'')) {
            return fail(r, "an attribute value is not quoted");
        }
        char quote = r->s[r->i];
        r->i += 1;
        BStr value = {0};
        for (;;) {
            if (r->i >= r->n) {
                bstr_free(&value);
                return fail(r, "an attribute value is not closed");
            }
            char c = r->s[r->i];
            if (c == quote) {
                r->i += 1;
                break;
            }
            if (c == '<') {
                bstr_free(&value);
                return fail(r, "'<' in an attribute value");
            }
            if (c == '&') {
                if (!read_reference(r, &value)) {
                    bstr_free(&value);
                    return false;
                }
                continue;
            }
            /* attribute value normalisation: white space characters become spaces */
            if (c == '\t' || c == '\n' || c == '\r') {
                bstr_addc(&value, ' ');
            } else {
                bstr_addc(&value, c);
            }
            r->i += 1;
        }
        if (r->build) {
            size_t local_start = 0;
            size_t local_length = 0;
            local_name(r->s + a_start, a_length, true, &local_start, &local_length);
            add_kv(r, data, r->s + a_start + local_start, local_length, pv_strn(bstr_cstr(&value), value.length));
        }
        bstr_free(&value);
    }
    size_t attribute_keys = pv_keys_count(data);
    size_t elements = 0;
    BStr text = {0};
    bool has_text = false;
    if (at(r, "/>")) {
        r->i += 2;
    } else {
        r->i += 1;
        if (!read_content(r, depth, r->s + name_start, name_length, data, &elements, &text, &has_text)) {
            bstr_free(&text);
            return false;
        }
    }
    if (r->build) {
        PV *text_value = NULL;
        if (has_text) {
            text_value = pv_strn(bstr_cstr(&text), text.length);
        }
        if (attribute_keys + elements == 0 && has_text) {
            PV *only = pv_hash();
            pv_set(only, "content", text_value);
            *out = only;
        } else {
            if (has_text && elements == 0) {
                pv_set(data, "content", text_value);
            }
            *out = data;
        }
    }
    bstr_free(&text);
    return true;
}

static bool read_document(Reader *r, PV **out) {
    if (r->n >= 3 && (unsigned char)r->s[0] == 0xEF && (unsigned char)r->s[1] == 0xBB && (unsigned char)r->s[2] == 0xBF) {
        r->i = 3;
    }
    if (!skip_misc(r)) {
        return false;
    }
    if (r->i >= r->n || r->s[r->i] != '<') {
        return fail(r, "no root element");
    }
    if (!read_element(r, 0, out)) {
        return false;
    }
    if (!skip_misc(r)) {
        return false;
    }
    if (r->i != r->n) {
        return fail(r, "content after the root element");
    }
    return true;
}

PV *bxml_simple(const char *text, size_t length, bool (*force_array)(const char *name), char *error, size_t error_size) {
    Reader r = {text, length, 0, error, error_size, false, true, force_array};
    PV *root = NULL;
    if (!read_document(&r, &root)) {
        return NULL;
    }
    return root;
}

bool bxml_well_formed(const char *text, size_t length, char *error, size_t error_size) {
    Reader r = {text, length, 0, error, error_size, false, false, NULL};
    PV *root = NULL;
    return read_document(&r, &root);
}
