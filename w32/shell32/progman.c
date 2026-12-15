/* SHELL32.DLL for win98rw: the Program Manager's DDE interface, which
 * the shell of Windows 95/98 still answers so that setup programs can make
 * their program group (docs/cleanroom/dde.md, "The shell's DDE server").
 *
 * ShellDDEInit(TRUE), called by SHELL.EXE when it starts, registers the
 * services PROGMAN, Folders and Shell with DDEML. A group is a folder
 * under the Start menu's Programs folder, an item a shell link (.lnk) in
 * it:
 *
 *   [CreateGroup(name[,path])]   the folder is made and becomes the
 *                                active group
 *   [ShowGroup(name,show)]       the group becomes the active group
 *   [AddItem(command[,name[,icon[,index[,x[,y[,dir[,hotkey[,minimized]]]]]]]])]
 *   [DeleteItem(name)] [ReplaceItem(name)] [DeleteGroup(name)]
 *   [Reload(name)] [ExitProgman(save)]   accepted, nothing to do
 *   [ViewFolder(path,...)] [ExploreFolder(path,...)]   the file manager
 *
 * and the requests "Groups" (the groups, one a line) and a group's name
 * (the group and its items, one a line), as text. There are no group
 * windows: a group shows as a submenu of Programs in the Start menu.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "shell.h"
#include <ddeml.h>

static DWORD dde_inst, dde_pid;
static HSZ hs_progman, hs_folders, hs_shell, hs_appprops, hs_groups;
static char active[MAX_PATH];           /* the active group's folder; empty: none yet */

static int ieq(const char *a, const char *b) { return !stricmp_(a, b); }

static void scat(char *d, const char *s, unsigned n)
{
    unsigned l = strlen(d);
    if (l < n)
        strncpy_(d + l, s, n - l);
}

static int num(const char *s)
{
    int v = 0, neg = 0;
    while (*s == ' ')
        s++;
    if (*s == '-') {
        neg = 1;
        s++;
    }
    for (; *s >= '0' && *s <= '9'; s++)
        v = v * 10 + (*s - '0');
    return neg ? -v : v;
}

/* --------------------------------------------------- groups as folders */

static int programs(char *out)
{
    return SHGetSpecialFolderPathA(NULL, out, CSIDL_PROGRAMS, TRUE);
}

/* a name as a file name: what a file name cannot hold becomes '_', as
 * Windows does it (a backslash too: a group is one folder) */
static int bad_char(char c) { return (u8)c < ' ' || strchr_("/:*?\"<>|\\", c) != NULL; }

static void clean(char *d, unsigned n, const char *s)
{
    unsigned k = 0;
    while (*s == ' ')
        s++;
    for (; *s && k + 1 < n; s++)
        d[k++] = bad_char(*s) ? '_' : *s;
    while (k && (d[k - 1] == ' ' || d[k - 1] == '.'))
        k--;                            /* no name ends with a space or a dot (".." is none) */
    d[k] = 0;
}

/* the folder of group name, under Programs; 0 when the name names nothing */
static int group_dir(const char *name, char *out)
{
    char part[MAX_PATH];
    clean(part, sizeof part, name);
    if (!part[0] || !programs(out))
        return 0;
    scat(out, "\\", MAX_PATH);
    scat(out, part, MAX_PATH);
    return 1;
}

static int make_dirs(const char *dir)
{
    char t[MAX_PATH];
    strncpy_(t, dir, sizeof t);
    for (char *p = t + 3; *p; p++)
        if (*p == '\\') {
            *p = 0;
            CreateDirectoryA(t, NULL);
            *p = '\\';
        }
    CreateDirectoryA(t, NULL);
    return is_dir_(t);
}

static void remove_tree(const char *dir, int depth)
{
    char pat[MAX_PATH], f[MAX_PATH];
    WIN32_FIND_DATAA fd;
    snprintf_(pat, sizeof pat, "%s\\*", dir);
    HANDLE h = FindFirstFileA(pat, &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (ieq(fd.cFileName, ".") || ieq(fd.cFileName, ".."))
                continue;
            snprintf_(f, sizeof f, "%s\\%s", dir, fd.cFileName);
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                if (depth < 8)
                    remove_tree(f, depth + 1);
            } else {
                SetFileAttributesA(f, FILE_ATTRIBUTE_NORMAL);
                DeleteFileA(f);
            }
        } while (FindNextFileA(h, &fd));
        FindClose(h);
    }
    RemoveDirectoryA(dir);
}

/* the link file of item name in the active group (Programs itself when
 * no group was made or shown: our choice). exact: the name as it is, for
 * the commands that look for an item; else made into a file name. */
static int item_file(const char *name, const char *ext, int exact, char *out)
{
    char n[MAX_PATH];
    clean(n, sizeof n, name);
    if (!n[0])
        return 0;
    if (exact) {
        for (const char *p = name; *p; p++)
            if (bad_char(*p))
                return 0;               /* no item has such a name */
        strncpy_(n, name, sizeof n);
    }
    if (!active[0] && !programs(active))
        return 0;
    snprintf_(out, MAX_PATH, "%s\\%s%s", active, n, ext);
    return 1;
}

/* ----------------------------------------------------------- AddItem */

static int is_file(const char *p)
{
    DWORD a = GetFileAttributesA(p);
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

/* the program that name means: the file itself, or one found as
 * programs are (the directories of PATH, .exe when it has no extension) */
static int program(const char *name, char *out)
{
    char *fp;
    if (is_file(name)) {
        strncpy_(out, name, MAX_PATH);
        return 1;
    }
    return SearchPathA(NULL, name, ".exe", MAX_PATH, out, &fp) != 0;
}

static int has_path(const char *s)
{
    return strchr_(s, '\\') || strchr_(s, '/') || strchr_(s, ':');
}

/* the last part of path p has an extension */
static int has_ext(const char *p)
{
    int dot = 0;
    for (; *p; p++)
        dot = *p == '.' ? 1 : *p == '\\' || *p == '/' ? 0 : dot;
    return dot;
}

/* A command line as Program Manager takes it: the program, then its
 * arguments. A path with spaces should be in quotes; one that is not is
 * found by trying each space in turn as the end of the path. A program
 * named without a path must be found (the directories programs are
 * looked for in, .exe when it has no extension); one named with a path
 * may be missing, as on Windows 9x: then the path ends at the first
 * space after a file name with an extension. 0: no such program. */
static int split_command(const char *cmd, char *path, char *args)
{
    char t[MAX_PATH];
    path[0] = args[0] = 0;
    while (*cmd == ' ')
        cmd++;
    if (*cmd == '"') {
        const char *e = cmd + 1;
        while (*e && *e != '"')
            e++;
        unsigned k = (unsigned)(e - cmd - 1);
        strncpy_(t, cmd + 1, k + 1 < sizeof t ? k + 1 : sizeof t);
        if (!program(t, path)) {
            if (!has_path(t))
                return 0;
            strncpy_(path, t, MAX_PATH);
        }
        if (*e)
            e++;
        while (*e == ' ')
            e++;
        strncpy_(args, e, MAX_PATH);
        return 1;
    }
    const char *end = NULL, *guess = NULL;
    for (const char *e = cmd; !end; e++) {
        if (*e && *e != ' ')
            continue;
        unsigned k = (unsigned)(e - cmd);
        strncpy_(t, cmd, k + 1 < sizeof t ? k + 1 : sizeof t);
        if (program(t, path))
            end = e;
        else if (!guess && has_path(t) && has_ext(t))
            guess = e;
        if (!*e)
            break;
    }
    if (!end) {
        if (!guess)
            return 0;
        end = guess;
        unsigned k = (unsigned)(end - cmd);
        strncpy_(path, cmd, k + 1 < MAX_PATH ? k + 1 : MAX_PATH);
    }
    while (*end == ' ')
        end++;
    strncpy_(args, end, MAX_PATH);
    return 1;
}

static int add_item(int argc, char **argv)
{
    if (argc < 1 || !argv[0][0])
        return 0;
    struct lnk_info *li = mem_alloc(sizeof *li);
    if (!li)
        return 0;
    if (!split_command(argv[0], li->path, li->args)) {
        mem_free(li);
        return 0;
    }
    /* the name: given, or the program's file name without its extension */
    char name[MAX_PATH], file[MAX_PATH];
    if (argc > 1 && argv[1][0]) {
        strncpy_(name, argv[1], sizeof name);
    } else {
        const char *b = li->path;
        for (const char *p = li->path; *p; p++)
            if (*p == '\\' || *p == '/' || *p == ':')
                b = p + 1;
        strncpy_(name, b, sizeof name);
        char *dot = NULL;
        for (char *p = name; *p; p++)
            if (*p == '.')
                dot = p;
        if (dot)
            *dot = 0;
    }
    strncpy_(li->desc, name, MAX_PATH);
    if (argc > 2 && argv[2][0]) {
        strncpy_(li->icon, argv[2], MAX_PATH);
        li->icon_idx = argc > 3 ? num(argv[3]) : 0;
    }
    if (argc > 6 && argv[6][0]) {
        strncpy_(li->dir, argv[6], MAX_PATH);
    } else {                            /* the program's own folder */
        strncpy_(li->dir, li->path, MAX_PATH);
        char *cut = NULL;
        for (char *p = li->dir; *p; p++)
            if (*p == '\\' || *p == '/')
                cut = p;
        if (cut)
            *(cut == li->dir + 2 && li->dir[1] == ':' ? cut + 1 : cut) = 0;
        else
            li->dir[0] = 0;
    }
    li->hotkey = argc > 7 ? (WORD)num(argv[7]) : 0;
    li->show = argc > 8 && num(argv[8]) ? SW_SHOWMINNOACTIVE : SW_SHOWNORMAL;
    int ok = item_file(name, ".lnk", 0, file) && make_dirs(active) && lnk_put(file, li);
    mem_free(li);
    if (ok)
        SHChangeNotify(SHCNE_CREATE, SHCNF_PATHA, file, NULL);
    return ok;
}

static int delete_item(const char *name)
{
    static const char *const exts[] = { ".lnk", ".pif", ".url" };
    char file[MAX_PATH];
    int found = 0;
    for (unsigned i = 0; i < sizeof exts / sizeof *exts; i++)
        if (item_file(name, exts[i], 1, file) && is_file(file)) {
            SetFileAttributesA(file, FILE_ATTRIBUTE_NORMAL);
            found |= DeleteFileA(file) != 0;
        }
    return found;
}

/* ------------------------------------------------------- the commands */

#define MAX_ARGS 12
struct cmd {
    char name[32];
    int argc;
    char *argv[MAX_ARGS];
};

static const char *spaces(const char *p)
{
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')
        p++;
    return p;
}

/* the command at *pp: "[Name(arg,arg...)]" or "[Name]". An argument is
 * in quotes ("" inside is one quote) or runs to the next comma or the
 * closing parenthesis and holds no square bracket; parentheses in pairs
 * inside it are part of it (our choice). buf of n bytes holds the
 * arguments. 1: parsed; 0: malformed; -1: the end of the commands. */
static int parse(const char **pp, struct cmd *c, char *buf, unsigned n)
{
    const char *p = spaces(*pp);
    unsigned k = 0, used = 0;
    memset(c, 0, sizeof *c);
    if (!*p)
        return -1;
    if (*p != '[')
        return 0;
    p = spaces(p + 1);
    while (*p && *p != '(' && *p != ']' && *p != ' ' && k + 1 < sizeof c->name)
        c->name[k++] = *p++;
    p = spaces(p);
    if (*p == '(') {
        p++;
        for (;;) {
            p = spaces(p);
            if (c->argc >= MAX_ARGS || used + 1 >= n)
                return 0;
            char *a = buf + used;
            unsigned len = 0;
            if (*p == '"') {
                for (p++; *p && !(*p == '"' && p[1] != '"'); p++) {
                    if (*p == '"')
                        p++;
                    if (used + len + 1 < n)
                        a[len++] = *p;
                }
                if (*p != '"')
                    return 0;
                p = spaces(p + 1);
            } else {
                int depth = 0;
                for (; *p && !(depth == 0 && (*p == ',' || *p == ')')); p++) {
                    if (*p == '[' || *p == ']')
                        return 0;
                    depth += *p == '(' ? 1 : *p == ')' ? -1 : 0;
                    if (used + len + 1 < n)
                        a[len++] = *p;
                }
                while (len && a[len - 1] == ' ')
                    len--;
            }
            a[len] = 0;
            used += len + 1;
            c->argv[c->argc++] = a;
            if (*p == ',') {
                p++;
                continue;
            }
            if (*p != ')')
                return 0;
            p++;
            break;
        }
    }
    p = spaces(p);
    if (*p != ']')
        return 0;
    *pp = p + 1;
    return 1;
}

static void open_folder(const char *dir)
{
    ShellExecuteA(NULL, "open", dir, NULL, NULL, SW_SHOWNORMAL);
}

static int run_command(struct cmd *c)
{
    char dir[MAX_PATH];
    const char *a0 = c->argc ? c->argv[0] : "";
    if (ieq(c->name, "CreateGroup")) {
        if (!group_dir(a0, dir) || !make_dirs(dir))
            return 0;
        strncpy_(active, dir, sizeof active);
        SHChangeNotify(SHCNE_MKDIR, SHCNF_PATHA, dir, NULL);
        return 1;
    }
    if (ieq(c->name, "ShowGroup")) {    /* the show state must be there, though no window takes it */
        if (c->argc < 2 || !group_dir(a0, dir) || !is_dir_(dir))
            return 0;
        strncpy_(active, dir, sizeof active);
        return 1;
    }
    if (ieq(c->name, "DeleteGroup")) {
        if (!group_dir(a0, dir) || !is_dir_(dir))
            return 0;
        remove_tree(dir, 0);
        if (ieq(active, dir))
            active[0] = 0;
        SHChangeNotify(SHCNE_RMDIR, SHCNF_PATHA, dir, NULL);
        return !is_dir_(dir);
    }
    if (ieq(c->name, "AddItem"))
        return add_item(c->argc, c->argv);
    if (ieq(c->name, "DeleteItem") || ieq(c->name, "ReplaceItem"))
        return delete_item(a0);
    if (ieq(c->name, "Reload") || ieq(c->name, "ExitProgman"))
        return 1;                       /* no group files to read again, and the shell stays */
    if (ieq(c->name, "ViewFolder") || ieq(c->name, "ExploreFolder")) {
        if (!is_dir_(a0))
            return 0;
        open_folder(a0);
        return 1;
    }
    return 0;
}

/* all the commands of one WM_DDE_EXECUTE, in turn; the first that fails
 * ends it */
static int execute(const char *text)
{
    char *buf = mem_alloc(4096);
    struct cmd c;
    int r, done = 0;
    if (!buf)
        return 0;
    dbgout("shell32: DDE %s\n", text);  /* in the log: what a setup program asked for */
    while ((r = parse(&text, &c, buf, 4096)) > 0 && (r = run_command(&c)) > 0)
        done++;
    if (r == 0)
        dbgout("shell32: DDE command %d (%s) failed\n", done + 1, c.name);
    mem_free(buf);
    return r < 0 && done > 0;
}

/* -------------------------------------------------------- the requests */

struct text { char *p; unsigned n, cap; };

static void put(struct text *t, const char *s)
{
    unsigned k = strlen(s);
    if (t->n + k + 1 > t->cap) {
        unsigned cap = (t->n + k + 1) * 2 + 256;
        char *q = mem_alloc(cap);
        if (!q)
            return;
        if (t->p)
            memcpy(q, t->p, t->n);
        mem_free(t->p);
        t->p = q;
        t->cap = cap;
    }
    memcpy(t->p + t->n, s, k + 1);
    t->n += k;
}

/* the groups: the folders in Programs, one a line */
static void list_groups(struct text *t, const char *dir)
{
    char pat[MAX_PATH];
    WIN32_FIND_DATAA fd;
    snprintf_(pat, sizeof pat, "%s\\*", dir);
    HANDLE h = FindFirstFileA(pat, &fd);
    if (h == INVALID_HANDLE_VALUE)
        return;
    do {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || fd.cFileName[0] == '.')
            continue;
        put(t, fd.cFileName);
        put(t, "\r\n");
    } while (FindNextFileA(h, &fd));
    FindClose(h);
}

/* a group: its line ("name",folder,number of items,show state), then a
 * line for each item ("name","command",directory,icon file,x,y,icon
 * index,hot key,minimized) */
static int list_group(struct text *t, const char *name)
{
    char dir[MAX_PATH], pat[MAX_PATH], f[MAX_PATH], line[MAX_PATH * 5];
    WIN32_FIND_DATAA fd;
    if (!group_dir(name, dir) || !is_dir_(dir))
        return 0;
    struct text items = { 0, 0, 0 };
    struct lnk_info *li = mem_alloc(sizeof *li);
    int count = 0;
    snprintf_(pat, sizeof pat, "%s\\*.lnk", dir);
    HANDLE h = li ? FindFirstFileA(pat, &fd) : INVALID_HANDLE_VALUE;
    if (h != INVALID_HANDLE_VALUE) {
        do {
            snprintf_(f, sizeof f, "%s\\%s", dir, fd.cFileName);
            memset(li, 0, sizeof *li);
            if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || !lnk_get(f, li))
                continue;
            char *dot = NULL;
            for (char *p = fd.cFileName; *p; p++)
                if (*p == '.')
                    dot = p;
            if (dot)
                *dot = 0;
            snprintf_(line, sizeof line, "\"%s\",\"%s%s%s\",%s,%s,%d,%d,%d,%d,%d\r\n", fd.cFileName, li->path,
                      li->args[0] ? " " : "", li->args, li->dir, li->icon[0] ? li->icon : li->path, count % 6 * 75,
                      count / 6 * 75, li->icon_idx, li->hotkey, li->show == SW_SHOWMINNOACTIVE);
            put(&items, line);
            count++;
        } while (FindNextFileA(h, &fd));
        FindClose(h);
    }
    mem_free(li);
    snprintf_(line, sizeof line, "\"%s\",%s,%d,%d\r\n", name, dir, count, SW_SHOWNORMAL);
    put(t, line);
    if (items.p)
        put(t, items.p);
    mem_free(items.p);
    return 1;
}

static HDDEDATA request(HSZ item, UINT fmt)
{
    char name[MAX_PATH], dir[MAX_PATH];
    struct text t = { 0, 0, 0 };
    if (fmt != CF_TEXT || !DdeQueryStringA(dde_inst, item, name, sizeof name, CP_WINANSI))
        return 0;
    dbgout("shell32: DDE request %s\n", name);
    put(&t, "");
    if (!DdeCmpStringHandles(item, hs_groups) || !DdeCmpStringHandles(item, hs_progman)) {
        if (programs(dir))
            list_groups(&t, dir);
    } else if (!list_group(&t, name)) {
        mem_free(t.p);
        return 0;
    }
    HDDEDATA d = t.p ? DdeCreateDataHandle(dde_inst, (LPBYTE)t.p, t.n + 1, 0, item, CF_TEXT, 0) : 0;
    mem_free(t.p);
    return d;
}

/* ----------------------------------------------------------- the server */

static int served(HSZ service, HSZ topic)
{
    return (!DdeCmpStringHandles(service, hs_progman) || !DdeCmpStringHandles(service, hs_folders) ||
            !DdeCmpStringHandles(service, hs_shell)) &&
           (!DdeCmpStringHandles(topic, hs_progman) || !DdeCmpStringHandles(topic, hs_appprops));
}

static HDDEDATA CALLBACK callback(UINT type, UINT fmt, HCONV conv, HSZ h1, HSZ h2, HDDEDATA data, ULONG_PTR d1,
                                  ULONG_PTR d2)
{
    switch (type) {
    case XTYP_CONNECT:                  /* h1: the topic, h2: the service */
        return (HDDEDATA)(UINT_PTR)served(h2, h1);
    case XTYP_WILDCONNECT: {
        HSZPAIR all[3] = { { hs_progman, hs_progman }, { hs_folders, hs_appprops }, { 0, 0 } }, out[3];
        int n = 0;
        for (int i = 0; i < 2; i++)
            if ((!h2 || !DdeCmpStringHandles(h2, all[i].hszSvc)) && (!h1 || !DdeCmpStringHandles(h1, all[i].hszTopic)))
                out[n++] = all[i];
        out[n].hszSvc = out[n].hszTopic = 0;
        return n ? DdeCreateDataHandle(dde_inst, (LPBYTE)out, (DWORD)(n + 1) * sizeof(HSZPAIR), 0, 0, 0, 0) : 0;
    }
    case XTYP_EXECUTE: {
        DWORD n = 0;
        const char *text = (const char *)DdeAccessData(data, &n);
        int ok = 0;
        char *copy = text && n ? mem_alloc(n + 1) : NULL;
        if (copy) {                     /* the commands end with a 0 here, whatever came */
            memcpy(copy, text, n);
            ok = execute(copy);
            mem_free(copy);
        }
        if (text)
            DdeUnaccessData(data);
        return (HDDEDATA)(UINT_PTR)(ok ? DDE_FACK : DDE_FNOTPROCESSED);
    }
    case XTYP_REQUEST:                  /* h1: the topic, h2: the item */
        return request(h2, fmt);
    }
    return 0;
}

/* The shell starts (TRUE) or ends (FALSE) its DDE server; on Windows
 * 95/98 Explorer calls this by ordinal 188. The server lives in the
 * calling thread, which must run a message loop. */
EXPORT void WINAPI ShellDDEInit(BOOL start)
{
    if (dde_inst && dde_pid != GetCurrentProcessId())
        dde_inst = 0;                   /* a shell that ended without saying so */
    if (!start) {
        if (dde_inst) {
            DdeNameService(dde_inst, 0, 0, DNS_UNREGISTER);
            DdeUninitialize(dde_inst);
        }
        dde_inst = 0;
        return;
    }
    if (dde_inst)
        return;
    DWORD inst = 0;
    if (DdeInitializeA(&inst, callback, APPCMD_FILTERINITS | CBF_FAIL_ADVISES | CBF_FAIL_POKES |
                       CBF_SKIP_REGISTRATIONS | CBF_SKIP_UNREGISTRATIONS | CBF_SKIP_CONNECT_CONFIRMS, 0) !=
        DMLERR_NO_ERROR)
        return;
    dde_inst = inst;
    dde_pid = GetCurrentProcessId();
    active[0] = 0;
    hs_progman = DdeCreateStringHandleA(inst, "PROGMAN", CP_WINANSI);
    hs_folders = DdeCreateStringHandleA(inst, "Folders", CP_WINANSI);
    hs_shell = DdeCreateStringHandleA(inst, "Shell", CP_WINANSI);
    hs_appprops = DdeCreateStringHandleA(inst, "AppProperties", CP_WINANSI);
    hs_groups = DdeCreateStringHandleA(inst, "Groups", CP_WINANSI);
    DdeNameService(inst, hs_progman, 0, DNS_REGISTER);
    DdeNameService(inst, hs_folders, 0, DNS_REGISTER);
    DdeNameService(inst, hs_shell, 0, DNS_REGISTER);
}
