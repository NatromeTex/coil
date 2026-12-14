/* Cron expressions as Spring's CronExpression has them: "second minute hour
 * day-of-month month day-of-week", and @hourly and the like. In the C that is
 * also C++: the compiler checks @Scheduled with it, and programs run it. */
#ifndef COIL_BOOT_CRON_H
#define COIL_BOOT_CRON_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef struct {
    uint64_t second, minute, hour, day, month, weekday; /* bit n: n matches. weekday: 0 is Sunday */
    bool last_day;        /* L, or L-n */
    int last_offset;
    bool last_workday;    /* LW */
    int workday;          /* nW; 0: none */
    uint64_t last_of;     /* bit n: the month's last weekday n (5L) */
    int nth_weekday, nth; /* 5#2: the second Friday; nth 0: none */
} coil_cron;

typedef struct {
    const char *name;
    int min, max;
    const char *const *words; /* for min, min + 1, ... */
} coil_cron_field;

static inline char coil_cron_up(char c) { return c >= 'a' && c <= 'z' ? (char)(c - 'a' + 'A') : c; }

static inline bool coil_cron_number(const coil_cron_field *f, const char **s, const char *end, int *out) {
    const char *p = *s;
    if (p < end && *p >= '0' && *p <= '9') {
        int v = 0;
        while (p < end && *p >= '0' && *p <= '9' && v < 1000) v = v * 10 + (*p++ - '0');
        *s = p;
        *out = v;
        return v >= f->min && v <= f->max;
    }
    for (int i = 0; f->words && f->words[i]; i++) {
        if (end - p >= 3 && coil_cron_up(p[0]) == f->words[i][0] && coil_cron_up(p[1]) == f->words[i][1] &&
            coil_cron_up(p[2]) == f->words[i][2]) {
            *s = p + 3;
            *out = f->min + i;
            return true;
        }
    }
    return false;
}

/* "*", "5", "1-5", "0/15", "MON-FRI/2", and lists of them. */
static inline bool coil_cron_list(const coil_cron_field *f, const char *s, const char *end, uint64_t *bits) {
    for (;;) {
        int from = f->min, to = f->max, step = 1;
        if (s < end && (*s == '*' || (*s == '?' && (f->max == 31 || f->max == 7)))) {
            s++;
        } else {
            if (!coil_cron_number(f, &s, end, &from)) return false;
            to = from;
            if (s < end && *s == '-') {
                s++;
                if (!coil_cron_number(f, &s, end, &to)) return false;
                if (f->max == 7 && to == 0) to = 7; /* SAT-SUN */
                if (to < from) return false;
            } else if (s < end && *s == '/') {
                to = f->max;
            }
        }
        if (s < end && *s == '/') {
            s++;
            step = 0;
            while (s < end && *s >= '0' && *s <= '9' && step < 1000) step = step * 10 + (*s++ - '0');
            if (step < 1) return false;
        }
        for (int v = from; v <= to; v += step) *bits |= (uint64_t)1 << v;
        if (s == end) return true;
        if (*s++ != ',') return false;
    }
}

/* The forms that depend on the month: L, L-3, LW, 15W, 5L, MON#2. */
static inline bool coil_cron_special(coil_cron *c, const coil_cron_field *f, bool weekday, const char *s,
                                     const char *end) {
    int v = 0;
    if (!weekday && coil_cron_up(*s) == 'L') {
        if (end - s == 2 && coil_cron_up(s[1]) == 'W') return c->last_workday = true;
        if (end - s > 1) {
            if (s[1] != '-') return false;
            s += 2;
            if (!coil_cron_number(f, &s, end, &v) || s != end || v > 30) return false;
        }
        c->last_offset = v;
        return c->last_day = true;
    }
    if (!coil_cron_number(f, &s, end, &v)) return false;
    if (!weekday) {
        c->workday = v;
        return end - s == 1 && coil_cron_up(*s) == 'W';
    }
    v %= 7;
    if (end - s == 1 && coil_cron_up(*s) == 'L') {
        c->last_of |= (uint64_t)1 << v;
        return true;
    }
    if (end - s != 2 || *s != '#' || s[1] < '1' || s[1] > '5') return false;
    c->nth_weekday = v;
    c->nth = s[1] - '0';
    return true;
}

/* On failure writes why to `error`. */
static inline bool coil_cron_parse(const char *text, coil_cron *c, char *error, size_t size) {
    static const char *const months[] = {"JAN", "FEB", "MAR", "APR", "MAY", "JUN", "JUL",
                                         "AUG", "SEP", "OCT", "NOV", "DEC", NULL};
    static const char *const days[] = {"SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT", NULL};
    static const coil_cron_field fields[6] = {
        {"second", 0, 59, NULL},       {"minute", 0, 59, NULL},  {"hour", 0, 23, NULL},
        {"day of month", 1, 31, NULL}, {"month", 1, 12, months}, {"day of week", 0, 7, days},
    };
    static const char *const macros[][2] = {
        {"@yearly", "0 0 0 1 1 *"},  {"@annually", "0 0 0 1 1 *"}, {"@monthly", "0 0 0 1 * *"},
        {"@weekly", "0 0 0 * * 0"},  {"@daily", "0 0 0 * * *"},    {"@midnight", "0 0 0 * * *"},
        {"@hourly", "0 0 * * * *"},
    };
    const char *from[6] = {0}, *to[6] = {0}, *s = text;
    int n = 0;
    memset(c, 0, sizeof *c);
    for (size_t i = 0; i < sizeof macros / sizeof macros[0]; i++) {
        if (strcmp(text, macros[i][0]) == 0) s = macros[i][1];
    }
    for (;;) {
        while (*s == ' ' || *s == '\t') s++;
        if (!*s) break;
        if (n < 6) from[n] = s;
        while (*s && *s != ' ' && *s != '\t') s++;
        if (n < 6) to[n] = s;
        n++;
    }
    if (n != 6) {
        snprintf(error, size, "Cron expression must consist of 6 fields (found %d in \"%s\")", n, text);
        return false;
    }
    uint64_t *bits[6] = {&c->second, &c->minute, &c->hour, &c->day, &c->month, &c->weekday};
    for (int i = 0; i < 6; i++) {
        if (coil_cron_list(&fields[i], from[i], to[i], bits[i])) continue;
        if ((i == 3 || i == 5) && coil_cron_special(c, &fields[i], i == 5, from[i], to[i])) continue;
        snprintf(error, size, "'%.*s' is not valid for the %s in cron expression \"%s\"", (int)(to[i] - from[i]),
                 from[i], fields[i].name, text);
        return false;
    }
    if (c->weekday >> 7 & 1) c->weekday |= 1; /* 7 is Sunday, too */
    return true;
}

/* Does it run on this day? `weekday` is the date's, `length` the month's. Both
 * the day of the month and that of the week must match, as in Spring. */
static inline bool coil_cron_day(const coil_cron *c, int month, int day, int length, int weekday) {
    if (!(c->month >> month & 1)) return false;
    if (c->last_day) {
        if (day != length - c->last_offset) return false;
    } else if (c->last_workday || c->workday) {
        /* The closest day from Monday to Friday, in the same month. */
        if (c->workday > length) return false;
        int d = c->last_workday ? length : c->workday;
        int w = ((weekday + d - day) % 7 + 7) % 7;
        if (w == 6) d = d == 1 ? 3 : d - 1;
        else if (w == 0) d = d == length ? d - 2 : d + 1;
        if (day != d) return false;
    } else if (!(c->day >> day & 1)) {
        return false;
    }
    if (c->last_of) return (c->last_of >> weekday & 1) && day + 7 > length;
    if (c->nth) return weekday == c->nth_weekday && (day - 1) / 7 + 1 == c->nth;
    return c->weekday >> weekday & 1;
}

#endif
