/* nutex-biber, a C port of Biber 2.21 for NuTeX: Artistic License 2.0 (LICENSE), with the notices in NOTICE.
 * This file: written for nutex-biber (Perl's values as Biber 2.21 uses them). */
/* Perl-like values for NuTeX's Biber: the arena, scalars, arrays and hashes (biber_pv.h). */
#include "biber_pv.h"
#include "biber_xalloc.h"

#include <ctype.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- the arena ---- */

typedef struct Chunk {
    struct Chunk *next;
    size_t size;
    size_t used;
    max_align_t data[];
} Chunk;

static Chunk *arena_head = NULL;
static bool arena_open = false;
static const size_t CHUNK_BYTES = 1u << 20;

void pv_arena_begin(void) {
    if (arena_open) {
        fputs("NuTeX: Biber's arena opened twice\n", stderr);
        exit(2);
    }
    arena_open = true;
}

void pv_arena_end(void) {
    Chunk *c = arena_head;
    while (c != NULL) {
        Chunk *next = c->next;
        free(c);
        c = next;
    }
    arena_head = NULL;
    arena_open = false;
}

void *pv_alloc(size_t size) {
    if (!arena_open) {
        fputs("NuTeX: Biber's arena used outside a run\n", stderr);
        exit(2);
    }
    size_t align = sizeof(max_align_t);
    size_t rounded = (size + align - 1) / align * align;
    if (rounded == 0) {
        rounded = align;
    }
    if (arena_head == NULL || arena_head->size - arena_head->used < rounded) {
        size_t size_bytes = CHUNK_BYTES;
        if (rounded > size_bytes / 4) {
            /* a big block gets a chunk of its own, put behind the current one so that the current one keeps being filled */
            Chunk *own = xmalloc(sizeof(Chunk) + rounded);
            own->size = rounded;
            own->used = rounded;
            if (arena_head == NULL) {
                own->next = NULL;
                arena_head = own;
            } else {
                own->next = arena_head->next;
                arena_head->next = own;
            }
            memset(own->data, 0, rounded);
            return own->data;
        }
        Chunk *c = xmalloc(sizeof(Chunk) + size_bytes);
        c->size = size_bytes;
        c->used = 0;
        c->next = arena_head;
        arena_head = c;
    }
    void *p = (char *)arena_head->data + arena_head->used;
    arena_head->used += rounded;
    memset(p, 0, rounded);
    return p;
}

char *pv_strndup(const char *s, size_t n) {
    char *p = pv_alloc(n + 1);
    if (n > 0) {
        memcpy(p, s, n);
    }
    p[n] = 0;
    return p;
}

char *pv_strdup(const char *s) {
    return pv_strndup(s, strlen(s));
}

static char *vformat(const char *format, va_list args, size_t *length_out) {
    va_list again;
    va_copy(again, args);
    int n = vsnprintf(NULL, 0, format, args);
    if (n < 0) {
        va_end(again);
        fputs("NuTeX: Biber: bad format\n", stderr);
        exit(2);
    }
    char *p = pv_alloc((size_t)n + 1);
    int written = vsnprintf(p, (size_t)n + 1, format, again);
    va_end(again);
    if (written != n) {
        fputs("NuTeX: Biber: a formatted string changed length\n", stderr);
        exit(2);
    }
    *length_out = (size_t)n;
    return p;
}

char *pv_sprintf(const char *format, ...) {
    va_list args;
    va_start(args, format);
    size_t length = 0;
    char *p = vformat(format, args, &length);
    va_end(args);
    return p;
}

/* ---- scalars ---- */

static PV undef_value = {PV_UNDEF, {{NULL, 0}}};

PV *pv_undef(void) {
    return &undef_value;
}

static PV *new_value(PVKind kind) {
    PV *v = pv_alloc(sizeof *v);
    v->kind = kind;
    return v;
}

PV *pv_strn(const char *s, size_t n) {
    PV *v = new_value(PV_STR);
    v->u.str.bytes = pv_strndup(s, n);
    v->u.str.length = n;
    return v;
}

PV *pv_str(const char *s) {
    return pv_strn(s, strlen(s));
}

PV *pv_int(long long n) {
    char buffer[32];
    int length = snprintf(buffer, sizeof buffer, "%lld", n);
    return pv_strn(buffer, (size_t)length);
}

PV *pv_fmt(const char *format, ...) {
    va_list args;
    va_start(args, format);
    size_t length = 0;
    char *p = vformat(format, args, &length);
    va_end(args);
    PV *v = new_value(PV_STR);
    v->u.str.bytes = p;
    v->u.str.length = length;
    return v;
}

PV *pv_ptr(void *pointer, int type) {
    PV *v = new_value(PV_PTR);
    v->u.ptr.pointer = pointer;
    v->u.ptr.type = type;
    return v;
}

bool pv_defined(const PV *v) {
    return v != NULL && v->kind != PV_UNDEF;
}

bool pv_true(const PV *v) {
    if (v == NULL) {
        return false;
    }
    switch (v->kind) {
    case PV_UNDEF:
        return false;
    case PV_STR:
        if (v->u.str.length == 0) {
            return false;
        }
        if (v->u.str.length == 1 && v->u.str.bytes[0] == '0') {
            return false;
        }
        return true;
    case PV_ARRAY:
        return true;
    case PV_HASH:
        return true;
    case PV_PTR:
        return true;
    }
    return false;
}

const char *pv_s(const PV *v) {
    if (v == NULL || v->kind != PV_STR) {
        return "";
    }
    return v->u.str.bytes;
}

size_t pv_len(const PV *v) {
    if (v == NULL || v->kind != PV_STR) {
        return 0;
    }
    return v->u.str.length;
}

bool pv_is_str(const PV *v) {
    return v != NULL && v->kind == PV_STR;
}

bool pv_is_array(const PV *v) {
    return v != NULL && v->kind == PV_ARRAY;
}

bool pv_is_hash(const PV *v) {
    return v != NULL && v->kind == PV_HASH;
}

void *pv_pointer(const PV *v, int type) {
    if (v == NULL || v->kind != PV_PTR || v->u.ptr.type != type) {
        return NULL;
    }
    return v->u.ptr.pointer;
}

/* The length of the number at the start of s (after leading white space), as Perl's grok_number takes it: an optional sign,
 * digits with an optional fraction, an optional exponent; or "Inf"/"NaN" spellings, which Biber never meets and which are
 * taken as not a number here. */
static size_t number_prefix(const char *s, size_t n, size_t *start_out) {
    size_t i = 0;
    while (i < n && (s[i] == ' ' || s[i] == '\t' || s[i] == '\n' || s[i] == '\r' || s[i] == '\f' || s[i] == '\v')) {
        i += 1;
    }
    *start_out = i;
    size_t j = i;
    if (j < n && (s[j] == '+' || s[j] == '-')) {
        j += 1;
    }
    size_t digits = 0;
    while (j < n && isdigit((unsigned char)s[j])) {
        j += 1;
        digits += 1;
    }
    if (j < n && s[j] == '.') {
        size_t k = j + 1;
        size_t fraction = 0;
        while (k < n && isdigit((unsigned char)s[k])) {
            k += 1;
            fraction += 1;
        }
        if (digits + fraction > 0) {
            j = k;
            digits += fraction;
        }
    }
    if (digits == 0) {
        return 0;
    }
    if (j < n && (s[j] == 'e' || s[j] == 'E')) {
        size_t k = j + 1;
        if (k < n && (s[k] == '+' || s[k] == '-')) {
            k += 1;
        }
        size_t exponent = 0;
        while (k < n && isdigit((unsigned char)s[k])) {
            k += 1;
            exponent += 1;
        }
        if (exponent > 0) {
            j = k;
        }
    }
    return j - i;
}

double pv_num(const PV *v) {
    if (v == NULL || v->kind != PV_STR) {
        return 0;
    }
    size_t start = 0;
    size_t length = number_prefix(v->u.str.bytes, v->u.str.length, &start);
    if (length == 0) {
        return 0;
    }
    char buffer[128];
    if (length >= sizeof buffer) {
        length = sizeof buffer - 1;
    }
    memcpy(buffer, v->u.str.bytes + start, length);
    buffer[length] = 0;
    return strtod(buffer, NULL);
}

long long pv_iv(const PV *v) {
    double d = pv_num(v);
    if (d >= 9.2e18) {
        return INT64_MAX;
    }
    if (d <= -9.2e18) {
        return INT64_MIN;
    }
    return (long long)d;
}

/* Scalar::Util's looks_like_number on a string: leading white space allowed, trailing white space allowed (Perl 5.38 allows
 * trailing white space too), the whole rest a number. */
bool pv_looks_like_number(const PV *v) {
    if (v == NULL || v->kind != PV_STR) {
        return false;
    }
    const char *s = v->u.str.bytes;
    size_t n = v->u.str.length;
    size_t start = 0;
    size_t length = number_prefix(s, n, &start);
    if (length == 0) {
        return false;
    }
    size_t i = start + length;
    while (i < n && (s[i] == ' ' || s[i] == '\t' || s[i] == '\n' || s[i] == '\r' || s[i] == '\f' || s[i] == '\v')) {
        i += 1;
    }
    return i == n;
}

bool pv_eq(const PV *v, const char *s) {
    size_t n = strlen(s);
    if (pv_len(v) != n) {
        return false;
    }
    return memcmp(pv_s(v), s, n) == 0;
}

/* ---- arrays ---- */

PV *pv_array(void) {
    return new_value(PV_ARRAY);
}

static void array_reserve(PV *a, size_t need) {
    if (need <= a->u.array.capacity) {
        return;
    }
    size_t capacity = a->u.array.capacity * 2;
    if (capacity < 4) {
        capacity = 4;
    }
    while (capacity < need) {
        capacity *= 2;
    }
    PV **items = pv_alloc(capacity * sizeof *items);
    if (a->u.array.count > 0) {
        memcpy(items, a->u.array.items, a->u.array.count * sizeof *items);
    }
    a->u.array.items = items;
    a->u.array.capacity = capacity;
}

static void need_array(const PV *a, const char *what) {
    if (a == NULL || a->kind != PV_ARRAY) {
        fprintf(stderr, "NuTeX: Biber: %s on something that is not an array\n", what);
        exit(2);
    }
}

void pv_push(PV *array, PV *value) {
    need_array(array, "push");
    array_reserve(array, array->u.array.count + 1);
    array->u.array.items[array->u.array.count] = value;
    array->u.array.count += 1;
}

void pv_unshift(PV *array, PV *value) {
    need_array(array, "unshift");
    array_reserve(array, array->u.array.count + 1);
    if (array->u.array.count > 0) {
        memmove(array->u.array.items + 1, array->u.array.items, array->u.array.count * sizeof(PV *));
    }
    array->u.array.items[0] = value;
    array->u.array.count += 1;
}

PV *pv_pop(PV *array) {
    need_array(array, "pop");
    if (array->u.array.count == 0) {
        return pv_undef();
    }
    array->u.array.count -= 1;
    return array->u.array.items[array->u.array.count];
}

PV *pv_shift(PV *array) {
    need_array(array, "shift");
    if (array->u.array.count == 0) {
        return pv_undef();
    }
    PV *first = array->u.array.items[0];
    array->u.array.count -= 1;
    if (array->u.array.count > 0) {
        memmove(array->u.array.items, array->u.array.items + 1, array->u.array.count * sizeof(PV *));
    }
    return first;
}

size_t pv_count(const PV *array) {
    if (array == NULL || array->kind != PV_ARRAY) {
        return 0;
    }
    return array->u.array.count;
}

PV *pv_at(const PV *array, size_t i) {
    if (array == NULL || array->kind != PV_ARRAY || i >= array->u.array.count) {
        return pv_undef();
    }
    PV *v = array->u.array.items[i];
    if (v == NULL) {
        return pv_undef();
    }
    return v;
}

PV *pv_last(const PV *array) {
    size_t n = pv_count(array);
    if (n == 0) {
        return pv_undef();
    }
    return pv_at(array, n - 1);
}

void pv_set_at(PV *array, size_t i, PV *value) {
    need_array(array, "an element assignment");
    if (i >= array->u.array.count) {
        array_reserve(array, i + 1);
        for (size_t k = array->u.array.count; k < i; ++k) {
            array->u.array.items[k] = pv_undef();
        }
        array->u.array.count = i + 1;
    }
    array->u.array.items[i] = value;
}

void pv_splice_remove(PV *array, size_t i) {
    need_array(array, "splice");
    if (i >= array->u.array.count) {
        return;
    }
    size_t after = array->u.array.count - i - 1;
    if (after > 0) {
        memmove(array->u.array.items + i, array->u.array.items + i + 1, after * sizeof(PV *));
    }
    array->u.array.count -= 1;
}

PV *pv_array_copy(const PV *array) {
    PV *copy = pv_array();
    size_t n = pv_count(array);
    array_reserve(copy, n);
    for (size_t i = 0; i < n; ++i) {
        copy->u.array.items[i] = pv_at(array, i);
    }
    copy->u.array.count = n;
    return copy;
}

typedef struct {
    int (*compare)(const PV *a, const PV *b, void *context);
    void *context;
} SortSpec;

static void merge_sort(PV **items, PV **scratch, size_t n, const SortSpec *spec) {
    if (n < 2) {
        return;
    }
    size_t half = n / 2;
    merge_sort(items, scratch, half, spec);
    merge_sort(items + half, scratch, n - half, spec);
    size_t i = 0;
    size_t j = half;
    size_t k = 0;
    while (i < half && j < n) {
        if (spec->compare(items[j], items[i], spec->context) < 0) {
            scratch[k] = items[j];
            j += 1;
        } else {
            scratch[k] = items[i];
            i += 1;
        }
        k += 1;
    }
    while (i < half) {
        scratch[k] = items[i];
        i += 1;
        k += 1;
    }
    while (j < n) {
        scratch[k] = items[j];
        j += 1;
        k += 1;
    }
    memcpy(items, scratch, n * sizeof *items);
}

void pv_sort(PV *array, int (*compare)(const PV *a, const PV *b, void *context), void *context) {
    need_array(array, "sort");
    size_t n = array->u.array.count;
    if (n < 2) {
        return;
    }
    PV **scratch = xmalloc(n * sizeof *scratch);
    SortSpec spec = {compare, context};
    merge_sort(array->u.array.items, scratch, n, &spec);
    free(scratch);
}

int pv_cmp_str(const PV *a, const PV *b, void *context) {
    (void)context;
    size_t na = pv_len(a);
    size_t nb = pv_len(b);
    size_t n = na;
    if (nb < n) {
        n = nb;
    }
    int c = 0;
    if (n > 0) {
        c = memcmp(pv_s(a), pv_s(b), n);
    }
    if (c != 0) {
        return c;
    }
    if (na < nb) {
        return -1;
    }
    if (na > nb) {
        return 1;
    }
    return 0;
}

int pv_cmp_num(const PV *a, const PV *b, void *context) {
    (void)context;
    double x = pv_num(a);
    double y = pv_num(b);
    if (x < y) {
        return -1;
    }
    if (x > y) {
        return 1;
    }
    return 0;
}

bool pv_array_has_str(const PV *array, const char *s) {
    size_t n = pv_count(array);
    for (size_t i = 0; i < n; ++i) {
        PV *v = pv_at(array, i);
        if (pv_is_str(v) && pv_eq(v, s)) {
            return true;
        }
    }
    return false;
}

PV *pv_split_str(const char *s, size_t n, char separator) {
    PV *out = pv_array();
    size_t start = 0;
    for (size_t i = 0; i <= n; ++i) {
        if (i == n || s[i] == separator) {
            pv_push(out, pv_strn(s + start, i - start));
            start = i + 1;
        }
    }
    /* Perl's split drops trailing empty fields */
    while (pv_count(out) > 0 && pv_len(pv_last(out)) == 0) {
        pv_pop(out);
    }
    return out;
}

char *pv_join(const PV *array, const char *separator) {
    size_t n = pv_count(array);
    size_t separator_length = strlen(separator);
    size_t total = 0;
    for (size_t i = 0; i < n; ++i) {
        total += pv_len(pv_at(array, i));
        if (i > 0) {
            total += separator_length;
        }
    }
    char *out = pv_alloc(total + 1);
    size_t at = 0;
    for (size_t i = 0; i < n; ++i) {
        if (i > 0) {
            memcpy(out + at, separator, separator_length);
            at += separator_length;
        }
        PV *v = pv_at(array, i);
        size_t length = pv_len(v);
        if (length > 0) {
            memcpy(out + at, pv_s(v), length);
        }
        at += length;
    }
    out[at] = 0;
    return out;
}

/* ---- hashes ---- */

PV *pv_hash(void) {
    return new_value(PV_HASH);
}

static uint64_t hash_bytes(const char *s, size_t n) {
    uint64_t h = 1469598103934665603ull;
    for (size_t i = 0; i < n; ++i) {
        h ^= (uint8_t)s[i];
        h *= 1099511628211ull;
    }
    return h;
}

static void rebuild_slots(PV *h, size_t slot_count) {
    uint32_t *slots = pv_alloc(slot_count * sizeof *slots);
    for (size_t i = 0; i < h->u.hash.count; ++i) {
        const PVPair *pair = &h->u.hash.pairs[i];
        size_t mask = slot_count - 1;
        size_t at = (size_t)hash_bytes(pair->key, pair->key_length) & mask;
        while (slots[at] != 0) {
            at = (at + 1) & mask;
        }
        slots[at] = (uint32_t)(i + 1);
    }
    h->u.hash.slots = slots;
    h->u.hash.slot_count = slot_count;
}

/* The index of key in pairs, or -1. */
static long find_pair(const PV *h, const char *key, size_t key_length) {
    if (h == NULL || h->kind != PV_HASH || h->u.hash.slot_count == 0) {
        return -1;
    }
    size_t mask = h->u.hash.slot_count - 1;
    size_t at = (size_t)hash_bytes(key, key_length) & mask;
    while (h->u.hash.slots[at] != 0) {
        size_t index = h->u.hash.slots[at] - 1;
        const PVPair *pair = &h->u.hash.pairs[index];
        if (pair->key_length == key_length && memcmp(pair->key, key, key_length) == 0) {
            return (long)index;
        }
        at = (at + 1) & mask;
    }
    return -1;
}

PV *pv_getn(const PV *hash, const char *key, size_t key_length) {
    long i = find_pair(hash, key, key_length);
    if (i < 0) {
        return pv_undef();
    }
    PV *v = hash->u.hash.pairs[i].value;
    if (v == NULL) {
        return pv_undef();
    }
    return v;
}

PV *pv_get(const PV *hash, const char *key) {
    return pv_getn(hash, key, strlen(key));
}

bool pv_existsn(const PV *hash, const char *key, size_t key_length) {
    return find_pair(hash, key, key_length) >= 0;
}

bool pv_exists(const PV *hash, const char *key) {
    return pv_existsn(hash, key, strlen(key));
}

void pv_setn(PV *hash, const char *key, size_t key_length, PV *value) {
    if (hash == NULL || hash->kind != PV_HASH) {
        fputs("NuTeX: Biber: a key set on something that is not a hash\n", stderr);
        exit(2);
    }
    long i = find_pair(hash, key, key_length);
    if (i >= 0) {
        hash->u.hash.pairs[i].value = value;
        return;
    }
    if (hash->u.hash.count == hash->u.hash.capacity) {
        size_t capacity = hash->u.hash.capacity * 2;
        if (capacity < 4) {
            capacity = 4;
        }
        PVPair *pairs = pv_alloc(capacity * sizeof *pairs);
        if (hash->u.hash.count > 0) {
            memcpy(pairs, hash->u.hash.pairs, hash->u.hash.count * sizeof *pairs);
        }
        hash->u.hash.pairs = pairs;
        hash->u.hash.capacity = capacity;
    }
    PVPair *pair = &hash->u.hash.pairs[hash->u.hash.count];
    pair->key = pv_strndup(key, key_length);
    pair->key_length = key_length;
    pair->value = value;
    hash->u.hash.count += 1;
    if (hash->u.hash.count * 2 > hash->u.hash.slot_count) {
        size_t slot_count = hash->u.hash.slot_count * 2;
        if (slot_count < 8) {
            slot_count = 8;
        }
        rebuild_slots(hash, slot_count);
        return;
    }
    size_t mask = hash->u.hash.slot_count - 1;
    size_t at = (size_t)hash_bytes(key, key_length) & mask;
    while (hash->u.hash.slots[at] != 0) {
        at = (at + 1) & mask;
    }
    hash->u.hash.slots[at] = (uint32_t)hash->u.hash.count;
}

void pv_set(PV *hash, const char *key, PV *value) {
    pv_setn(hash, key, strlen(key), value);
}

void pv_delete(PV *hash, const char *key) {
    long i = find_pair(hash, key, strlen(key));
    if (i < 0) {
        return;
    }
    size_t after = hash->u.hash.count - (size_t)i - 1;
    if (after > 0) {
        memmove(hash->u.hash.pairs + i, hash->u.hash.pairs + i + 1, after * sizeof(PVPair));
    }
    hash->u.hash.count -= 1;
    rebuild_slots(hash, hash->u.hash.slot_count);
}

size_t pv_keys_count(const PV *hash) {
    if (hash == NULL || hash->kind != PV_HASH) {
        return 0;
    }
    return hash->u.hash.count;
}

const char *pv_key_at(const PV *hash, size_t i) {
    if (i >= pv_keys_count(hash)) {
        return "";
    }
    return hash->u.hash.pairs[i].key;
}

PV *pv_value_at(const PV *hash, size_t i) {
    if (i >= pv_keys_count(hash)) {
        return pv_undef();
    }
    PV *v = hash->u.hash.pairs[i].value;
    if (v == NULL) {
        return pv_undef();
    }
    return v;
}

PV *pv_keys(const PV *hash) {
    PV *keys = pv_array();
    size_t n = pv_keys_count(hash);
    for (size_t i = 0; i < n; ++i) {
        pv_push(keys, pv_strn(hash->u.hash.pairs[i].key, hash->u.hash.pairs[i].key_length));
    }
    return keys;
}

PV *pv_keys_sorted(const PV *hash) {
    PV *keys = pv_keys(hash);
    pv_sort(keys, pv_cmp_str, NULL);
    return keys;
}

PV *pv_hash_copy(const PV *hash) {
    PV *copy = pv_hash();
    size_t n = pv_keys_count(hash);
    for (size_t i = 0; i < n; ++i) {
        pv_setn(copy, hash->u.hash.pairs[i].key, hash->u.hash.pairs[i].key_length, pv_value_at(hash, i));
    }
    if (pv_is_hash(hash)) {
        copy->u.hash.blessed = hash->u.hash.blessed;
    }
    return copy;
}

static PV *deep_copy(const PV *value, int depth) {
    if (depth > 256) {
        fputs("NuTeX: Biber: a structure nested too deeply to copy\n", stderr);
        exit(2);
    }
    if (value == NULL) {
        return pv_undef();
    }
    switch (value->kind) {
    case PV_UNDEF:
        return pv_undef();
    case PV_STR:
        return pv_strn(value->u.str.bytes, value->u.str.length);
    case PV_ARRAY: {
        PV *copy = pv_array();
        for (size_t i = 0; i < value->u.array.count; ++i) {
            pv_push(copy, deep_copy(pv_at(value, i), depth + 1));
        }
        return copy;
    }
    case PV_HASH: {
        PV *copy = pv_hash();
        for (size_t i = 0; i < value->u.hash.count; ++i) {
            pv_setn(copy, value->u.hash.pairs[i].key, value->u.hash.pairs[i].key_length,
                    deep_copy(pv_value_at(value, i), depth + 1));
        }
        copy->u.hash.blessed = value->u.hash.blessed;
        return copy;
    }
    case PV_PTR:
        return pv_ptr(value->u.ptr.pointer, value->u.ptr.type);
    }
    return pv_undef();
}

PV *pv_deep_copy(const PV *value) {
    return deep_copy(value, 0);
}

PV *pv_vivify(PV *hash, ...) {
    va_list args;
    va_start(args, hash);
    PV *at = hash;
    for (const char *key = va_arg(args, const char *); key != NULL; key = va_arg(args, const char *)) {
        PV *next = pv_get(at, key);
        if (!pv_is_hash(next)) {
            next = pv_hash();
            pv_set(at, key, next);
        }
        at = next;
    }
    va_end(args);
    return at;
}

/* ---- objects ---- */

PV *pv_bless(PV *hash, const char *class_name) {
    if (hash == NULL || hash->kind != PV_HASH) {
        fputs("NuTeX: Biber: bless of something that is not a hash\n", stderr);
        exit(2);
    }
    hash->u.hash.blessed = class_name;
    return hash;
}

const char *pv_ref(const PV *v) {
    if (v == NULL) {
        return "";
    }
    switch (v->kind) {
    case PV_UNDEF:
        return "";
    case PV_STR:
        return "";
    case PV_ARRAY:
        return "ARRAY";
    case PV_HASH:
        if (v->u.hash.blessed != NULL) {
            return v->u.hash.blessed;
        }
        return "HASH";
    case PV_PTR:
        return "SCALAR";
    }
    return "";
}

bool pv_isa(const PV *v, const char *class_name) {
    if (v == NULL || v->kind != PV_HASH || v->u.hash.blessed == NULL) {
        return false;
    }
    return strcmp(v->u.hash.blessed, class_name) == 0;
}

/* ---- K(): literals kept for the process ---- */

typedef struct {
    const char *literal;
    PV *value;
} LiteralSlot;

static LiteralSlot *literal_slots = NULL;
static size_t literal_slot_count = 0;    /* a power of two, or 0 */
static size_t literal_count = 0;

static size_t literal_hash(const char *p) {
    uintptr_t x = (uintptr_t)p;
    x ^= x >> 17;
    x *= 0x9E3779B97F4A7C15ull;
    x ^= x >> 29;
    return (size_t)x;
}

static void literal_insert(LiteralSlot *slots, size_t slot_count, const char *literal, PV *value) {
    size_t mask = slot_count - 1;
    size_t at = literal_hash(literal) & mask;
    while (slots[at].literal != NULL) {
        at = (at + 1) & mask;
    }
    slots[at].literal = literal;
    slots[at].value = value;
}

PV *K(const char *literal) {
    if (literal_slot_count > 0) {
        size_t mask = literal_slot_count - 1;
        size_t at = literal_hash(literal) & mask;
        while (literal_slots[at].literal != NULL) {
            if (literal_slots[at].literal == literal) {
                return literal_slots[at].value;
            }
            at = (at + 1) & mask;
        }
    }
    if ((literal_count + 1) * 2 > literal_slot_count) {
        size_t slot_count = literal_slot_count * 2;
        if (slot_count < 256) {
            slot_count = 256;
        }
        LiteralSlot *slots = xcalloc(slot_count, sizeof *slots);
        for (size_t i = 0; i < literal_slot_count; ++i) {
            if (literal_slots[i].literal != NULL) {
                literal_insert(slots, slot_count, literal_slots[i].literal, literal_slots[i].value);
            }
        }
        free(literal_slots);
        literal_slots = slots;
        literal_slot_count = slot_count;
    }
    PV *v = xmalloc(sizeof *v);
    v->kind = PV_STR;
    v->u.str.bytes = literal;
    v->u.str.length = strlen(literal);
    literal_insert(literal_slots, literal_slot_count, literal, v);
    literal_count += 1;
    return v;
}
