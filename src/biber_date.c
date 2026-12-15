/* nutex-biber, a C port of Biber 2.21 for NuTeX: Artistic License 2.0 (LICENSE), with the notices in NOTICE.
 * Ported from Biber 2.21's lib/Biber/Date/Format.pm, lib/Biber/Utils.pm and lib/Biber/Input/file/bibtex.pm. */
/* Dates as Biber 2.21 parses them (biber_date.h): Biber::Date::Format on DateTime::Format::Builder, parse_date and
 * parse_date_range of Biber::Utils, and _datetime of Biber::Input::file::bibtex. The Perl it follows is quoted in the
 * comments; DateTime's own checks (DateTime 1.65, DateTime::TimeZone 2.62) are reproduced where they decide whether a date
 * parses. */
#include "biber_date.h"

#include "biber_str.h"
#include "biber_uni.h"
#include "biber_xalloc.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The longest run of digits handled: num() and sprintf('%0Nd') work on integers up to here; past it Perl uses floating
 * point and the result is not reproduced. */
enum { BDATE_MAX_DIGITS = 18 };

/* ---- small helpers ---- */

static char *bdate_strdup_n(const char *s, size_t n) {
    return xstrndup(s, n);
}

static char *bdate_error(const char *text) {
    return xstrdup(text);
}

static void bdate_add_script(BDate *d, size_t *capacity, const char *arabic, const char *script, size_t script_n) {
    /* A Perl hash: a key set twice keeps its first place and takes the new value. */
    for (size_t i = 0; i < d->script_count; ++i) {
        if (strcmp(d->scripts[i].arabic, arabic) == 0) {
            free(d->scripts[i].script);
            d->scripts[i].script = bdate_strdup_n(script, script_n);
            return;
        }
    }
    d->scripts = xgrow(d->scripts, capacity, d->script_count + 1, sizeof(BDateScript), 4);
    d->scripts[d->script_count].arabic = xstrdup(arabic);
    d->scripts[d->script_count].script = bdate_strdup_n(script, script_n);
    d->script_count += 1;
}

void bdate_free(BDate *d) {
    for (size_t i = 0; i < d->script_count; ++i) {
        free(d->scripts[i].arabic);
        free(d->scripts[i].script);
    }
    free(d->scripts);
    memset(d, 0, sizeof(*d));
}

const char *bdate_resolvescript(const BDate *d, const char *arabic) {
    for (size_t i = 0; i < d->script_count; ++i) {
        if (strcmp(d->scripts[i].arabic, arabic) == 0) {
            return d->scripts[i].script;
        }
    }
    return arabic;
}

/* The value of the decimal digit `cp` (a \d, that is \p{Nd}): Nd characters come in runs of ten consecutive code points
 * from 0 to 9 (a Unicode stability guarantee), so the value is the distance from the start of the run, modulo 10 where
 * several runs follow each other (the mathematical digits). */
static int bdate_digit_value(uint32_t cp) {
    uint32_t first = cp;
    while (first > 0 && bu_is_digit(first - 1)) {
        first -= 1;
    }
    return (int)((cp - first) % 10);
}

/* ---- Biber::Date::Format's preprocessing (_pre) ---- */

/* Unicode::UCD::num of a run of `count` digits: the value, or false (Perl undef) when the digits are not all of the run of
 * ten the first belongs to. */
static bool bdate_num(const uint32_t *cps, size_t count, int64_t *value) {
    int first = bdate_digit_value(cps[0]);
    uint32_t zero = cps[0] - (uint32_t)first;
    int64_t v = first;
    for (size_t i = 1; i < count; ++i) {
        if (cps[i] < zero || cps[i] - zero > 9) {
            return false;
        }
        v = v * 10 + (int64_t)(cps[i] - zero);
    }
    *value = v;
    return true;
}

/* One rule of _pre for the qualifier `mark` ('?', '~' or '%'):
 *   $p{input} =~ s/^\s*(.+?)\s*\?\s*$/$1/i
 * that is, when the last character that is not white space is `mark`, the input becomes what comes before it without the
 * white space around; when that is empty but there is white space before the mark, the backtracking leaves a single white
 * space character as $1. ('.' does not match a newline; dates never hold one after btparse's whitespace collapsing, and a
 * newline is treated here as any other white space.) Returns whether the rule matched. */
static bool bdate_strip_qualifier(BStr *input, char mark) {
    const char *s = bstr_cstr(input);
    size_t n = input->length;
    /* code point boundaries and space flags */
    size_t end = n;
    while (end > 0) {
        size_t p = end - 1;
        while (p > 0 && ((uint8_t)s[p] & 0xC0) == 0x80) {
            p -= 1;
        }
        size_t q = p;
        uint32_t cp = bu_decode(s, n, &q);
        if (!bu_is_space(cp)) {
            break;
        }
        end = p;
    }
    if (end == 0 || s[end - 1] != mark) {
        return false;
    }
    size_t mark_at = end - 1;
    size_t start = 0;
    while (start < mark_at) {
        size_t q = start;
        uint32_t cp = bu_decode(s, n, &q);
        if (!bu_is_space(cp)) {
            break;
        }
        start = q;
    }
    size_t stop = mark_at;
    while (stop > start) {
        size_t p = stop - 1;
        while (p > start && ((uint8_t)s[p] & 0xC0) == 0x80) {
            p -= 1;
        }
        size_t q = p;
        uint32_t cp = bu_decode(s, n, &q);
        if (!bu_is_space(cp)) {
            break;
        }
        stop = p;
    }
    if (stop > start) {
        char *kept = bdate_strdup_n(s + start, stop - start);
        size_t kept_n = stop - start;
        bstr_clear(input);
        bstr_add(input, kept, kept_n);
        free(kept);
        return true;
    }
    if (mark_at == 0) {
        return false;   /* "?" alone: (.+?) needs a character */
    }
    /* all white space before the mark: $1 is its last character */
    size_t p = mark_at - 1;
    while (p > 0 && ((uint8_t)s[p] & 0xC0) == 0x80) {
        p -= 1;
    }
    char *kept = bdate_strdup_n(s + p, mark_at - p);
    size_t kept_n = mark_at - p;
    bstr_clear(input);
    bstr_add(input, kept, kept_n);
    free(kept);
    return true;
}

static const char *const bdate_yeardivisions[] = {
    /* 21 .. 41, Biber::Constants %YEARDIVISIONS */
    "spring", "summer", "autumn", "winter", "springN", "summerN", "autumnN", "winterN", "springS", "summerS", "autumnS",
    "winterS", "Q1", "Q2", "Q3", "Q4", "QD1", "QD2", "QD3", "S1", "S2"
};

static bool bdate_is_ascii_digit(char c) {
    return c >= '0' && c <= '9';
}

/* _pre. Returns false (with *error) only for over-long digit runs. Fills d's flags and scripts and sets *tz / *tz_text. */
static bool bdate_pre(const char *string, BStr *input, BDate *d, int *tz_kind, char *tz_text, char **error) {
    size_t n = strlen(string);
    size_t scripts_capacity = 0;
    /* foreach my $num ($p{input} =~ m/\d+/g) { ... }: the numeral-script map */
    typedef struct {
        size_t at;
        size_t length;     /* bytes */
        char *ascii;       /* $anum */
        bool mapped;
    } Run;
    Run *runs = NULL;
    size_t run_count = 0;
    size_t run_capacity = 0;
    size_t pos = 0;
    bool ok = true;
    while (pos < n) {
        size_t q = pos;
        uint32_t cp = bu_decode(string, n, &q);
        if (!bu_is_digit(cp)) {
            pos = q;
            continue;
        }
        size_t at = pos;
        uint32_t cps[BDATE_MAX_DIGITS + 1];
        size_t count = 0;
        while (pos < n) {
            size_t r = pos;
            uint32_t c = bu_decode(string, n, &r);
            if (!bu_is_digit(c)) {
                break;
            }
            if (count < BDATE_MAX_DIGITS + 1) {
                cps[count] = c;
            }
            count += 1;
            pos = r;
        }
        if (count > BDATE_MAX_DIGITS) {
            *error = bdate_error("dates with a number of more than 18 digits are not implemented");
            ok = false;
            break;
        }
        int64_t value = 0;
        bool defined = bdate_num(cps, count, &value);
        /* my $anum = sprintf("%0${lnum}d", $rnum): undef formats as 0 */
        char anum[BDATE_MAX_DIGITS + 2];
        snprintf(anum, sizeof(anum), "%0*lld", (int)count, (long long)value);
        bool same = strlen(anum) == pos - at && memcmp(anum, string + at, pos - at) == 0;
        runs = xgrow(runs, &run_capacity, run_count + 1, sizeof(Run), 8);
        runs[run_count].at = at;
        runs[run_count].length = pos - at;
        runs[run_count].ascii = xstrdup(anum);
        runs[run_count].mapped = !same;
        run_count += 1;
        if (!same) {
            /* $p{self}{scriptmap}{atos}{$anum} = $num; ... {atos}{$rnum} = $num; (undef stringifies as '') */
            bdate_add_script(d, &scripts_capacity, anum, string + at, pos - at);
            char rnum[32];
            if (defined) {
                snprintf(rnum, sizeof(rnum), "%lld", (long long)value);
            } else {
                rnum[0] = 0;
            }
            bdate_add_script(d, &scripts_capacity, rnum, string + at, pos - at);
        }
    }
    if (ok) {
        bool any_mapped = false;
        for (size_t i = 0; i < run_count; ++i) {
            if (runs[i].mapped) {
                any_mapped = true;
            }
        }
        size_t from = 0;
        for (size_t i = 0; i < run_count; ++i) {
            if (!any_mapped) {
                break;
            }
            bstr_add(input, string + from, runs[i].at - from);
            /* s/(\d+)/$p{self}{scriptmap}{stoa}{$1}/xge: a run that was not mapped (already ASCII) has no stoa entry and
             * becomes empty — Biber loses ASCII digits in a date that also has digits of another script. A run equal to a
             * mapped one (same characters) is mapped too. */
            bool found = false;
            for (size_t k = 0; k < run_count; ++k) {
                if (runs[k].mapped && runs[k].length == runs[i].length &&
                    memcmp(string + runs[k].at, string + runs[i].at, runs[i].length) == 0) {
                    bstr_adds(input, runs[k].ascii);
                    found = true;
                    break;
                }
            }
            if (!found) {
                /* stoa has no entry for this run: it is replaced by nothing */
            }
            from = runs[i].at + runs[i].length;
        }
        if (any_mapped) {
            bstr_add(input, string + from, n - from);
        } else {
            bstr_add(input, string, n);
        }
    }
    for (size_t i = 0; i < run_count; ++i) {
        free(runs[i].ascii);
    }
    free(runs);
    if (!ok) {
        return false;
    }

    /* ISO 8601-2:2016 4.2.1: uncertain (?), approximate (~), both (%) */
    if (bdate_strip_qualifier(input, '?')) {
        d->uncertain = true;
    }
    if (bdate_strip_qualifier(input, '~')) {
        d->approximate = true;
    }
    if (bdate_strip_qualifier(input, '%')) {
        d->uncertain = true;
        d->approximate = true;
    }

    /* ISO8601-1 4.2.2 (time zone): s/Z$// or s/([+-]\d\d:\d\d)$// */
    *tz_kind = 0;
    const char *s = bstr_cstr(input);
    size_t len = input->length;
    if (len >= 1 && s[len - 1] == 'Z') {
        *tz_kind = 1;
        input->length = len - 1;
        input->data[input->length] = 0;
    } else if (len >= 6 && (s[len - 6] == '+' || s[len - 6] == '-') && bdate_is_ascii_digit(s[len - 5]) &&
               bdate_is_ascii_digit(s[len - 4]) && s[len - 3] == ':' && bdate_is_ascii_digit(s[len - 2]) &&
               bdate_is_ascii_digit(s[len - 1])) {
        /* After the script mapping every \d left is ASCII. */
        *tz_kind = 2;
        memcpy(tz_text, s + len - 6, 6);
        tz_text[6] = 0;
        input->length = len - 6;
        input->data[input->length] = 0;
    }

    /* ISO8601-2:2016 4.8 (yeardivisions): s/^(-?\d{4})-([23]\d|4[01])$/$1/ */
    s = bstr_cstr(input);
    len = input->length;
    size_t lead = 0;
    if (len > 0 && s[0] == '-') {
        lead = 1;
    }
    if (len == lead + 7 && bdate_is_ascii_digit(s[lead]) && bdate_is_ascii_digit(s[lead + 1]) &&
        bdate_is_ascii_digit(s[lead + 2]) && bdate_is_ascii_digit(s[lead + 3]) && s[lead + 4] == '-' &&
        bdate_is_ascii_digit(s[lead + 6])) {
        char c1 = s[lead + 5];
        char c2 = s[lead + 6];
        bool division = false;
        if (c1 == '2' || c1 == '3') {
            division = true;
        }
        if (c1 == '4' && (c2 == '0' || c2 == '1')) {
            division = true;
        }
        if (division) {
            int code = (c1 - '0') * 10 + (c2 - '0');
            d->has_yeardivision = true;
            if (code >= 21 && code <= 41) {
                d->yeardivision = bdate_yeardivisions[code - 21];
            } else {
                d->yeardivision = NULL;
            }
            input->length = lead + 4;
            input->data[input->length] = 0;
        }
    }
    return true;
}

/* ---- DateTime ---- */

static bool bdate_leap_year(int64_t y) {
    return (y % 4 == 0 && y % 100 != 0) || y % 400 == 0;
}

static int bdate_month_length(int64_t y, int m) {
    static const int lengths[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (m == 2 && bdate_leap_year(y)) {
        return 29;
    }
    return lengths[m - 1];
}

static int64_t bdate_floor_div(int64_t a, int64_t b) {
    int64_t q = a / b;
    if ((a % b != 0) && ((a < 0) != (b < 0))) {
        q -= 1;
    }
    return q;
}

/* Rata Die of a proleptic Gregorian date (day 1 is 0001-01-01), as DateTime counts days. */
static int64_t bdate_gregorian_rd(int64_t y, int m, int d) {
    int64_t yy = y;
    if (m <= 2) {
        yy -= 1;
    }
    int64_t era = bdate_floor_div(yy, 400);
    int64_t yoe = yy - era * 400;
    int64_t mp = (m + 9) % 12;
    int64_t doy = (153 * mp + 2) / 5 + d - 1;
    int64_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    int64_t days_since_0000_03_01 = era * 146097 + doe;
    /* 0000-03-01 is RD -305 */
    return days_since_0000_03_01 - 305;
}

/* DateTime::Calendar::Julian::_rd2ymd */
static void bdate_julian_from_rd(int64_t rd, int64_t *y, int *m, int *d) {
    static const int start_of_month[12] = {0, 31, 61, 92, 122, 153, 184, 214, 245, 275, 306, 337};
    int64_t z = rd + 308;
    int64_t year = bdate_floor_div(z * 100 - 25, 36525);
    /* $c = $z - _floor(365.25 * $y): 365.25*y is exact in a double for the years handled */
    int64_t c = z - bdate_floor_div(year * 1461, 4);
    int64_t month = (5 * c + 456) / 153;
    int64_t day = c - start_of_month[month - 3];
    if (month > 12) {
        month -= 12;
        year += 1;
    }
    *y = year;
    *m = (int)month;
    *d = (int)day;
}

/* The days after which DateTime::LeapSecond has a leap second (the UTC days whose last minute has 61 seconds). */
static const struct {
    int year;
    int month;
    int day;
} bdate_leap_days[] = {
    {1972, 6, 30}, {1972, 12, 31}, {1973, 12, 31}, {1974, 12, 31}, {1975, 12, 31}, {1976, 12, 31}, {1977, 12, 31},
    {1978, 12, 31}, {1979, 12, 31}, {1981, 6, 30}, {1982, 6, 30}, {1983, 6, 30}, {1985, 6, 30}, {1987, 12, 31},
    {1989, 12, 31}, {1990, 12, 31}, {1992, 6, 30}, {1993, 6, 30}, {1994, 6, 30}, {1995, 12, 31}, {1997, 6, 30},
    {1998, 12, 31}, {2005, 12, 31}, {2008, 12, 31}, {2012, 6, 30}, {2015, 6, 30}, {2016, 12, 31},
};

static bool bdate_is_leap_second_day(int64_t rd) {
    size_t count = sizeof(bdate_leap_days) / sizeof(bdate_leap_days[0]);
    for (size_t i = 0; i < count; ++i) {
        if (bdate_gregorian_rd(bdate_leap_days[i].year, bdate_leap_days[i].month, bdate_leap_days[i].day) == rd) {
            return true;
        }
    }
    return false;
}

/* The digits of a regex capture (ASCII, at most 18 + sign) as a number. */
static int64_t bdate_number(const char *s, size_t n) {
    int64_t v = 0;
    bool negative = false;
    size_t i = 0;
    if (n > 0 && s[0] == '-') {
        negative = true;
        i = 1;
    }
    for (; i < n; ++i) {
        v = v * 10 + (s[i] - '0');
    }
    if (negative) {
        return -v;
    }
    return v;
}

static bool bdate_digits(const char *s, size_t n) {
    for (size_t i = 0; i < n; ++i) {
        if (!bdate_is_ascii_digit(s[i])) {
            return false;
        }
    }
    return true;
}

/* The year capture (-?\d{4}) at s; returns its length or 0. */
static size_t bdate_year4(const char *s, size_t n) {
    size_t lead = 0;
    if (n > 0 && s[0] == '-') {
        lead = 1;
    }
    if (n < lead + 4 || !bdate_digits(s + lead, 4)) {
        return 0;
    }
    return lead + 4;
}

/* DateTime->new(year, month, day, hour, minute, second, time_zone): false when DateTime croaks. */
static bool bdate_datetime_new(BDate *d, int tz_kind, const char *tz_text) {
    if (d->month < 1 || d->month > 12) {
        return false;
    }
    if (d->day < 1 || d->day > 31) {
        return false;
    }
    if (d->hour < 0 || d->hour > 23 || d->minute < 0 || d->minute > 59 || d->second < 0 || d->second > 61) {
        return false;
    }
    if (d->day > 28 && d->day > bdate_month_length(d->year, d->month)) {
        return false;   /* "Invalid day of month" */
    }
    int64_t offset_s = 0;
    if (tz_kind == 0) {
        d->zone = BDATE_TZ_FLOATING;
        snprintf(d->tz_name, sizeof(d->tz_name), "floating");
    } else if (tz_kind == 1) {
        d->zone = BDATE_TZ_UTC;
        snprintf(d->tz_name, sizeof(d->tz_name), "UTC");
    } else {
        /* DateTime::TimeZone::offset_as_seconds: hours 00..99, minutes 00..59; an offset of 0 is UTC */
        int hours = (tz_text[1] - '0') * 10 + (tz_text[2] - '0');
        int minutes = (tz_text[4] - '0') * 10 + (tz_text[5] - '0');
        if (minutes > 59) {
            return false;   /* "Invalid offset" */
        }
        offset_s = (int64_t)hours * 3600 + minutes * 60;
        if (tz_text[0] == '-') {
            offset_s = -offset_s;
        }
        if (offset_s == 0) {
            d->zone = BDATE_TZ_UTC;
            snprintf(d->tz_name, sizeof(d->tz_name), "UTC");
        } else {
            d->zone = BDATE_TZ_OFFSET;
            /* offset_as_string: sign, hours and minutes (seconds never occur here) */
            snprintf(d->tz_name, sizeof(d->tz_name), "%c%02d%02d", tz_text[0], hours, minutes);
        }
    }
    if (d->second > 59) {
        /* Valid only on a real leap second: never in a floating zone; otherwise when the instant is the 61st second of
         * the last minute of a UTC day that has one. (DateTime's own test is subtler for offset zones whose local day
         * differs; this follows what it accepts for whole-minute offsets.) */
        if (d->zone == BDATE_TZ_FLOATING) {
            return false;
        }
        if (d->second == 61) {
            return false;
        }
        int64_t local_rd = bdate_gregorian_rd(d->year, d->month, d->day);
        int64_t local_s = (int64_t)d->hour * 3600 + d->minute * 60 + 59;
        int64_t utc_s = local_s - offset_s;
        int64_t utc_rd = local_rd + bdate_floor_div(utc_s, 86400);
        utc_s = utc_s - bdate_floor_div(utc_s, 86400) * 86400;
        if (utc_s != 86399 || !bdate_is_leap_second_day(utc_rd)) {
            return false;
        }
    }
    return true;
}

/* The parsers of Biber::Date::Format, given the preprocessed input. Returns whether a DateTime was made. */
static bool bdate_build(const char *s, size_t n, size_t length_chars, BDate *d, int tz_kind, const char *tz_text) {
    d->month = 1;
    d->day = 1;
    d->hour = 0;
    d->minute = 0;
    d->second = 0;
    /* The length-keyed parsers first (length in characters); if the one for this length does not match, the others. A
     * parser that matches but whose DateTime->new croaks ends the whole parse (the croak leaves parse_datetime). */
    if (length_chars == 19 || length_chars == 20 || length_chars == 23 || length_chars == 24) {
        /* ^ (-?\d{4}) - (\d\d) - (\d\d) T (\d\d) : (\d\d) : (\d\d) (?:\.\d\d\d)? $ */
        size_t y = bdate_year4(s, n);
        if (y > 0) {
            const char *t = s + y;
            size_t rest = n - y;
            if ((rest == 15 || rest == 19) && t[0] == '-' && bdate_digits(t + 1, 2) && t[3] == '-' &&
                bdate_digits(t + 4, 2) && t[6] == 'T' && bdate_digits(t + 7, 2) && t[9] == ':' &&
                bdate_digits(t + 10, 2) && t[12] == ':' && bdate_digits(t + 13, 2) &&
                (rest == 15 || (t[15] == '.' && bdate_digits(t + 16, 3)))) {
                d->year = bdate_number(s, y);
                d->month = (int)bdate_number(t + 1, 2);
                d->day = (int)bdate_number(t + 4, 2);
                d->hour = (int)bdate_number(t + 7, 2);
                d->minute = (int)bdate_number(t + 10, 2);
                d->second = (int)bdate_number(t + 13, 2);
                return bdate_datetime_new(d, tz_kind, tz_text);
            }
        }
    } else if (length_chars == 10 || length_chars == 11) {
        size_t y = bdate_year4(s, n);
        if (y > 0 && n - y == 6 && s[y] == '-' && bdate_digits(s + y + 1, 2) && s[y + 3] == '-' &&
            bdate_digits(s + y + 4, 2)) {
            d->year = bdate_number(s, y);
            d->month = (int)bdate_number(s + y + 1, 2);
            d->day = (int)bdate_number(s + y + 4, 2);
            d->missing_time = true;
            return bdate_datetime_new(d, tz_kind, tz_text);
        }
    } else if (length_chars == 7 || length_chars == 8) {
        size_t y = bdate_year4(s, n);
        if (y > 0 && n - y == 3 && s[y] == '-' && bdate_digits(s + y + 1, 2)) {
            d->year = bdate_number(s, y);
            d->month = (int)bdate_number(s + y + 1, 2);
            d->missing_day = true;
            d->missing_time = true;
            return bdate_datetime_new(d, tz_kind, tz_text);
        }
    } else if (length_chars == 4 || length_chars == 5) {
        size_t y = bdate_year4(s, n);
        if (y > 0 && y == n) {
            d->year = bdate_number(s, y);
            d->missing_month = true;
            d->missing_day = true;
            d->missing_time = true;
            return bdate_datetime_new(d, tz_kind, tz_text);
        }
    }
    /* ^ Y(-?\d{5,}) $ */
    if (n >= 6 && s[0] == 'Y') {
        size_t lead = 1;
        if (s[1] == '-') {
            lead = 2;
        }
        if (n - lead >= 5 && bdate_digits(s + lead, n - lead)) {
            d->year = bdate_number(s + 1, n - 1);
            d->missing_month = true;
            d->missing_day = true;
            d->missing_time = true;
            return bdate_datetime_new(d, tz_kind, tz_text);
        }
    }
    return false;
}

bool bdate_parse_datetime(const char *string, BDate *out, char **error) {
    memset(out, 0, sizeof(*out));
    *error = NULL;
    BStr input = {0};
    int tz_kind = 0;
    char tz_text[8] = {0};
    if (!bdate_pre(string, &input, out, &tz_kind, tz_text, error)) {
        bstr_free(&input);
        return false;
    }
    const char *s = bstr_cstr(&input);
    size_t n = input.length;
    size_t chars = 0;
    size_t pos = 0;
    while (pos < n) {
        bu_decode(s, n, &pos);
        chars += 1;
    }
    out->ok = bdate_build(s, n, chars, out, tz_kind, tz_text);
    bstr_free(&input);
    return true;
}

/* ---- Biber::Utils::parse_date ---- */

static bool bdate_gregorianstart(const char *gs, int64_t *y, int *m, int *d) {
    if (gs == NULL) {
        gs = "1582-10-15";
    }
    /* m/^(\d{4})\p{Dash}(\d{2})\p{Dash}(\d{2})$/; DateTime->new needs ASCII digits */
    size_t n = strlen(gs);
    size_t pos = 0;
    int64_t parts[3] = {0, 0, 0};
    size_t widths[3] = {4, 2, 2};
    for (int k = 0; k < 3; ++k) {
        if (k > 0) {
            if (pos >= n) {
                return false;
            }
            uint32_t cp = bu_decode(gs, n, &pos);
            if (!bu_is_dash(cp)) {
                return false;
            }
        }
        if (n - pos < widths[k] || !bdate_digits(gs + pos, widths[k])) {
            return false;
        }
        parts[k] = bdate_number(gs + pos, widths[k]);
        pos += widths[k];
    }
    if (pos != n) {
        return false;
    }
    if (parts[1] < 1 || parts[1] > 12 || parts[2] < 1 || parts[2] > bdate_month_length(parts[0], (int)parts[1])) {
        return false;
    }
    *y = parts[0];
    *m = (int)parts[1];
    *d = (int)parts[2];
    return true;
}

bool bdate_parse_date(const BDateOptions *options, const char *string, BDateKind *kind, BDate *out, char **error) {
    memset(out, 0, sizeof(*out));
    *error = NULL;
    /* return 0 unless $string; return 0 if $string eq '..' */
    if (string == NULL || string[0] == 0 || strcmp(string, "0") == 0 || strcmp(string, "..") == 0) {
        *kind = BDATE_ZERO;
        return true;
    }
    if (!bdate_parse_datetime(string, out, error)) {
        return false;
    }
    if (!out->ok) {
        *kind = BDATE_UNDEF;
        return true;
    }
    *kind = BDATE_OBJECT;
    if (options->julian && !out->missing_month && !out->missing_day) {
        int64_t gy = 0;
        int gm = 0;
        int gd = 0;
        if (!bdate_gregorianstart(options->gregorianstart, &gy, &gm, &gd)) {
            *error = bdate_error("the gregorianstart option is not a date YYYY-MM-DD (Biber dies in DateTime->new)");
            return false;
        }
        /* DateTime->compare($dt, $dtgs) == -1: the floating start is put in the date's zone, so local times compare */
        bool before = false;
        if (out->year != gy) {
            before = out->year < gy;
        } else if (out->month != gm) {
            before = out->month < gm;
        } else {
            before = out->day < gd;
        }
        if (before) {
            int64_t rd = bdate_gregorian_rd(out->year, out->month, out->day);
            int64_t y = 0;
            int m = 0;
            int d = 0;
            bdate_julian_from_rd(rd, &y, &m, &d);
            out->year = y;
            out->month = m;
            out->day = d;
            out->julian = true;
        }
    }
    return true;
}

/* ---- _datetime ---- */

static void bdate_set(BDateResult *r, size_t *capacity, BDateSetKind kind, const char *name, const char *value) {
    r->sets = xgrow(r->sets, capacity, r->set_count + 1, sizeof(BDateSet), 16);
    r->sets[r->set_count].kind = kind;
    r->sets[r->set_count].name = xstrdup(name);
    r->sets[r->set_count].value = xstrdup(value);
    r->set_count += 1;
}

static void bdate_warn(BDateResult *r, size_t *capacity, bool with_entry, char *text) {
    r->warnings = xgrow(r->warnings, capacity, r->warning_count + 1, sizeof(BDateWarning), 4);
    r->warnings[r->warning_count].text = text;
    r->warnings[r->warning_count].with_entry = with_entry;
    r->warning_count += 1;
}

void bdate_result_free(BDateResult *r) {
    for (size_t i = 0; i < r->set_count; ++i) {
        free(r->sets[i].name);
        free(r->sets[i].value);
    }
    free(r->sets);
    for (size_t i = 0; i < r->warning_count; ++i) {
        free(r->warnings[i].text);
    }
    free(r->warnings);
    memset(r, 0, sizeof(*r));
}

static char *bdate_concat(const char *a, const char *b) {
    BStr s = {0};
    bstr_adds(&s, a);
    bstr_adds(&s, b);
    return bstr_take(&s);
}

/* Perl's truth of a string: false for undef, "" and "0". */
static bool bdate_true(const char *s) {
    return s != NULL && s[0] != 0 && strcmp(s, "0") != 0;
}

/* Perl's numeric value of a string (as `!=` takes it): leading white space, a sign, digits with a fraction and an exponent;
 * "Inf"/"Infinity"/"NaN" in any case; anything else stops the number (an empty number is 0). */
static double bdate_perl_num(const char *s) {
    size_t i = 0;
    while (s[i] == ' ' || s[i] == '\t' || s[i] == '\n' || s[i] == '\r' || s[i] == '\f' || s[i] == '\v') {
        i += 1;
    }
    double sign = 1.0;
    if (s[i] == '+' || s[i] == '-') {
        if (s[i] == '-') {
            sign = -1.0;
        }
        i += 1;
    }
    char word[9] = {0};
    for (int k = 0; k < 8 && s[i + (size_t)k] != 0; ++k) {
        char c = s[i + (size_t)k];
        if (c >= 'A' && c <= 'Z') {
            c = (char)(c - 'A' + 'a');
        }
        word[k] = c;
    }
    if (strncmp(word, "inf", 3) == 0) {
        return sign * HUGE_VAL;
    }
    if (strncmp(word, "nan", 3) == 0) {
        return NAN;
    }
    BStr number = {0};
    size_t digits = 0;
    while (bdate_is_ascii_digit(s[i])) {
        bstr_addc(&number, s[i]);
        i += 1;
        digits += 1;
    }
    if (s[i] == '.') {
        size_t j = i + 1;
        if (bdate_is_ascii_digit(s[j]) || digits > 0) {
            bstr_addc(&number, '.');
            i = j;
            while (bdate_is_ascii_digit(s[i])) {
                bstr_addc(&number, s[i]);
                i += 1;
                digits += 1;
            }
        }
    }
    if (digits > 0 && (s[i] == 'e' || s[i] == 'E')) {
        size_t j = i + 1;
        if (s[j] == '+' || s[j] == '-') {
            j += 1;
        }
        if (bdate_is_ascii_digit(s[j])) {
            bstr_addc(&number, 'e');
            if (s[i + 1] == '-') {
                bstr_addc(&number, '-');
            }
            i = j;
            while (bdate_is_ascii_digit(s[i])) {
                bstr_addc(&number, s[i]);
                i += 1;
            }
        }
    }
    double value = 0.0;
    if (digits > 0) {
        value = strtod(bstr_cstr(&number), NULL);
    }
    bstr_free(&number);
    return sign * value;
}

static void bdate_int_string(char *buffer, size_t size, int64_t v) {
    snprintf(buffer, size, "%lld", (long long)v);
}

/* tzformat($dt->time_zone->name) */
static void bdate_tzformat(const char *name, BStr *out) {
    size_t n = strlen(name);
    if ((name[0] == '+' || name[0] == '-') && n >= 3 && bdate_digits(name + 1, 2)) {
        /* m/^([+-])(\d{2}):?(\d{2})?/: "$1$2" . ($3 ? "\\bibtzminsep $3" : '') — "00" is true in Perl */
        bstr_add(out, name, 3);
        size_t at = 3;
        if (at < n && name[at] == ':') {
            at += 1;
        }
        if (n - at >= 2 && bdate_digits(name + at, 2)) {
            bstr_adds(out, "\\bibtzminsep ");
            bstr_add(out, name + at, 2);
        }
        return;
    }
    if (strcmp(name, "UTC") == 0) {
        bstr_adds(out, "Z");
        return;
    }
    bstr_adds(out, name);
}

/* The end of a date for parse_date_unspecified's month table. */
static int bdate_unspecified_month_days(int64_t year, int month) {
    if (month == 2) {
        if (bdate_leap_year(year)) {
            return 29;
        }
        return 28;
    }
    if (month == 4 || month == 6 || month == 9 || month == 11) {
        return 30;
    }
    return 31;
}

/* Reads `count` \d characters (any Nd digit, as in Biber's patterns) from *pos. */
static bool bdate_take_digits(const char *s, size_t n, size_t *pos, size_t count) {
    for (size_t i = 0; i < count; ++i) {
        if (*pos >= n) {
            return false;
        }
        uint32_t cp = bu_decode(s, n, pos);
        if (!bu_is_digit(cp)) {
            return false;
        }
    }
    return true;
}

static bool bdate_take_dash(const char *s, size_t n, size_t *pos) {
    if (*pos >= n) {
        return false;
    }
    uint32_t cp = bu_decode(s, n, pos);
    return bu_is_dash(cp);
}

static bool bdate_take_text(const char *s, size_t n, size_t *pos, const char *text) {
    size_t length = strlen(text);
    if (n - *pos < length || memcmp(s + *pos, text, length) != 0) {
        return false;
    }
    *pos += length;
    return true;
}

/* parse_date_unspecified($d): returns false when no pattern matches (Perl returns an empty list: all undef). On a match
 * *start and *end are malloc'd and *granularity names the unspecified part. */
static bool bdate_unspecified(const char *d, char **start, char **end, const char **granularity) {
    size_t n = strlen(d);
    size_t pos = 0;
    /* ^(\d{3})X$ -> yearindecade */
    if (bdate_take_digits(d, n, &pos, 3) && bdate_take_text(d, n, &pos, "X") && pos == n) {
        size_t head = n - 1;
        BStr a = {0};
        bstr_add(&a, d, head);
        bstr_addc(&a, '0');
        *start = bstr_take(&a);
        BStr e = {0};
        bstr_add(&e, d, head);
        bstr_addc(&e, '9');
        *end = bstr_take(&e);
        *granularity = "yearindecade";
        return true;
    }
    pos = 0;
    if (bdate_take_digits(d, n, &pos, 2) && bdate_take_text(d, n, &pos, "XX") && pos == n) {
        size_t head = n - 2;
        BStr a = {0};
        bstr_add(&a, d, head);
        bstr_adds(&a, "00");
        *start = bstr_take(&a);
        BStr e = {0};
        bstr_add(&e, d, head);
        bstr_adds(&e, "99");
        *end = bstr_take(&e);
        *granularity = "yearincentury";
        return true;
    }
    pos = 0;
    size_t year_end = 0;
    if (bdate_take_digits(d, n, &pos, 4)) {
        year_end = pos;
        size_t after_year = pos;
        /* ^(\d{4})\p{Dash}XX$ */
        if (bdate_take_dash(d, n, &pos) && bdate_take_text(d, n, &pos, "XX") && pos == n) {
            BStr a = {0};
            bstr_add(&a, d, year_end);
            bstr_adds(&a, "-01");
            *start = bstr_take(&a);
            BStr e = {0};
            bstr_add(&e, d, year_end);
            bstr_adds(&e, "-12");
            *end = bstr_take(&e);
            *granularity = "monthinyear";
            return true;
        }
        /* ^(\d{4})\p{Dash}(\d{2})\p{Dash}XX$ */
        pos = after_year;
        size_t month_at = 0;
        size_t month_end = 0;
        if (bdate_take_dash(d, n, &pos)) {
            month_at = pos;
            if (bdate_take_digits(d, n, &pos, 2)) {
                month_end = pos;
                if (bdate_take_dash(d, n, &pos) && bdate_take_text(d, n, &pos, "XX") && pos == n) {
                    /* $monthdays{$2} with keys '01'..'12': other months (13, 00, other scripts) give undef, which
                     * interpolates as '' */
                    const char *days = "";
                    char days_text[4];
                    const char *mm = d + month_at;
                    size_t mm_n = month_end - month_at;
                    int month = 0;
                    if (mm_n == 2 && bdate_is_ascii_digit(mm[0]) && bdate_is_ascii_digit(mm[1])) {
                        month = (mm[0] - '0') * 10 + (mm[1] - '0');
                    }
                    if (month >= 1 && month <= 12) {
                        /* leapyear($1): Perl's % numifies the year; a year in another script numifies as 0 */
                        int64_t year = 0;
                        if (bdate_digits(d, 4)) {
                            year = bdate_number(d, 4);
                        }
                        snprintf(days_text, sizeof(days_text), "%d", bdate_unspecified_month_days(year, month));
                        days = days_text;
                    }
                    BStr a = {0};
                    bstr_add(&a, d, year_end);
                    bstr_addc(&a, '-');
                    bstr_add(&a, mm, mm_n);
                    bstr_adds(&a, "-01");
                    *start = bstr_take(&a);
                    BStr e = {0};
                    bstr_add(&e, d, year_end);
                    bstr_addc(&e, '-');
                    bstr_add(&e, mm, mm_n);
                    bstr_addc(&e, '-');
                    bstr_adds(&e, days);
                    *end = bstr_take(&e);
                    *granularity = "dayinmonth";
                    return true;
                }
            }
        }
        /* ^(\d{4})\p{Dash}XX\p{Dash}XX$ */
        pos = after_year;
        if (bdate_take_dash(d, n, &pos) && bdate_take_text(d, n, &pos, "XX") && bdate_take_dash(d, n, &pos) &&
            bdate_take_text(d, n, &pos, "XX") && pos == n) {
            BStr a = {0};
            bstr_add(&a, d, year_end);
            bstr_adds(&a, "-01-01");
            *start = bstr_take(&a);
            BStr e = {0};
            bstr_add(&e, d, year_end);
            bstr_adds(&e, "-12-31");
            *end = bstr_take(&e);
            *granularity = "dayinyear";
            return true;
        }
    }
    return false;
}

/* The datafields of one end of a date: year (with its era), month, day, time. `end` is "" or "end". */
static void bdate_set_parts(BDateResult *r, size_t *capacity, const char *datetype, const char *end, const BDate *d) {
    char number[32];
    BStr name = {0};
    /* year: never missing (Biber::Date::Format never sets missing('year')) */
    bdate_int_string(number, sizeof(number), d->year);
    bstr_printf(&name, "%s%syear", datetype, end);
    bdate_set(r, capacity, BDATE_SET_DATAFIELD, bstr_cstr(&name), bdate_resolvescript(d, number));
    bstr_clear(&name);
    /* lc($dt->secular_era): BCE when the year is 0 or less */
    bstr_printf(&name, "%s%sera", datetype, end);
    if (d->year <= 0) {
        bdate_set(r, capacity, BDATE_SET_FIELD, bstr_cstr(&name), "bce");
    } else {
        bdate_set(r, capacity, BDATE_SET_FIELD, bstr_cstr(&name), "ce");
    }
    bstr_clear(&name);
    if (!d->missing_month) {
        bdate_int_string(number, sizeof(number), d->month);
        bstr_printf(&name, "%s%smonth", datetype, end);
        bdate_set(r, capacity, BDATE_SET_DATAFIELD, bstr_cstr(&name), bdate_resolvescript(d, number));
        bstr_clear(&name);
    }
    if (!d->missing_day) {
        bdate_int_string(number, sizeof(number), d->day);
        bstr_printf(&name, "%s%sday", datetype, end);
        bdate_set(r, capacity, BDATE_SET_DATAFIELD, bstr_cstr(&name), bdate_resolvescript(d, number));
        bstr_clear(&name);
    }
    bstr_free(&name);
}

static void bdate_set_time(BDateResult *r, size_t *capacity, const char *datetype, const char *end, const BDate *d) {
    char number[32];
    BStr name = {0};
    const char *units[3] = {"hour", "minute", "second"};
    int values[3] = {d->hour, d->minute, d->second};
    for (int k = 0; k < 3; ++k) {
        bdate_int_string(number, sizeof(number), values[k]);
        bstr_printf(&name, "%s%s%s", datetype, end, units[k]);
        bdate_set(r, capacity, BDATE_SET_DATAFIELD, bstr_cstr(&name), bdate_resolvescript(d, number));
        bstr_clear(&name);
    }
    if (d->zone != BDATE_TZ_FLOATING) {
        BStr tz = {0};
        bdate_tzformat(d->tz_name, &tz);
        bstr_printf(&name, "%s%stimezone", datetype, end);
        bdate_set(r, capacity, BDATE_SET_DATAFIELD, bstr_cstr(&name), bstr_cstr(&tz));
        bstr_free(&tz);
    }
    bstr_free(&name);
}

bool bdate_datetime(const BDateOptions *options, const BDateInput *input, BDateResult *out, char **error) {
    memset(out, 0, sizeof(*out));
    *error = NULL;
    size_t set_capacity = 0;
    size_t warning_capacity = 0;
    const char *field = input->field;
    const char *date = input->value;
    if (date == NULL) {
        date = "";   /* undef interpolates and matches as '' */
    }
    /* my $datetype = $field =~ s/date\z//xmsr; */
    size_t field_n = strlen(field);
    char *datetype = NULL;
    if (field_n >= 4 && strcmp(field + field_n - 4, "date") == 0) {
        datetype = xstrndup(field, field_n - 4);
    } else {
        datetype = xstrdup(field);
    }

    /* parse_date_range: my ($sd, $sep, $ed) = $datestring =~ m|^([^/]+)?(/)?([^/]+)?$|; */
    char *sd = NULL;
    char *ed = NULL;
    bool sep = false;
    bool matched = true;
    const char *slash = strchr(date, '/');
    if (slash != NULL) {
        if (strchr(slash + 1, '/') != NULL) {
            matched = false;
        } else {
            sep = true;
            if (slash > date) {
                sd = xstrndup(date, (size_t)(slash - date));
            }
            if (slash[1] != 0) {
                ed = xstrdup(slash + 1);
            }
        }
    } else if (date[0] != 0) {
        sd = xstrdup(date);
    }
    const char *unspec = NULL;
    BDateKind skind = BDATE_UNDEF;
    BDateKind ekind = BDATE_UNDEF;
    BDate sdate = {0};
    BDate edate = {0};
    bool ok = true;
    bool range_ok = matched && (bdate_true(sd) || bdate_true(ed));
    if (range_ok) {
        if (sd != NULL && strchr(sd, 'X') != NULL) {
            /* ($sd, $sep, $ed, $unspec) = parse_date_unspecified($sd): an empty list when nothing matches */
            char *start = NULL;
            char *end = NULL;
            const char *granularity = NULL;
            bool found = bdate_unspecified(sd, &start, &end, &granularity);
            free(sd);
            free(ed);
            sd = NULL;
            ed = NULL;
            sep = false;
            if (found) {
                sd = start;
                ed = end;
                sep = true;
                unspec = granularity;
            }
        }
        if (sep && !bdate_true(sd)) {
            char *name = bdate_concat(datetype, "dateunknown");
            bdate_set(out, &set_capacity, BDATE_SET_FIELD, name, "1");
            free(name);
        }
        if (sep && !bdate_true(ed)) {
            char *name = bdate_concat(datetype, "enddateunknown");
            bdate_set(out, &set_capacity, BDATE_SET_FIELD, name, "1");
            free(name);
        }
        ok = bdate_parse_date(options, sd, &skind, &sdate, error);
        if (ok) {
            ok = bdate_parse_date(options, ed, &ekind, &edate, error);
        }
    }
    if (!ok) {
        free(sd);
        free(ed);
        free(datetype);
        bdate_free(&sdate);
        bdate_free(&edate);
        bdate_result_free(out);
        return false;
    }

    if (range_ok && unspec != NULL) {
        char *name = bdate_concat(datetype, "dateunspecified");
        bdate_set(out, &set_capacity, BDATE_SET_FIELD, name, unspec);
        free(name);
    }

    if (range_ok && skind != BDATE_UNDEF) {
        if (skind == BDATE_OBJECT) {
            char *name = bdate_concat(datetype, "datesplit");
            bdate_set(out, &set_capacity, BDATE_SET_FIELD, name, "1");
            free(name);
            bool is_date = strcmp(datetype, "") == 0;
            /* Overwriting warnings, only for the field 'date' */
            if (is_date && sdate.year != 0 && bdate_true(input->entry_year) &&
                (double)sdate.year != bdate_perl_num(input->entry_year)) {
                BStr w = {0};
                bstr_printf(&w, "Overwriting field 'year' with year value from field 'date' for entry '%s'", input->key);
                bdate_warn(out, &warning_capacity, true, bstr_take(&w));
            }
            if (is_date && !sdate.missing_month && bdate_true(input->entry_month) &&
                (double)sdate.month != bdate_perl_num(input->entry_month)) {
                BStr w = {0};
                bstr_printf(&w, "Overwriting field 'month' with month value from field 'date' for entry '%s'",
                            input->key);
                bdate_warn(out, &warning_capacity, true, bstr_take(&w));
            }
            const char *flags[4] = {"datejulian", "dateapproximate", "dateuncertain", NULL};
            bool starts[3] = {sdate.julian, sdate.approximate, sdate.uncertain};
            /* The end parser's state: clear after an empty end (init only), but _pre's flags stay set after an end
             * that failed to parse, and Biber still records them (bdate_parse_date leaves them in edate). */
            bool ends[3] = {edate.julian, edate.approximate, edate.uncertain};
            const char *end_flags[3] = {"enddatejulian", "enddateapproximate", "enddateuncertain"};
            for (int k = 0; k < 3; ++k) {
                if (starts[k]) {
                    char *n1 = bdate_concat(datetype, flags[k]);
                    bdate_set(out, &set_capacity, BDATE_SET_FIELD, n1, "1");
                    free(n1);
                }
                if (ends[k]) {
                    char *n2 = bdate_concat(datetype, end_flags[k]);
                    bdate_set(out, &set_capacity, BDATE_SET_FIELD, n2, "1");
                    free(n2);
                }
            }
            if (sdate.has_yeardivision && sdate.yeardivision != NULL) {
                char *n1 = bdate_concat(datetype, "yeardivision");
                bdate_set(out, &set_capacity, BDATE_SET_FIELD, n1, sdate.yeardivision);
                free(n1);
            }
            bdate_set_parts(out, &set_capacity, datetype, "", &sdate);
            if (!sdate.missing_time) {
                bdate_set_time(out, &set_capacity, datetype, "", &sdate);
            }
        } else {
            /* open ended range: the start date is defined but empty */
            char *n1 = bdate_concat(datetype, "year");
            bdate_set(out, &set_capacity, BDATE_SET_DATAFIELD, n1, "");
            free(n1);
        }
        if (sep) {
            if (ekind != BDATE_UNDEF) {
                if (ekind == BDATE_OBJECT) {
                    char *n1 = bdate_concat(datetype, "datesplit");
                    bdate_set(out, &set_capacity, BDATE_SET_FIELD, n1, "1");
                    free(n1);
                    bdate_set_parts(out, &set_capacity, datetype, "end", &edate);
                    if (edate.has_yeardivision && edate.yeardivision != NULL) {
                        char *n2 = bdate_concat(datetype, "endyeardivision");
                        bdate_set(out, &set_capacity, BDATE_SET_FIELD, n2, edate.yeardivision);
                        free(n2);
                        /* Biber's own legacy field name, misspelt as it is */
                        char *n3 = bdate_concat(datetype, "endseaason");
                        bdate_set(out, &set_capacity, BDATE_SET_FIELD, n3, edate.yeardivision);
                        free(n3);
                    }
                    if (!edate.missing_time) {
                        bdate_set_time(out, &set_capacity, datetype, "end", &edate);
                    }
                } else {
                    char *n1 = bdate_concat(datetype, "endyear");
                    bdate_set(out, &set_capacity, BDATE_SET_DATAFIELD, n1, "");
                    free(n1);
                }
            } else {
                BStr w = {0};
                bstr_printf(&w, "%s entry '%s' (%s): Invalid format '%s' of end date field '%s' - ignoring",
                            input->entrytype, input->key, input->datasource, date, field);
                bdate_warn(out, &warning_capacity, true, bstr_take(&w));
            }
        }
    } else {
        BStr w = {0};
        bstr_printf(&w, "%s entry '%s' (%s): Invalid format '%s' of date field '%s' - ignoring", input->entrytype,
                    input->key, input->datasource, date, field);
        bdate_warn(out, &warning_capacity, true, bstr_take(&w));
    }
    free(sd);
    free(ed);
    free(datetype);
    bdate_free(&sdate);
    bdate_free(&edate);
    return true;
}
