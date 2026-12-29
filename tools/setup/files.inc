/* SPDX-License-Identifier: GPL-2.0-or-later */
#define MAXFILE 24000U
#define FIRST_PATH "WINDOWS\\SETUP.1ST"

enum { NEW, SAME, REPLACE };

struct item {
    char kind;
    u32 size, crc;
    char path[80];
};

static FILE *list;
static int marker_pending;
static u8 __far status[MAXFILE + 1];
static char old_dir[16];        /* W98RWOLD.nnn */

static void list_open(void)
{
    marker_pending = 1;
    if (list)
        rewind(list);
    else
        list = fopen("\\SETUP\\SETUP.LST", "r");
    if (!list)
        stop("The setup medium is damaged", "SETUP.LST cannot be read.");
}

static int list_next(struct item *it)
{
    static char b[120];
    char *p;
    if (!fgets(b, sizeof b, list))
        return 0;
    p = strpbrk(b, "\r\n");
    if (p)
        *p = 0;
    it->kind = b[0];
    p = b + 2;
    if (b[0] == 'F') {
        it->size = strtoul(p, &p, 10);
        it->crc = strtoul(p, &p, 16);
        p++;
    }
    if (strlen(p) >= sizeof it->path)
        return 0;
    strcpy(it->path, p);
    return 1;
}

/* Treat the generated first-start file like a final entry on the medium.
 * It takes part in the preview, backup and undo even on a second install. */
static int install_next(struct item *it)
{
    if (list_next(it)) {
        if (it->kind == 'M' || !stricmp(it->path, FIRST_PATH))
            return 0;                    /* reserved for the generated file */
        return 1;
    }
    if (!marker_pending || !feof(list) || ferror(list))
        return 0;
    marker_pending = 0;
    it->kind = 'M';
    it->size = 0;
    strcpy(it->path, FIRST_PATH);
    return 1;
}

static void target_path(char *b, const char *path)
{
    sprintf(b, "%c:\\%s", target->letter, path);
}

static char why[200];

/* the directories above a file or directory in the target's "path" */
static void make_parents(char *path)
{
    char *p;
    for (p = path + 3; (p = strchr(p, '\\')) != 0; p++) {
        *p = 0;
        mkdir(path);
        *p = '\\';
    }
}

/* path (from the root) to the folder of old files, or back */
static int move_old(const char *path, int back)
{
    static char a[100], b[100];
    unsigned at = 0;
    int rc;
    target_path(a, path);
    sprintf(b, "%c:\\%s\\%s", target->letter, old_dir, path);
    if (!back)
        make_parents(b);
    /* DOS does not rename a read-only file everywhere; it gets its
     * attributes again afterwards */
    _dos_getfileattr(back ? b : a, &at);
    _dos_setfileattr(back ? b : a, _A_NORMAL);
    rc = back ? rename(b, a) : rename(a, b);
    _dos_setfileattr(rc ? (back ? b : a) : (back ? a : b), at & (_A_RDONLY | _A_HIDDEN | _A_SYSTEM | _A_ARCH));
    return rc;
}

/* Only remove files we actually created. A failed open may have left
 * the destination untouched. Keep sector failures separate from files. */
enum { BAD_FILES = 1, BAD_BOOT = 2, BAD_MBR = 4, CREATED = 8 };

static int undo(u16 n)
{
    static struct item it;
    static char p[100];
    u16 i = 0;
    int bad = 0;
    page("undo", "Putting back what was changed", "Please wait");
    list_open();
    while (i < n && install_next(&it)) {
        if (it.kind != 'F' && it.kind != 'M')
            continue;
        if (status[i] & CREATED) {
            target_path(p, it.path);
            if (_dos_setfileattr(p, _A_NORMAL))
                bad |= BAD_FILES;
            if (unlink(p))
                bad |= BAD_FILES;
        }
        if ((status[i] & ~CREATED) == REPLACE && move_old(it.path, 1))
            bad |= BAD_FILES;
        i++;
    }
    return i == n ? bad : bad | BAD_FILES;
}

static void failed(u16 n, int bad)
{
    static char t[600];
    bad |= undo(n);
    sprintf(t, "%s\n\n%s\n%s\n%s\n\nBackup folder: \\%s", why,
            bad & BAD_FILES ? "File rollback incomplete. Check the old files before restarting."
                            : "Copied files removed and replaced files restored.",
            bad & BAD_BOOT ? "WARNING: the partition boot sector could not be restored." : "",
            bad & BAD_MBR ? "WARNING: the master boot record could not be restored." : "", old_dir);
    flush_disks();
    trace("SETUP: rollback files=%d boot=%d mbr=%d", !!(bad & BAD_FILES), !!(bad & BAD_BOOT), !!(bad & BAD_MBR));
    trace("SETUP: failed: %s", why);
    stop("win98rw is not installed", t);
}
