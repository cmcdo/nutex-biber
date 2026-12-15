/* nutex-biber, a C port of Biber 2.21 for NuTeX: Artistic License 2.0 (LICENSE), with the notices in NOTICE.
 * Ported from Business::ISBN 3.009 and Business::ISBN::Data 20240209.001 (brian d foy). */
/* A port of Business::ISBN 3.009 (Business/ISBN.pm, ISBN10.pm, ISBN13.pm) as Biber 2.21 bundles it, with the range data
 * of Business::ISBN::Data 20240209.001 (src/biber_isbntab.c). See biber_isbn.h. */
#include "biber_isbn.h"

#include <string.h>

#include "biber_xalloc.h"

/* Perl's `lt`/`gt` on strings of ASCII digits: byte order, a proper prefix sorting first. */
static int perl_string_compare(const char *a, size_t a_len, const char *b, size_t b_len) {
    size_t common = a_len;
    if (b_len < common) {
        common = b_len;
    }
    for (size_t i = 0; i < common; i++) {
        unsigned char ca = (unsigned char)a[i];
        unsigned char cb = (unsigned char)b[i];
        if (ca < cb) {
            return -1;
        }
        if (ca > cb) {
            return 1;
        }
    }
    if (a_len < b_len) {
        return -1;
    }
    if (a_len > b_len) {
        return 1;
    }
    return 0;
}

/* Business::ISBN::_group_data: $group_data{$prefix}{$code}, where the prefix is the object's for an ISBN-13 and '978'
 * for an ISBN-10. NULL where Perl gives undef. */
static const BIsbnGroup *group_data(const BIsbn *isbn, const char *code, size_t code_len) {
    const char *prefix = "978";
    if (isbn->type == BISBN_TYPE_ISBN13) {
        if (!isbn->has_prefix || isbn->prefix_len != 3) {
            return NULL;
        }
        if (memcmp(isbn->isbn, "979", 3) == 0) {
            prefix = "979";
        }
    }
    size_t low = 0;
    size_t high = bisbn_group_count;
    while (low < high) {
        size_t middle = low + (high - low) / 2;
        const BIsbnGroup *group = &bisbn_groups[middle];
        int order = strcmp(group->prefix, prefix);
        if (order == 0) {
            order = perl_string_compare(group->code, strlen(group->code), code, code_len);
        }
        if (order == 0) {
            return group;
        }
        if (order < 0) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }
    return NULL;
}

/* _checksum of Business::ISBN10 and Business::ISBN13: the check character the first 9 or 12 digits call for. */
static char compute_checksum(const BIsbn *isbn) {
    if (isbn->type == BISBN_TYPE_ISBN10) {
        unsigned sum = 0;
        for (unsigned i = 0; i < 9; i++) {
            unsigned digit = (unsigned)(isbn->isbn[i] - '0');
            sum += (10 - i) * digit;
        }
        unsigned check = (11 - (sum % 11)) % 11;
        if (check == 10) {
            return 'X';
        }
        return (char)('0' + check);
    }
    unsigned sum = 0;
    for (unsigned i = 0; i < 12; i += 2) {
        sum += (unsigned)(isbn->isbn[i] - '0');
        sum += 3 * (unsigned)(isbn->isbn[i + 1] - '0');
    }
    /* ( 10 * ( int( $sum / 10 ) + 1 ) - $sum ) % 10 */
    unsigned check = (10 * (sum / 10 + 1) - sum) % 10;
    return (char)('0' + check);
}

/* is_valid_checksum: GOOD_ISBN when the stored check character is the right one. An undefined checksum compares as ''
 * (under `no warnings 'uninitialized'`), which is never right. */
static BIsbnStatus valid_checksum(const BIsbn *isbn) {
    if (!isbn->has_checksum) {
        return BISBN_BAD_CHECKSUM;
    }
    if (isbn->checksum == compute_checksum(isbn)) {
        return BISBN_GOOD_ISBN;
    }
    return BISBN_BAD_CHECKSUM;
}

/* _parse_prefix: '' for an ISBN-10; for an ISBN-13, 978 or 979 when the ISBN is that and 10 more characters. */
static bool parse_prefix(BIsbn *isbn) {
    if (isbn->type == BISBN_TYPE_ISBN10) {
        isbn->has_prefix = true;
        isbn->prefix_len = 0;
        return true;
    }
    if (isbn->isbn[0] != '9' || isbn->isbn[1] != '7') {
        return false;
    }
    if (isbn->isbn[2] != '8' && isbn->isbn[2] != '9') {
        return false;
    }
    isbn->has_prefix = true;
    isbn->prefix_len = 3;
    return true;
}

/* _parse_group_code: the shortest code of 1 .. MAX_COUNTRY_CODE_LENGTH characters after the prefix that is a group. */
static bool parse_group_code(BIsbn *isbn) {
    const char *start = isbn->isbn + isbn->prefix_len;
    size_t available = isbn->isbn_len - isbn->prefix_len;
    for (size_t length = 1; length <= bisbn_max_group_code_length; length++) {
        /* substr past the end gives what is there; the ISBN is always long enough, but stay inside it */
        size_t trial_len = length;
        if (trial_len > available) {
            trial_len = available;
        }
        if (group_data(isbn, start, trial_len) != NULL) {
            isbn->has_group = true;
            isbn->group_len = trial_len;
            return true;
        }
    }
    return false;
}

/* _parse_publisher_code: the first range (lower, upper) for which the characters after the group code, as many as
 * lower has, are between them as strings. Only the characters before the last two (one article digit and the check
 * character) are looked at: _max_publisher_code_length is _max_length - prefix - group - 2. */
static bool parse_publisher_code(BIsbn *isbn) {
    const BIsbnGroup *group = group_data(isbn, isbn->isbn + isbn->prefix_len, isbn->group_len);
    if (group == NULL) {
        return false;
    }
    size_t max_length = 10;
    if (isbn->type == BISBN_TYPE_ISBN13) {
        max_length = 13;
    }
    size_t head = isbn->prefix_len + isbn->group_len;
    if (max_length < head + 2) {
        return false;
    }
    const char *longest = isbn->isbn + head;
    size_t longest_len = max_length - head - 2;
    for (unsigned pair = 0; pair < group->pair_count; pair++) {
        size_t index = (size_t)group->first_bound + 2 * (size_t)pair;
        if (index + 1 >= bisbn_range_bound_count) {
            return false;
        }
        const char *lower = bisbn_range_bounds[index];
        const char *upper = bisbn_range_bounds[index + 1];
        size_t trial_len = strlen(lower);
        if (trial_len > longest_len) {
            trial_len = longest_len;
        }
        /* `ge` and `le` on strings, so a trial shorter than lower (when lower is longer than what is left) can match */
        if (perl_string_compare(longest, trial_len, lower, strlen(lower)) >= 0
            && perl_string_compare(longest, trial_len, upper, strlen(upper)) <= 0) {
            isbn->has_publisher = true;
            isbn->publisher_len = trial_len;
            return true;
        }
    }
    return false;
}

/* _parse_isbn: prefix, group code, publisher code, article code and checksum in turn, stopping with the error code of
 * the first that fails; then the checksum's verdict. The article code (all but the last character after the publisher
 * code) and the checksum (the last character) cannot fail. */
static void parse_isbn(BIsbn *isbn) {
    if (!parse_prefix(isbn)) {
        isbn->status = BISBN_INVALID_PREFIX;
        return;
    }
    if (!parse_group_code(isbn)) {
        isbn->status = BISBN_INVALID_GROUP_CODE;
        return;
    }
    if (!parse_publisher_code(isbn)) {
        isbn->status = BISBN_INVALID_PUBLISHER_CODE;
        return;
    }
    size_t head = isbn->prefix_len + isbn->group_len + isbn->publisher_len;
    isbn->has_article = true;
    isbn->article_len = isbn->isbn_len - head - 1;
    isbn->has_checksum = true;
    isbn->checksum = isbn->isbn[isbn->isbn_len - 1];
    isbn->status = valid_checksum(isbn);
}

/* new on what _common_format left (10 or 13 characters, all digits but perhaps the last, which may be X). */
static void new_from_common(const char *common, size_t common_len, BIsbn *out) {
    memset(out, 0, sizeof(*out));
    if (common_len == 10) {
        out->type = BISBN_TYPE_ISBN10;
    } else {
        out->type = BISBN_TYPE_ISBN13;
    }
    memcpy(out->isbn, common, common_len);
    out->isbn[common_len] = '\0';
    out->isbn_len = common_len;
    /* _init */
    out->status = BISBN_INVALID_GROUP_CODE;
    parse_isbn(out);
}

/* _common_format: `uc`, then s/[^0-9X]//g, then the whole must be (\d\d\d)?\d{9}[0-9X]. No character uppercases to an
 * ASCII digit or X except x, and every byte of a non-ASCII UTF-8 character is 0x80 or more, so working on bytes gives
 * what Perl gives on the characters: Unicode digits and everything else go. */
static bool common_format(const char *input, size_t input_len, char *common, size_t *common_len) {
    size_t kept = 0;
    for (size_t i = 0; i < input_len; i++) {
        char c = input[i];
        if (c == 'x') {
            c = 'X';
        }
        if ((c >= '0' && c <= '9') || c == 'X') {
            if (kept == BISBN_MAX_CHARS) {
                return false;
            }
            common[kept] = c;
            kept++;
        }
    }
    if (kept != 10 && kept != 13) {
        return false;
    }
    for (size_t i = 0; i + 1 < kept; i++) {
        if (common[i] < '0' || common[i] > '9') {
            return false;
        }
    }
    *common_len = kept;
    return true;
}

bool bisbn_new(const char *input, size_t input_len, BIsbn *out) {
    if (out == NULL) {
        return false;
    }
    if (input == NULL && input_len != 0) {
        return false;
    }
    char common[BISBN_MAX_CHARS];
    size_t common_len = 0;
    if (!common_format(input, input_len, common, &common_len)) {
        return false;
    }
    new_from_common(common, common_len, out);
    return true;
}

bool bisbn_is_valid(const BIsbn *isbn) {
    return isbn->status == BISBN_GOOD_ISBN;
}

BIsbnStatus bisbn_status(const BIsbn *isbn) {
    return isbn->status;
}

/* fix_checksum: put the right check character in, then _check_validity. */
static void fix_checksum(BIsbn *isbn) {
    char checksum = compute_checksum(isbn);
    isbn->isbn[isbn->isbn_len - 1] = checksum;
    isbn->has_checksum = true;
    isbn->checksum = checksum;
    if (valid_checksum(isbn) == BISBN_GOOD_ISBN && isbn->has_group && isbn->has_publisher && isbn->has_prefix) {
        isbn->status = BISBN_GOOD_ISBN;
        return;
    }
    /* the order of _check_validity's assignments: the last that applies wins */
    if (!isbn->has_publisher) {
        isbn->status = BISBN_INVALID_PUBLISHER_CODE;
    }
    if (!isbn->has_group) {
        isbn->status = BISBN_INVALID_GROUP_CODE;
    }
    if (!isbn->has_prefix) {
        isbn->status = BISBN_INVALID_PREFIX;
    }
}

/* Business::ISBN->new on a string this module made, then fix_checksum. */
static bool new_fixed(const char *text, size_t text_len, BIsbn *out) {
    if (!bisbn_new(text, text_len, out)) {
        return false;
    }
    fix_checksum(out);
    return true;
}

bool bisbn_as_isbn13(const BIsbn *in, BIsbn *out) {
    switch (in->type) {
    case BISBN_TYPE_ISBN10: {
        char text[BISBN_MAX_CHARS + 1];
        memcpy(text, "978", 3);
        memcpy(text + 3, in->isbn, in->isbn_len);
        return new_fixed(text, 3 + in->isbn_len, out);
    }
    case BISBN_TYPE_ISBN13: {
        /* Business::ISBN->new( $self->as_string ): undef for an invalid ISBN, and then Perl dies calling fix_checksum */
        char *text = bisbn_as_string(in);
        if (text == NULL) {
            return false;
        }
        bool made = new_fixed(text, strlen(text), out);
        free(text);
        return made;
    }
    }
    return false;
}

bool bisbn_as_isbn10(const BIsbn *in, BIsbn *out) {
    switch (in->type) {
    case BISBN_TYPE_ISBN10:
        return new_fixed(in->isbn, in->isbn_len, out);
    case BISBN_TYPE_ISBN13:
        /* return unless $self->prefix eq '978' (an undefined prefix is '', not 978) */
        if (!in->has_prefix || in->prefix_len != 3 || memcmp(in->isbn, "978", 3) != 0) {
            return false;
        }
        return new_fixed(in->isbn + 3, in->isbn_len - 3, out);
    }
    return false;
}

char *bisbn_isbn(const BIsbn *isbn) {
    char *text = xmalloc(isbn->isbn_len + 1);
    memcpy(text, isbn->isbn, isbn->isbn_len);
    text[isbn->isbn_len] = '\0';
    return text;
}

char *bisbn_as_string(const BIsbn *isbn) {
    if (!bisbn_is_valid(isbn)) {
        return NULL;
    }
    /* _hyphen_positions, which a valid ISBN has all parts for: ISBN-10 [group, group + publisher, 9]; ISBN-13
     * [prefix, prefix + group, prefix + group + publisher, 12]. as_string inserts a hyphen at each, from the highest
     * down, skipping positions above 12 or below 1. The positions are increasing, so that is one pass from the left. */
    size_t positions[4];
    size_t position_count = 0;
    switch (isbn->type) {
    case BISBN_TYPE_ISBN10:
        positions[0] = isbn->group_len;
        positions[1] = isbn->group_len + isbn->publisher_len;
        positions[2] = 9;
        position_count = 3;
        break;
    case BISBN_TYPE_ISBN13:
        positions[0] = isbn->prefix_len;
        positions[1] = isbn->prefix_len + isbn->group_len;
        positions[2] = isbn->prefix_len + isbn->group_len + isbn->publisher_len;
        positions[3] = isbn->isbn_len - 1;
        position_count = 4;
        break;
    }
    for (size_t i = 0; i + 1 < position_count; i++) {
        if (positions[i] > positions[i + 1]) {
            return NULL;
        }
    }
    char *text = xmalloc(BISBN_MAX_STRING_CHARS + 1);
    size_t length = 0;
    size_t next = 0;
    for (size_t i = 0; i <= isbn->isbn_len; i++) {
        while (next < position_count && positions[next] == i) {
            if (positions[next] >= 1 && positions[next] <= 12) {
                text[length] = '-';
                length++;
            }
            next++;
        }
        if (i < isbn->isbn_len) {
            text[length] = isbn->isbn[i];
            length++;
        }
    }
    text[length] = '\0';
    return text;
}
