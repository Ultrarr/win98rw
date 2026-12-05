/* SPDX-License-Identifier: GPL-2.0-or-later
 * Windows 95/98 INF files: sections of lines, each with an optional key
 * and comma-separated fields; %strings% from [Strings] are substituted,
 * quotes removed, comments and line continuations handled. */
#ifndef DRVINST_INF_H
#define DRVINST_INF_H

struct inf_line {
    char *key;                  /* text left of '=', or 0 */
    int nf;
    char **f;                   /* fields (right of '=', or the whole line) */
    char *raw;                  /* the line after substitution, for messages */
};

struct inf_sect {
    char *name;
    int n;
    struct inf_line *l;
};

struct inf {
    int n;
    struct inf_sect *s;
    char *dir;                  /* directory of the file, with a trailing \ or / */
    char *path;
};

/* Directory ids (LDIDs, %10% ...): the caller maps them to paths. */
typedef const char *(*inf_dirid_fn)(int id, void *ctx);

struct inf *inf_load(const char *path, inf_dirid_fn dirid, void *ctx);
void inf_free(struct inf *inf);
struct inf_sect *inf_section(struct inf *inf, const char *name);
/* First field of the line with this key in a section, or 0. */
const char *inf_value(struct inf *inf, const char *sect, const char *key);
/* Names in INF and DOS configuration files compare without case. */
int inf_ieq(const char *a, const char *b);

#endif
