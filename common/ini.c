/* SPDX-License-Identifier: GPL-2.0-or-later
 * INI file lookups and edits (see ini.h). */
#include "ini.h"
#include "reg.h"

static int blank(char c) { return c == ' ' || c == '\t'; }

void ini_prepare(char *buf, uint32_t len)
{
    for (uint32_t i = 0; i < len; i++)
        if (buf[i] == '\r' || buf[i] == '\n' || buf[i] == 0x1A) {
            uint32_t j = i;
            while (j > 0 && blank(buf[j - 1]))
                buf[--j] = 0;
            buf[i] = 0;
        }
    if (len) {
        uint32_t j = len;
        while (j > 0 && blank(buf[j - 1]))
            buf[--j] = 0;
    }
}

/* [name] at s (after blanks)? */
static int is_section(const char *s, uint32_t n, const char *sec)
{
    if (n < 2 || s[0] != '[')
        return 0;
    uint32_t e = 1;
    while (e < n && s[e] != ']')
        e++;
    if (e >= n)
        return 0;
    uint32_t a = 1, b = e;
    while (a < b && blank(s[a])) a++;
    while (b > a && blank(s[b - 1])) b--;
    return sec ? cfg_strnicmp(s + a, sec, b - a) == 0 && !sec[b - a] : 1;
}

/* key of the line s[0..n): returns 1 and the value's start if it matches */
static int key_is(const char *s, uint32_t n, const char *key, uint32_t *val)
{
    uint32_t i = 0;
    while (i < n && blank(s[i])) i++;
    uint32_t ks = i;
    while (i < n && s[i] != '=') i++;
    if (i >= n)
        return 0;
    uint32_t ke = i;
    while (ke > ks && blank(s[ke - 1])) ke--;
    uint32_t kl = cfg_strlen(key);
    if (ke - ks != kl || cfg_strnicmp(s + ks, key, kl))
        return 0;
    i++;
    while (i < n && blank(s[i])) i++;
    *val = i;
    return 1;
}

const char *ini_get(const char *buf, uint32_t len, const char *sec, const char *key, const char *after)
{
    int in = 0, past = !after;
    for (uint32_t i = 0; i < len;) {
        const char *l = buf + i;
        uint32_t n = 0;
        while (i + n < len && l[n])
            n++;
        uint32_t s = 0;
        while (s < n && blank(l[s])) s++;
        if (l[s] == '[')
            in = is_section(l + s, n - s, sec);
        else if (in && l[s] != ';') {
            uint32_t v;
            if (key_is(l, n, key, &v)) {
                if (past)
                    return l + v;
                if (l + v == after)
                    past = 1;
            }
        }
        i += n + 1;
    }
    return 0;
}

const char *ini_next(const char *buf, uint32_t len, const char *key, const char *after)
{
    if (after < buf || after >= buf + len)
        return 0;
    uint32_t i = (uint32_t)(after - buf);
    while (i < len && buf[i])          /* to the end of that line */
        i++;
    for (i++; i < len;) {
        const char *l = buf + i;
        uint32_t n = 0;
        while (i + n < len && l[n])
            n++;
        uint32_t s = 0;
        while (s < n && blank(l[s])) s++;
        if (l[s] == '[')
            return 0;
        uint32_t v;
        if (l[s] != ';' && key_is(l, n, key, &v))
            return l + v;
        i += n + 1;
    }
    return 0;
}

/* --------------------------------------------------------------- edits */

struct buf { char *p; uint32_t n, cap; int bad; };

static void add(struct buf *b, const char *s, uint32_t n)
{
    if (b->bad)
        return;
    if (b->n + n + 1 > b->cap) {
        uint32_t cap = (b->n + n + 1) * 2 + 64;
        char *p = cfg_alloc(cap);
        if (!p) {
            b->bad = 1;
            return;
        }
        if (b->p)
            cfg_memcpy(p, b->p, b->n);
        cfg_free(b->p);
        b->p = p;
        b->cap = cap;
    }
    cfg_memcpy(b->p + b->n, s, n);
    b->n += n;
    b->p[b->n] = 0;
}

static void addz(struct buf *b, const char *s) { add(b, s, cfg_strlen(s)); }

/* Does the line match the entry "key=value" ("key=*": any value), or the
 * whole entry when it has no '='? */
static int matches(const char *l, uint32_t n, const char *e)
{
    uint32_t s = 0;
    while (s < n && blank(l[s])) s++;
    while (n > s && blank(l[n - 1])) n--;
    const char *eq = e;
    while (*eq && *eq != '=') eq++;
    if (!*eq) {
        uint32_t el = cfg_strlen(e);
        return n - s == el && !cfg_strnicmp(l + s, e, el);
    }
    char key[80];
    uint32_t kl = (uint32_t)(eq - e);
    while (kl && blank(e[kl - 1])) kl--;
    if (kl >= sizeof key)
        return 0;
    cfg_memcpy(key, e, kl);
    key[kl] = 0;
    uint32_t v;
    if (!key_is(l, n, key, &v))
        return 0;
    const char *ev = eq + 1;
    while (blank(*ev)) ev++;
    if (ev[0] == '*' && !ev[1])
        return 1;
    uint32_t el = cfg_strlen(ev);
    while (el && blank(ev[el - 1])) el--;
    return n - v == el && !cfg_strnicmp(l + v, ev, el);
}

char *ini_update(const char *text, uint32_t len, const char *sec, const char *old,
                 const char *newe, uint32_t *outlen)
{
    struct buf b = { 0, 0, 0, 0 };
    int in = 0, found_sec = 0, done = !newe;
    if (old && !*old)
        old = 0;
    if (newe && !*newe)
        newe = 0, done = 1;
    /* the line just after the section's last entry: insert there */
    uint32_t i = 0;
    int have = 0;
    if (!old && newe) {         /* is the line there already? */
        int in2 = 0;
        for (uint32_t j = 0; j < len;) {
            uint32_t n = 0;
            while (j + n < len && text[j + n] != '\n') n++;
            uint32_t m = n;
            if (m && text[j + m - 1] == '\r') m--;
            uint32_t s = 0;
            while (s < m && blank(text[j + s])) s++;
            if (s < m && text[j + s] == '[')
                in2 = is_section(text + j + s, m - s, sec);
            else if (in2 && matches(text + j, m, newe))
                have = 1;
            j += n + 1;
        }
        if (have)
            done = 1;
    }
    uint32_t pend = 0;          /* blank lines held back at a section's end */
    while (i < len) {
        uint32_t n = 0;
        while (i + n < len && text[i + n] != '\n') n++;
        uint32_t full = i + n < len ? n + 1 : n;
        uint32_t m = n;
        if (m && text[i + m - 1] == '\r') m--;
        const char *l = text + i;
        uint32_t s = 0;
        while (s < m && blank(l[s])) s++;
        if (s < m && l[s] == '[') {
            if (in && !done) {
                addz(&b, newe);
                addz(&b, "\r\n");
                done = 1;
            }
            if (pend) {
                add(&b, text + i - pend, pend);
                pend = 0;
            }
            in = is_section(l + s, m - s, sec);
            found_sec |= in;
            add(&b, l, full);
        } else if (in && s == m) {
            pend += full;       /* keep blank lines after the new entry */
        } else {
            if (pend) {
                add(&b, text + i - pend, pend);
                pend = 0;
            }
            if (in && old && s < m && l[s] != ';' && matches(l, m, old)) {
                if (newe && !done) {
                    addz(&b, newe);
                    addz(&b, "\r\n");
                    done = 1;
                }
            } else
                add(&b, l, full);
        }
        i += full;
    }
    if (in && !done) {
        if (b.n && b.p[b.n - 1] != '\n')
            addz(&b, "\r\n");
        addz(&b, newe);
        addz(&b, "\r\n");
        done = 1;
    }
    if (pend)
        add(&b, text + len - pend, pend);
    if (!found_sec && !done) {
        if (b.n && b.p[b.n - 1] != '\n')
            addz(&b, "\r\n");
        addz(&b, "[");
        addz(&b, sec);
        addz(&b, "]\r\n");
        addz(&b, newe);
        addz(&b, "\r\n");
    }
    if (!b.p && !b.bad)
        add(&b, "", 0);
    if (b.bad) {
        cfg_free(b.p);
        return 0;
    }
    *outlen = b.n;
    return b.p;
}

char *ini_set(const char *text, uint32_t len, const char *sec, const char *key, const char *val,
              uint32_t *outlen)
{
    struct buf b = { 0, 0, 0, 0 };
    int in = 0, found_sec = 0, found = 0;
    uint32_t end = 0;           /* after the last line that is not blank: of the section or the file */
    uint32_t i = 0, m = 0, full = 0;
    for (; i < len; i += full) {
        const char *l = text + i;
        uint32_t n = 0, s = 0, v;
        while (i + n < len && l[n] != '\n') n++;
        full = i + n < len ? n + 1 : n;
        m = n;
        if (m && l[m - 1] == '\r') m--;
        while (s < m && blank(l[s])) s++;
        if (s == m)
            continue;
        if (l[s] == '[') {
            if (in)
                break;
            in = found_sec = is_section(l + s, m - s, sec);
        } else if (in && l[s] != ';' && key_is(l, m, key, &v)) {
            found = 1;
            break;
        }
        end = i + full;
    }
    int open = end && text[end - 1] != '\n';     /* the last line has no end */
    if (found) {
        uint32_t s = 0, k = 0;
        if (val) {
            while (blank(text[i + s])) s++;
            while (text[i + k] != '=') k++;
            while (k > s && blank(text[i + k - 1])) k--;
            add(&b, text, i);
            add(&b, text + i + s, k - s);
            addz(&b, "=");
            addz(&b, val);
            add(&b, text + i + m, len - i - m);
        } else {
            uint32_t to = i;
            if (text[i + full - 1] != '\n') {   /* the last line: the one before is open then */
                if (to && text[to - 1] == '\n') to--;
                if (to && text[to - 1] == '\r') to--;
            }
            add(&b, text, to);
            add(&b, text + i + full, len - i - full);
        }
    } else if (!val)
        add(&b, text, len);
    else {
        add(&b, text, end);
        if (open)
            addz(&b, "\r\n");
        if (!found_sec) {
            if (end)
                addz(&b, "\r\n");
            addz(&b, "[");
            addz(&b, sec);
            addz(&b, "]\r\n");
        }
        addz(&b, key);
        addz(&b, "=");
        addz(&b, val);
        if (!open)
            addz(&b, "\r\n");
        add(&b, text + end, len - end);
    }
    if (b.bad) {
        cfg_free(b.p);
        return 0;
    }
    *outlen = b.n;
    return b.p;
}
