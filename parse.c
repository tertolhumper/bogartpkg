#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include "catalog.h"
#include "parse.h"

static void copy_out(char *out, size_t outlen, const char *value)
{
    if (!out || outlen == 0)
        return;

    if (!value)
        value = "";

    size_t len = strlen(value);

    if (len >= outlen)
        len = outlen - 1;

    memcpy(out, value, len);
    out[len] = '\0';
}

static const char *skip_ws(const char *p)
{
    while (*p && isspace((unsigned char)*p))
        p++;

    return p;
}

static const char *json_string_end(const char *p)
{
    if (!p || *p != '"')
        return NULL;

    p++;

    while (*p) {
        if (*p == '\\') {
            if (!p[1])
                return NULL;
            p += 2;
        } else if (*p == '"') {
            return p + 1;
        } else {
            p++;
        }
    }

    return NULL;
}

static const char *json_object_end(const char *p)
{
    if (!p || *p != '{')
        return NULL;

    unsigned int depth = 0;

    while (*p) {
        if (*p == '"') {
            p = json_string_end(p);
            if (!p)
                return NULL;
            continue;
        }

        if (*p == '{') {
            depth++;
        } else if (*p == '}') {
            if (depth == 0)
                return NULL;

            depth--;

            if (depth == 0)
                return p + 1;
        }

        p++;
    }

    return NULL;
}

static int json_get_string(const char *obj, const char *end,
                           const char *key, char *out, size_t outlen)
{
    if (!obj || !end || !key || !out || outlen == 0)
        return 0;

    out[0] = '\0';

    size_t keylen = strlen(key);
    const char *p = obj;

    while (p < end && *p) {
        if (*p != '"') {
            p++;
            continue;
        }

        const char *key_end = json_string_end(p);

        if (!key_end || key_end > end)
            return 0;

        if ((size_t)(key_end - p - 2) == keylen &&
            memcmp(p + 1, key, keylen) == 0) {
            const char *value = skip_ws(key_end);

            if (value >= end || *value != ':')
                return 0;

            value = skip_ws(value + 1);

            if (value >= end || *value != '"')
                return 0;

            const char *value_end = json_string_end(value);

            if (!value_end || value_end > end)
                return 0;

            size_t len = (size_t)(value_end - value - 2);

            if (len >= outlen)
                len = outlen - 1;

            memcpy(out, value + 1, len);
            out[len] = '\0';

            return 1;
        }

        p = key_end;
    }

    return 0;
}

static int compare_numeric(const char *a, const char *b)
{
    while (*a == '0')
        a++;

    while (*b == '0')
        b++;

    size_t alen = 0;
    size_t blen = 0;

    while (isdigit((unsigned char)a[alen]))
        alen++;

    while (isdigit((unsigned char)b[blen]))
        blen++;

    if (alen != blen)
        return alen > blen ? 1 : -1;

    int cmp = memcmp(a, b, alen);

    return cmp > 0 ? 1 : cmp < 0 ? -1 : 0;
}

void split_porg(const char *entry, char *name, char *ver, size_t len)
{
    if (!name || !ver || len == 0)
        return;

    name[0] = '\0';
    ver[0] = '\0';

    if (!entry)
        return;

    const char *us = strchr(entry, '_');

    if (us && isdigit((unsigned char)us[1])) {
        size_t nl = (size_t)(us - entry);

        if (nl >= len)
            nl = len - 1;

        memcpy(name, entry, nl);
        name[nl] = '\0';
        copy_out(ver, len, us + 1);
        return;
    }

    int has_digit = 0;

    for (const char *p = entry; *p; p++) {
        if (isdigit((unsigned char)*p)) {
            has_digit = 1;
            break;
        }
    }

    if (!has_digit) {
        copy_out(name, len, entry);
        return;
    }

    const char *candidates[64];
    size_t nc = 0;

    for (const char *p = entry; *p; p++) {
        if (*p != '-')
            continue;

        const char *v = p + 1;

        if (isdigit((unsigned char)*v) ||
            (*v == 'v' && isdigit((unsigned char)v[1])) ||
            (*v == 'r' && isdigit((unsigned char)v[1]))) {
            if (nc < sizeof(candidates) / sizeof(candidates[0]))
                candidates[nc++] = p;
        }
    }

    if (nc == 0) {
        const char *p = entry;

        while (*p && !isdigit((unsigned char)*p))
            p++;

        if (*p && p != entry) {
            size_t nl = (size_t)(p - entry);

            if (nl >= len)
                nl = len - 1;

            memcpy(name, entry, nl);
            name[nl] = '\0';
            copy_out(ver, len, p);
        } else {
            copy_out(name, len, entry);
        }

        return;
    }

    const char *best = NULL;

    for (size_t i = nc; i > 0; i--) {
        const char *candidate = candidates[i - 1];

        if (!isdigit((unsigned char)candidate[-1])) {
            best = candidate;
            break;
        }
    }

    if (!best)
        best = candidates[nc - 1];

    size_t nl = (size_t)(best - entry);

    if (nl >= len)
        nl = len - 1;

    memcpy(name, entry, nl);
    name[nl] = '\0';

    const char *vs = best + 1;

    if ((*vs == 'v' || *vs == 'r') &&
        isdigit((unsigned char)vs[1]))
        vs++;

    copy_out(ver, len, vs);

    char *dash = strrchr(ver, '-');

    if (dash && dash[1]) {
        int all_digits = 1;

        for (char *p = dash + 1; *p; p++) {
            if (!isdigit((unsigned char)*p)) {
                all_digits = 0;
                break;
            }
        }

        if (all_digits) {
            *dash = '\0';
        } else {
            size_t first_len = (size_t)(dash - ver);

            if (first_len == strlen(dash + 1) &&
                memcmp(ver, dash + 1, first_len) == 0)
                *dash = '\0';
        }
    }
}

void parse_ver(const char *json, char *out, size_t outlen)
{
    if (!json || !out || outlen == 0)
        return;

    out[0] = '\0';

    const char *results = strstr(json, "\"results\"");

    if (!results) {
        copy_out(out, outlen, "NOT_FOUND");
        return;
    }

    const char *arr = strchr(results, '[');

    if (!arr) {
        copy_out(out, outlen, "NOT_FOUND");
        return;
    }

    char best_ver[MAX_LEN] = "";
    const char *p = arr + 1;

    while (*p && *p != ']') {
        p = skip_ws(p);

        if (*p == ']')
            break;

        if (*p != '{') {
            p++;
            continue;
        }

        const char *end = json_object_end(p);

        if (!end)
            break;

        char ver[MAX_LEN] = "";
        char arch[MAX_LEN] = "";

        if (json_get_string(p, end, "pkgver", ver, sizeof(ver))) {
            json_get_string(p, end, "arch", arch, sizeof(arch));

            if (strcmp(arch, "x86_64") == 0) {
                copy_out(best_ver, sizeof(best_ver), ver);
                break;
            }

            if (!best_ver[0])
                copy_out(best_ver, sizeof(best_ver), ver);
        }

        p = end;
    }

    copy_out(out, outlen, best_ver[0] ? best_ver : "NOT_FOUND");
}

void parse_gh_ver(const char *json, char *out, size_t outlen)
{
    if (!json || !out || outlen == 0)
        return;

    out[0] = '\0';

    const char *pr = strstr(json, "\"prerelease\"");

    if (pr) {
        pr = strchr(pr, ':');

        if (pr) {
            pr = skip_ws(pr + 1);

            if (strncmp(pr, "true", 4) == 0 &&
                (pr[4] == ',' || pr[4] == '}' ||
                 isspace((unsigned char)pr[4]))) {
                copy_out(out, outlen, "NOT_FOUND");
                return;
            }
        }
    }

    const char *tag = strstr(json, "\"tag_name\"");

    if (!tag) {
        copy_out(out, outlen, "NOT_FOUND");
        return;
    }

    tag = strchr(tag, ':');

    if (!tag) {
        copy_out(out, outlen, "NOT_FOUND");
        return;
    }

    tag = skip_ws(tag + 1);

    if (*tag != '"') {
        copy_out(out, outlen, "NOT_FOUND");
        return;
    }

    const char *end = json_string_end(tag);

    if (!end) {
        copy_out(out, outlen, "NOT_FOUND");
        return;
    }

    size_t len = (size_t)(end - tag - 2);

    if (len >= outlen)
        len = outlen - 1;

    memcpy(out, tag + 1, len);
    out[len] = '\0';

    if (out[0] == 'v')
        memmove(out, out + 1, strlen(out));
}

static int is_prerelease(const char *s)
{
    static const char *marks[] = {
        "-dev", "-alpha", "-beta", "-pre", "-rc",
        "alpha", "beta", NULL
    };

    for (size_t i = 0; marks[i]; i++) {
        if (strstr(s, marks[i]))
            return 1;
    }

    for (const char *p = s; *p; p++) {
        if (p > s &&
            p[0] == 'r' &&
            p[1] == 'c' &&
            isdigit((unsigned char)p[2]) &&
            isdigit((unsigned char)p[-1]))
            return 1;
    }

    return 0;
}

void parse_gh_tag_ver(const char *json, char *out,
                      size_t outlen, const char *prefix)
{
    if (!json || !out || outlen == 0)
        return;

    out[0] = '\0';

    const char *arr = strchr(json, '[');

    if (!arr) {
        copy_out(out, outlen, "NOT_FOUND");
        return;
    }

    const char *p = arr + 1;
    size_t prefix_len = prefix ? strlen(prefix) : 0;

    while (*p && *p != ']') {
        const char *tag = strstr(p, "\"name\"");

        if (!tag)
            break;

        tag = strchr(tag, ':');

        if (!tag)
            break;

        tag = skip_ws(tag + 1);

        if (*tag != '"')
            break;

        const char *end = json_string_end(tag);

        if (!end)
            break;

        size_t len = (size_t)(end - tag - 2);

        if (len >= MAX_LEN)
            len = MAX_LEN - 1;

        char candidate[MAX_LEN];

        memcpy(candidate, tag + 1, len);
        candidate[len] = '\0';

        if ((!prefix ||
             strncmp(candidate, prefix, prefix_len) == 0) &&
            !is_prerelease(candidate)) {
            copy_out(out, outlen, candidate);

            char *digit = out;

            while (*digit && !isdigit((unsigned char)*digit))
                digit++;

            if (digit > out &&
                digit[-1] == '-' &&
                isalpha((unsigned char)out[0])) {
                int valid_name = 1;

                for (char *c = out; c < digit - 1; c++) {
                    if (!isalpha((unsigned char)*c) &&
                        *c != '-' && *c != '_') {
                        valid_name = 0;
                        break;
                    }
                }

                if (valid_name)
                    memmove(out, digit, strlen(digit) + 1);
            }

            if (out[0] == 'v')
                memmove(out, out + 1, strlen(out));

            return;
        }

        p = end;
    }

    copy_out(out, outlen, "NOT_FOUND");
}

void parse_gh_reftag_ver(const char *json, char *out,
                         size_t outlen, const char *prefix)
{
    if (!json || !out || outlen == 0)
        return;

    out[0] = '\0';

    char best[MAX_LEN] = "";
    size_t prefix_len = prefix ? strlen(prefix) : 0;
    const char *p = json;

    while (*p) {
        const char *tag = strstr(p, "\"refs/tags/");

        if (!tag)
            break;

        tag += 11;

        const char *end = json_string_end(tag - 1);

        if (!end)
            break;

        size_t len = (size_t)(end - tag - 1);

        if (len >= MAX_LEN) {
            p = end;
            continue;
        }

        char candidate[MAX_LEN];

        memcpy(candidate, tag, len);
        candidate[len] = '\0';

        if ((!prefix ||
             strncmp(candidate, prefix, prefix_len) == 0) &&
            !is_prerelease(candidate)) {
            const char *cv = candidate + prefix_len;
            const char *bv = best[0] ? best + prefix_len : best;

            if (cv[0] && isdigit((unsigned char)cv[0])) {
                if (!best[0] || ver_cmp(cv, bv) > 0)
                    copy_out(best, sizeof(best), candidate);
            }
        }

        p = end;
    }

    copy_out(out, outlen, best[0] ? best : "NOT_FOUND");
}

void ver_clean(const char *in, char *out, size_t n)
{
    if (!out || n == 0)
        return;

    if (!in) {
        out[0] = '\0';
        return;
    }

    copy_out(out, n, in);

    if (strncmp(out, "Release_", 8) == 0) {
        memmove(out, out + 8, strlen(out + 8) + 1);

        for (char *p = out; *p; p++) {
            if (*p == '_')
                *p = '.';
        }

        return;
    }

    if ((out[0] == 'v' || out[0] == 'n') &&
        isdigit((unsigned char)out[1]))
        memmove(out, out + 1, strlen(out));

    if (strncmp(out, "go", 2) == 0 &&
        isdigit((unsigned char)out[2]))
        memmove(out, out + 2, strlen(out + 2) + 1);

    char *c = strchr(out, '+');

    if (c)
        *c = '\0';

    const char *pre_suffixes[] = {
        "-pre", "-alpha", "-beta", "-rc",
        "-lts-lgpl", "-lts", NULL
    };

    for (size_t i = 0; pre_suffixes[i]; i++) {
        char *s = strstr(out, pre_suffixes[i]);

        if (s) {
            *s = '\0';
            break;
        }
    }

    char *d = strrchr(out, '-');

    if (d && d[1]) {
        int all_digits = 1;

        for (char *x = d + 1; *x; x++) {
            if (!isdigit((unsigned char)*x)) {
                all_digits = 0;
                break;
            }
        }

        if (all_digits)
            *d = '\0';
    }
}

int ver_cmp(const char *a, const char *b)
{
    char av[MAX_LEN];
    char bv[MAX_LEN];

    ver_clean(a, av, sizeof(av));
    ver_clean(b, bv, sizeof(bv));

    const char *ap = av;
    const char *bp = bv;

    while (*ap || *bp) {
        while (*ap == '.')
            ap++;

        while (*bp == '.')
            bp++;

        if (!*ap && !*bp)
            return 0;

        if (!*ap)
            return -1;

        if (!*bp)
            return 1;

        const char *ae = ap;
        const char *be = bp;

        while (*ae && *ae != '.')
            ae++;

        while (*be && *be != '.')
            be++;

        int a_numeric = isdigit((unsigned char)*ap);
        int b_numeric = isdigit((unsigned char)*bp);
        int cmp;

        if (a_numeric && b_numeric) {
            cmp = compare_numeric(ap, bp);
        } else {
            size_t alen = (size_t)(ae - ap);
            size_t blen = (size_t)(be - bp);
            size_t minlen = alen < blen ? alen : blen;

            cmp = memcmp(ap, bp, minlen);

            if (!cmp)
                cmp = alen > blen ? 1 : alen < blen ? -1 : 0;
        }

        if (cmp)
            return cmp > 0 ? 1 : -1;

        ap = ae;
        bp = be;
    }

    return 0;
}

void parse_archgit_ver(const char *json, char *out, size_t outlen)
{
    if (!json || !out || outlen == 0)
        return;

    out[0] = '\0';

    const char *name = strstr(json, "\"name\"");

    if (!name) {
        copy_out(out, outlen, "NOT_FOUND");
        return;
    }

    name = strchr(name, ':');

    if (!name) {
        copy_out(out, outlen, "NOT_FOUND");
        return;
    }

    name = skip_ws(name + 1);

    if (*name != '"') {
        copy_out(out, outlen, "NOT_FOUND");
        return;
    }

    const char *end = json_string_end(name);

    if (!end) {
        copy_out(out, outlen, "NOT_FOUND");
        return;
    }

    size_t len = (size_t)(end - name - 2);

    if (len >= MAX_LEN)
        len = MAX_LEN - 1;

    char tag[MAX_LEN];

    memcpy(tag, name + 1, len);
    tag[len] = '\0';

    char *p = tag;
    char *first_dash = strchr(p, '-');

    if (first_dash) {
        int all_digits = 1;

        for (char *c = p; c < first_dash; c++) {
            if (!isdigit((unsigned char)*c)) {
                all_digits = 0;
                break;
            }
        }

        if (all_digits)
            p = first_dash + 1;
    }

    char *last_dash = strrchr(p, '-');

    if (last_dash && last_dash[1]) {
        int all_digits = 1;

        for (char *c = last_dash + 1; *c; c++) {
            if (!isdigit((unsigned char)*c)) {
                all_digits = 0;
                break;
            }
        }

        if (all_digits)
            *last_dash = '\0';
    }

    copy_out(out, outlen, p[0] ? p : "NOT_FOUND");
}
