/* SPDX-License-Identifier: GPL-2.0-or-later
 * INI files (SYSTEM.INI, WIN.INI): lookups for the kernel's Get_Profile_*
 * services and edits for the driver installer and the control panel. */
#ifndef COMMON_INI_H
#define COMMON_INI_H
#include <stdint.h>

/* Turns a loaded file into NUL-terminated lines in place: CR/LF and
 * trailing blanks become NULs. Lookups then work on the same buffer. */
void ini_prepare(char *buf, uint32_t len);

/* The value of key in [sec] of a prepared buffer (a pointer into it, with
 * leading blanks skipped), 0 if missing. With after (a value returned
 * before), the next entry with the same key in that section: this is how
 * device= lines are listed. */
const char *ini_get(const char *buf, uint32_t len, const char *sec, const char *key, const char *after);

/* The next entry with this key after the value at after (a pointer
 * ini_get or ini_next returned), within the same section; 0 if none. */
const char *ini_next(const char *buf, uint32_t len, const char *key, const char *after);

/* Edits a file's text and returns a new buffer (cfg_alloc, *outlen set),
 * 0 when out of memory. The entries are "key=value" lines; in old the value
 * may be "*" (any value). Like the UpdateInis directive of INF files:
 *   old 0, new given: adds new unless the same line is there already;
 *   old and new:      replaces the lines matching old with new (or adds it);
 *   old, new 0:       removes the lines matching old.
 * A missing section is appended. */
char *ini_update(const char *text, uint32_t len, const char *sec, const char *old,
                 const char *newe, uint32_t *outlen);

/* key=val in [sec], as WritePrivateProfileString does it on Windows 98: the
 * first section of that name and the first line with that key in it count,
 * other lines with the key stay (WININIT.INI has many NUL=). The key keeps
 * its spelling. val 0 removes the line. A new line goes after the
 * section's last one, a new section after the file's, with a blank line
 * between, both before the blank lines at the end; a file that did not end
 * with a line end still does not. */
char *ini_set(const char *text, uint32_t len, const char *sec, const char *key, const char *val,
              uint32_t *outlen);

#endif
