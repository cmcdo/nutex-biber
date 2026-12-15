/* nutex-biber, a C port of Biber 2.21 for NuTeX: Artistic License 2.0 (LICENSE), with the notices in NOTICE.
 * Ported from Biber 2.21's lib/Biber/Annotation.pm. */
/* Biber::Annotation (Biber/Annotation.pm) over PVs: see biber_annot.h.
 *
 * The package is under `no autovivification`: reads (get_*, exists, keys) never make hashes; only the stores and push do. */
#include "biber_core.h"

#include <stdarg.h>
#include <string.h>

PV *bann_ANN;

void bann_init_globals(void) {
    bann_ANN = pv_hash();
}

/* $h->{k1}{k2}... as an rvalue (no autovivification): undef when a level is missing. The keys end with NULL. */
static PV *path_get(PV *h, ...) {
    va_list ap;
    va_start(ap, h);
    PV *v = h;
    PV *k = va_arg(ap, PV *);
    while (k != NULL) {
        if (!pv_is_hash(v)) {
            v = pv_undef();
        } else {
            v = pv_getn(v, pv_s(k), pv_len(k));
        }
        k = va_arg(ap, PV *);
    }
    va_end(ap);
    return v;
}

/* $h->{k1}{k2}... as an lvalue: the hash at the end of the path, made where missing. The keys end with NULL. */
static PV *path_viv(PV *h, ...) {
    va_list ap;
    va_start(ap, h);
    PV *v = h;
    PV *k = va_arg(ap, PV *);
    while (k != NULL) {
        PV *next = pv_getn(v, pv_s(k), pv_len(k));
        if (!pv_is_hash(next)) {
            next = pv_hash();
            pv_setn(v, pv_s(k), pv_len(k), next);
        }
        v = next;
        k = va_arg(ap, PV *);
    }
    va_end(ap);
    return v;
}

static void hset(PV *h, PV *k, PV *v) {
    pv_setn(h, pv_s(k), pv_len(k), v);
}

static bool hexists(PV *h, PV *k) {
    if (!pv_is_hash(h)) {
        return false;
    }
    return pv_existsn(h, pv_s(k), pv_len(k));
}

static PV *default_name(PV *name) {
    if (!pv_true(name)) {
        return K("default");
    }
    return name;
}

static PV *sorted_keys(PV *h) {
    if (!pv_is_hash(h)) {
        return pv_array();
    }
    PV *keys = pv_keys(h);
    pv_sort(keys, pv_cmp_str, NULL);
    return keys;
}

/* unless (first {fc($_) eq fc($name)} $ANN->{names}{$key}{$field}->@*) { push ..., $name }: `first` returns the element,
 * so a name equal to "0" is never found and is pushed again. */
static void add_name(PV *key, PV *field, PV *name) {
    PV *fname = pl_fc(name);
    PV *names = path_get(bann_ANN, K("names"), key, field, NULL);
    for (size_t i = 0; i < pv_count(names); ++i) {
        PV *n = pv_at(names, i);
        if (pl_eq(pl_fc(n), fname)) {
            if (pv_true(n)) {
                return;
            }
            break;
        }
    }
    PV *byfield = path_viv(bann_ANN, K("names"), key, NULL);
    PV *list = pv_getn(byfield, pv_s(field), pv_len(field));
    if (!pv_is_array(list)) {
        list = pv_array();
        hset(byfield, field, list);
    }
    pv_push(list, name);
}

void bann_set_annotation(PV *scope, PV *key, PV *field, PV *name, PV *value, PV *literal, PV *count, PV *part) {
    if (pv_eq(scope, "field")) {
        PV *a = path_viv(bann_ANN, K("field"), key, field, name, NULL);
        pv_set(a, "value", value);
        pv_set(a, "literal", literal); /* Record if this annotation is a literal */
    } else if (pv_eq(scope, "item")) {
        PV *a = path_viv(bann_ANN, K("item"), key, field, name, count, NULL);
        pv_set(a, "value", value);
        pv_set(a, "literal", literal);
    } else if (pv_eq(scope, "part")) {
        PV *a = path_viv(bann_ANN, K("part"), key, field, name, count, part, NULL);
        pv_set(a, "value", value);
        pv_set(a, "literal", literal);
    }
    hset(path_viv(bann_ANN, K("fields"), key, NULL), field, K("1"));
    add_name(key, field, name);
}

/* foreach my $type (('field', 'item', 'part')) { foreach my $f (keys $ANN->{$type}{$targetkey}->%*) { fields = 1 } } */
static void mark_fields(PV *targetkey) {
    static const char *const types[] = {"field", "item", "part"};
    for (size_t t = 0; t < 3; ++t) {
        PV *byfield = path_get(bann_ANN, K(types[t]), targetkey, NULL);
        if (!pv_is_hash(byfield)) {
            continue;
        }
        for (size_t i = 0; i < pv_keys_count(byfield); ++i) {
            PV *f = pv_str(pv_key_at(byfield, i));
            hset(path_viv(bann_ANN, K("fields"), targetkey, NULL), f, K("1"));
        }
    }
}

/* The item or part annotations of one source item, copied to the target item, with their names */
static void inherit_items(const char *scope, PV *sourcekey, PV *targetkey, PV *sourcefield, PV *targetfield,
                          PV *sourceitem, PV *targetitem) {
    PV *bysource = path_get(bann_ANN, K(scope), sourcekey, sourcefield, NULL);
    if (!hexists(path_get(bann_ANN, K(scope), sourcekey, NULL), sourcefield)) {
        return;
    }
    if (!pv_is_hash(bysource)) {
        return;
    }
    /* Perl: hash order (keys of the source's names); here insertion order */
    for (size_t i = 0; i < pv_keys_count(bysource); ++i) {
        PV *name = pv_str(pv_key_at(bysource, i));
        add_name(targetkey, targetfield, name);
        PV *byitem = pv_value_at(bysource, i);
        if (hexists(byitem, sourceitem)) {
            PV *copy = pv_deep_copy(pv_getn(byitem, pv_s(sourceitem), pv_len(sourceitem)));
            hset(path_viv(bann_ANN, K(scope), targetkey, targetfield, name, NULL), targetitem, copy);
        }
    }
}

void bann_inherit_annotations(PV *sourcekey, PV *targetkey, PV *sourcefield, PV *targetfield, PV *sourceitem,
                              PV *targetitem) {
    if (!pv_true(sourceitem)) { /* -not $sourceitem is not $sourceitem */
        static const char *const scopes[] = {"field", "item", "part"};
        for (size_t s = 0; s < 3; ++s) {
            PV *bykey = path_get(bann_ANN, K(scopes[s]), sourcekey, NULL);
            if (hexists(bykey, sourcefield)) {
                PV *copy = pv_deep_copy(pv_getn(bykey, pv_s(sourcefield), pv_len(sourcefield)));
                hset(path_viv(bann_ANN, K(scopes[s]), targetkey, NULL), targetfield, copy);
            }
        }
    } else {
        inherit_items("item", sourcekey, targetkey, sourcefield, targetfield, sourceitem, targetitem);
        inherit_items("part", sourcekey, targetkey, sourcefield, targetfield, sourceitem, targetitem);
    }
    mark_fields(targetkey);
}

void bann_copy_annotations(PV *sourcekey, PV *targetkey) {
    static const char *const scopes[] = {"field", "item", "part", "names"};
    for (size_t s = 0; s < 4; ++s) {
        PV *byscope = pv_get(bann_ANN, scopes[s]);
        if (hexists(byscope, sourcekey)) {
            PV *copy = pv_deep_copy(pv_getn(byscope, pv_s(sourcekey), pv_len(sourcekey)));
            hset(byscope, targetkey, copy);
        }
    }
    mark_fields(targetkey);
}

PV *bann_get_annotation_names(PV *key, PV *field) {
    PV *names = path_get(bann_ANN, K("names"), key, field, NULL);
    if (!pv_is_array(names)) {
        return pv_array();
    }
    return pv_array_copy(names);
}

PV *bann_get_annotations(PV *scope, PV *key, PV *field) {
    return sorted_keys(path_get(bann_ANN, scope, key, field, NULL));
}

/* The {value} or {literal} of an annotation */
static PV *annotation_slot(PV *scope, PV *key, PV *field, PV *name, PV *count, PV *part, const char *slot) {
    name = default_name(name);
    if (pv_eq(scope, "field")) {
        return path_get(bann_ANN, K("field"), key, field, name, K(slot), NULL);
    }
    if (pv_eq(scope, "item")) {
        return path_get(bann_ANN, K("item"), key, field, name, count, K(slot), NULL);
    }
    if (pv_eq(scope, "part")) {
        return path_get(bann_ANN, K("part"), key, field, name, count, part, K(slot), NULL);
    }
    return pv_undef();
}

PV *bann_get_annotation(PV *scope, PV *key, PV *field, PV *name, PV *count, PV *part) {
    return annotation_slot(scope, key, field, name, count, part, "value");
}

PV *bann_is_literal_annotation(PV *scope, PV *key, PV *field, PV *name, PV *count, PV *part) {
    return annotation_slot(scope, key, field, name, count, part, "literal");
}

PV *bann_is_annotated_field(PV *key, PV *field) {
    return path_get(bann_ANN, K("fields"), key, field, NULL);
}

PV *bann_get_field_annotation(PV *key, PV *field, PV *name) {
    return path_get(bann_ANN, K("field"), key, field, default_name(name), K("value"), NULL);
}

PV *bann_get_annotated_fields(PV *scope, PV *key) {
    return sorted_keys(path_get(bann_ANN, scope, key, NULL));
}

PV *bann_get_annotated_items(PV *scope, PV *key, PV *field, PV *name) {
    return sorted_keys(path_get(bann_ANN, scope, key, field, default_name(name), NULL));
}

PV *bann_get_annotated_parts(PV *scope, PV *key, PV *field, PV *name, PV *count) {
    return sorted_keys(path_get(bann_ANN, scope, key, field, default_name(name), count, NULL));
}
