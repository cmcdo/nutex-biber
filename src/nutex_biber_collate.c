/* nutex-biber, a C port of Biber 2.21 for NuTeX: Artistic License 2.0 (LICENSE), with the notices in NOTICE.
 * This file: written for nutex-biber. */
/* The collation of nutex_biber.h for other programs: Biber's collator for a sorting locale (biber_collate.c), and the letter
 * groups of an index. */
#include "nutex_biber.h"

#include "biber_collate.h"
#include "biber_const.h"
#include "biber_uni.h"
#include "biber_xalloc.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The most characters of a text that can name its group (the DUCET's contractions are three long, the locales' at most four). */
#define NB_HEADING_MAX 4

struct NbCollator {
    BColl *coll;
    uint32_t latin[26];         /* the primary weight of each of a to z when it has one alone, else 0 */
};

static size_t nb_primaries(const char *key, size_t length);
static uint32_t nb_weight(const char *key, size_t index);

static void nb_error(char *error, size_t error_size, const char *message) {
    if (error_size == 0) {
        return;
    }
    snprintf(error, error_size, "%s", message);
}

NbCollator *nutex_biber_collator_new(const char *language, char *error, size_t error_size) {
    nb_error(error, error_size, "");
    if (language == NULL) {
        nb_error(error, error_size, "no language");
        return NULL;
    }
    /* Biber: the locale of a babel or polyglossia name through %LOCALE_MAP, else the name as it is */
    const char *locale = bconst_locale_map_lookup(language);
    if (locale == NULL) {
        locale = language;
    }
    BStr err = {0};
    BColl *coll = bcoll_new(locale, 0, &err);
    if (coll == NULL) {
        nb_error(error, error_size, bstr_cstr(&err));
        bstr_free(&err);
        return NULL;
    }
    /* Biber's collate_options (level 4, variable non-ignorable; its prenormalized text is NFD), with sortupper's
     * upper_before_lower */
    const BCollOption options[] = {
        {"level", "4"},
        {"variable", "non-ignorable"},
        {"normalization", "NFD"},
        {"upper_before_lower", "1"},
    };
    if (!bcoll_change(coll, options, sizeof options / sizeof options[0], &err)) {
        nb_error(error, error_size, bstr_cstr(&err));
        bstr_free(&err);
        bcoll_free(coll);
        return NULL;
    }
    bstr_free(&err);
    NbCollator *collator = xcalloc(1, sizeof *collator);
    collator->coll = coll;
    for (int i = 0; i < 26; ++i) {
        char letter = (char)('a' + i);
        BStr key = {0};
        bcoll_sort_key(coll, &letter, 1, &key);
        const char *bytes = bstr_cstr(&key);
        if (nb_primaries(bytes, key.length) == 1) {
            collator->latin[i] = nb_weight(bytes, 0);
        }
        bstr_free(&key);
    }
    return collator;
}

void nutex_biber_collator_free(NbCollator *collator) {
    if (collator == NULL) {
        return;
    }
    bcoll_free(collator->coll);
    free(collator);
}

const char *nutex_biber_collator_locale(const NbCollator *collator) {
    return bcoll_getlocale(collator->coll);
}

char *nutex_biber_sort_key(const NbCollator *collator, const char *text, size_t length, size_t *key_length) {
    BStr key = {0};
    bcoll_sort_key(collator->coll, text, length, &key);
    *key_length = key.length;
    return bstr_take(&key);
}

int nutex_biber_key_compare(const char *a, size_t a_length, const char *b, size_t b_length) {
    return bcoll_key_compare(a, a_length, b, b_length);
}

/* The primary weights of a sort key: its 16-bit weights before the first 0 (the separator of the levels). */
static size_t nb_primaries(const char *key, size_t length) {
    size_t at = 0;
    while (at + 2 <= length) {
        if (key[at] == 0 && key[at + 1] == 0) {
            break;
        }
        at += 2;
    }
    return at / 2;
}

static uint32_t nb_weight(const char *key, size_t index) {
    uint32_t high = (uint8_t)key[2 * index];
    uint32_t low = (uint8_t)key[2 * index + 1];
    return high << 8 | low;
}

/* Whether the collation of these code points is the primary weight `group` alone. */
static bool nb_names_group(const NbCollator *collator, const uint32_t *cps, size_t count, uint32_t group) {
    if (count == 0) {
        return false;
    }
    BStr text = {0};
    for (size_t i = 0; i < count; ++i) {
        bstr_add_cp(&text, cps[i]);
    }
    BStr key = {0};
    bcoll_sort_key(collator->coll, bstr_cstr(&text), text.length, &key);
    const char *bytes = bstr_cstr(&key);
    size_t primaries = nb_primaries(bytes, key.length);
    bool names = false;
    if (primaries == 1 && nb_weight(bytes, 0) == group) {
        names = true;
    }
    bstr_free(&key);
    bstr_free(&text);
    return names;
}

/* The heading of these code points: the first in titlecase and the rest in lowercase (upper), or all in lowercase; NFC. */
static char *nb_heading(const uint32_t *cps, size_t count, bool upper) {
    BStr text = {0};
    for (size_t i = 0; i < count; ++i) {
        uint32_t cp = bu_simple_lower(cps[i]);
        if (upper && i == 0) {
            cp = bu_simple_title(cps[i]);
        }
        bstr_add_cp(&text, cp);
    }
    size_t composed_length = 0;
    char *composed = bu_nfc(bstr_cstr(&text), text.length, &composed_length);
    bstr_free(&text);
    return composed;
}

bool nutex_biber_letter_group(const NbCollator *collator, const char *text, size_t length, bool upper, uint32_t *group,
                              char **heading) {
    *group = 0;
    if (heading != NULL) {
        *heading = NULL;
    }
    if (length == 0) {
        return false;
    }
    size_t first_at = 0;
    uint32_t first = bu_decode(text, length, &first_at);
    if (!bu_is_letter(first)) {
        return false;
    }
    BStr key = {0};
    bcoll_sort_key(collator->coll, text, length, &key);
    const char *bytes = bstr_cstr(&key);
    if (nb_primaries(bytes, key.length) == 0) {
        bstr_free(&key);
        return false;
    }
    uint32_t primary = nb_weight(bytes, 0);
    bstr_free(&key);
    *group = primary;
    if (heading == NULL) {
        return true;
    }
    /* the first of a to z whose weight is the group's alone (É is under E, and Swedish w under v) */
    for (int i = 0; i < 26; ++i) {
        if (collator->latin[i] == primary) {
            uint32_t letter = (uint32_t)('a' + i);
            *heading = nb_heading(&letter, 1, upper);
            return true;
        }
    }
    /* the first characters of the text, decomposed */
    size_t nfd_length = 0;
    char *nfd = bu_nfd(text, length, &nfd_length);
    uint32_t cps[NB_HEADING_MAX];
    size_t count = 0;
    size_t at = 0;
    while (at < nfd_length && count < NB_HEADING_MAX) {
        cps[count] = bu_decode(nfd, nfd_length, &at);
        count += 1;
    }
    free(nfd);
    /* the longest prefix that is the group's weight alone: without its accents first (Greek Ά is under Α), then as written
     * (Swedish Ä, Czech ch) */
    for (size_t n = count; n > 0; --n) {
        uint32_t bare[NB_HEADING_MAX];
        size_t bare_count = 0;
        for (size_t i = 0; i < n; ++i) {
            if (!bu_is_mark(cps[i])) {
                bare[bare_count] = cps[i];
                bare_count += 1;
            }
        }
        if (nb_names_group(collator, bare, bare_count, primary)) {
            *heading = nb_heading(bare, bare_count, upper);
            return true;
        }
        if (bare_count != n && nb_names_group(collator, cps, n, primary)) {
            *heading = nb_heading(cps, n, upper);
            return true;
        }
    }
    /* else the first letter with its accents */
    size_t own = 1;
    while (own < count && bu_is_mark(cps[own])) {
        own += 1;
    }
    *heading = nb_heading(cps, own, upper);
    return true;
}
