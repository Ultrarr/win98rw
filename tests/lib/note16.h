/* The log of a 16-bit probe: what is in line goes to the file as one line.
 * SPDX-License-Identifier: GPL-2.0-or-later */
static void note(void)
{
    if (log_file != HFILE_ERROR) {
        _lwrite(log_file, line, lstrlen(line));
        _lwrite(log_file, "\r\n", 2);
    }
}
