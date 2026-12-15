/* nutex-biber, a C port of Biber 2.21 for NuTeX: Artistic License 2.0 (LICENSE), with the notices in NOTICE.
 * This file: written for nutex-biber (Perl's values as Biber 2.21 uses them). */
/* Perl-like values for NuTeX's Biber (biber*.c).
 *
 * Biber is a Perl program whose state is nested hashes and arrays of strings: its control file arrives as the tree that
 * XML::LibXML::Simple makes, its options are scalars, arrays and hashes, and an entry is a hash of fields. NuTeX's Biber is a
 * close port, so it keeps that shape: a PV is undef, a string, an array or a hash (a pointer is kept for the few objects of
 * C types that sit inside such trees). Numbers are strings, as they mostly are in Perl; pv_num reads one as Perl would.
 *
 * Every PV, and every byte they hold, comes from one arena that lives for one run of Biber (pv_arena_begin .. pv_arena_end),
 * so nothing is freed on its own. Hashes keep their keys in insertion order: where Biber iterates over a Perl hash, whose order
 * is random, the port sorts or says why the order does not matter. */
#ifndef NUTEX_TEX_BIBER_PV_H
#define NUTEX_TEX_BIBER_PV_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
    PV_UNDEF,
    PV_STR,
    PV_ARRAY,
    PV_HASH,
    PV_PTR
} PVKind;

typedef struct PV PV;

typedef struct {
    const char *key;
    size_t key_length;
    PV *value;
} PVPair;

struct PV {
    PVKind kind;
    union {
        struct {
            const char *bytes;   /* NUL-terminated */
            size_t length;
        } str;
        struct {
            PV **items;
            size_t count;
            size_t capacity;
        } array;
        struct {
            PVPair *pairs;       /* in insertion order */
            size_t count;
            size_t capacity;
            uint32_t *slots;     /* open addressing: index+1 into pairs, 0 empty */
            size_t slot_count;   /* a power of two */
            const char *blessed; /* the class of a blessed hash (an object), else NULL */
        } hash;
        struct {
            void *pointer;
            int type;            /* the caller's tag */
        } ptr;
    } u;
};

/* The arena. Runs do not nest. */
void pv_arena_begin(void);
void pv_arena_end(void);
void *pv_alloc(size_t size);
char *pv_strndup(const char *s, size_t n);
char *pv_strdup(const char *s);
char *pv_sprintf(const char *format, ...) __attribute__((format(printf, 1, 2)));

/* Scalars. */
PV *pv_undef(void);
PV *pv_str(const char *s);
PV *pv_strn(const char *s, size_t n);
PV *pv_int(long long n);
PV *pv_fmt(const char *format, ...) __attribute__((format(printf, 1, 2)));
PV *pv_ptr(void *pointer, int type);
bool pv_defined(const PV *v);
bool pv_true(const PV *v);            /* Perl's truth: undef, "" and "0" are false; an array or hash is true */
const char *pv_s(const PV *v);        /* the string ("" for undef and non-strings) */
size_t pv_len(const PV *v);           /* its length in bytes */
double pv_num(const PV *v);           /* Perl's numeric value of a string: leading number, else 0 */
long long pv_iv(const PV *v);         /* the same, truncated toward zero */
bool pv_looks_like_number(const PV *v);
bool pv_eq(const PV *v, const char *s);     /* string equality with a C string (undef is "") */
bool pv_is_str(const PV *v);
bool pv_is_array(const PV *v);
bool pv_is_hash(const PV *v);
void *pv_pointer(const PV *v, int type);    /* the pointer when v is a PV_PTR of that type, else NULL */

/* Arrays. */
PV *pv_array(void);
void pv_push(PV *array, PV *value);
void pv_unshift(PV *array, PV *value);
PV *pv_pop(PV *array);
PV *pv_shift(PV *array);
size_t pv_count(const PV *array);           /* 0 for anything that is not an array */
PV *pv_at(const PV *array, size_t i);       /* undef when out of range or not an array */
PV *pv_last(const PV *array);
void pv_set_at(PV *array, size_t i, PV *value);   /* grows with undef as Perl does */
void pv_splice_remove(PV *array, size_t i);
PV *pv_array_copy(const PV *array);         /* a shallow copy */
/* A stable merge sort (Perl's sort is a stable merge sort) with a comparison returning <0, 0, >0. */
void pv_sort(PV *array, int (*compare)(const PV *a, const PV *b, void *context), void *context);
int pv_cmp_str(const PV *a, const PV *b, void *context);   /* Perl's cmp: bytewise (code point order in UTF-8) */
int pv_cmp_num(const PV *a, const PV *b, void *context);   /* Perl's <=> */
bool pv_array_has_str(const PV *array, const char *s);
PV *pv_split_str(const char *s, size_t n, char separator);  /* split on one byte, keeping empty fields but not trailing ones */
char *pv_join(const PV *array, const char *separator);

/* Hashes. */
PV *pv_hash(void);
PV *pv_get(const PV *hash, const char *key);              /* undef when absent or not a hash */
PV *pv_getn(const PV *hash, const char *key, size_t key_length);
bool pv_exists(const PV *hash, const char *key);
bool pv_existsn(const PV *hash, const char *key, size_t key_length);
void pv_set(PV *hash, const char *key, PV *value);
void pv_setn(PV *hash, const char *key, size_t key_length, PV *value);
void pv_delete(PV *hash, const char *key);
size_t pv_keys_count(const PV *hash);
const char *pv_key_at(const PV *hash, size_t i);
PV *pv_value_at(const PV *hash, size_t i);
PV *pv_keys(const PV *hash);                 /* an array of the keys in insertion order */
PV *pv_keys_sorted(const PV *hash);          /* sorted with Perl's cmp */
PV *pv_hash_copy(const PV *hash);            /* a shallow copy */
PV *pv_deep_copy(const PV *value);           /* Storable's dclone */

/* Objects: a Perl object is a blessed hash. pv_ref is Perl's ref(): "" for a string or undef, "ARRAY", "HASH", or the class. */
PV *pv_bless(PV *hash, const char *class_name);   /* class_name must be a string literal or live for the process */
const char *pv_ref(const PV *v);
bool pv_isa(const PV *v, const char *class_name);  /* blessed into exactly that class */

/* K("literal"): a string PV for a C string literal, made once and kept for the life of the process (outside the arena), so that
 * it can be passed and stored anywhere. Only for string literals: the cache is keyed by the literal's address. */
PV *K(const char *literal);

/* A path through nested hashes, autovivifying hashes as Perl does on assignment: pv_vivify(h, "a", "b", NULL) is $h->{a}{b}
 * made a hash when absent. */
PV *pv_vivify(PV *hash, ...);

#endif
