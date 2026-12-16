#include <windows.h>
#include <stdio.h>
typedef WORD (WINAPI *LL16)(LPCSTR);
typedef DWORD (WINAPI *GPA16)(WORD, LPCSTR);
typedef void *(WINAPI *MSL)(DWORD);
static FILE *f;
static void outs(const char *s)
{
    if (f) { fputs(s, f); fflush(f); }
    for (; *s; s++) { unsigned char c = *s; __asm__ volatile("outb %0, $0xe9" :: "a"(c)); }
}
static void dump(MSL mapsl, const char *n, DWORD sp)
{
    char b[160];
    unsigned char *p = sp ? mapsl(sp) : NULL;
    int k = sprintf(b, "%s %08lx:", n, (unsigned long)sp);
    for (int i = 0; p && i < 8; i++) k += sprintf(b + k, " %02x", p[i]);
    strcat(b, "\r\n");
    outs(b);
}
static void *k32ord(HMODULE m, unsigned ord)
{
    unsigned char *b = (unsigned char *)m;
    IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(b + ((IMAGE_DOS_HEADER *)b)->e_lfanew);
    IMAGE_EXPORT_DIRECTORY *e = (IMAGE_EXPORT_DIRECTORY *)(b + nt->OptionalHeader.DataDirectory[0].VirtualAddress);
    DWORD *f = (DWORD *)(b + e->AddressOfFunctions);
    if (ord < e->Base || ord - e->Base >= e->NumberOfFunctions) return NULL;
    return b + f[ord - e->Base];
}
int main(int argc, char **argv)
{
    char b[200];
    f = fopen("C:\\NEFIX.LOG", "w");
    HMODULE k = GetModuleHandleA("KERNEL32.DLL");
    LL16 ll = (LL16)k32ord(k, 35);
    GPA16 gpa = (GPA16)k32ord(k, 37);
    MSL mapsl = (MSL)GetProcAddress(k, "MapSL");
    sprintf(b, "NEFIX: ll %p gpa %p mapsl %p\r\n", ll, gpa, mapsl); outs(b);
    if (!ll || !gpa || !mapsl) return 1;
    WORD hk = ll("KERNEL");
    WORD h = ll(argc > 1 ? argv[1] : "C:\\NEFIX.DLL");
    sprintf(b, "NEFIX: kernel %x dll %x\r\n", hk, h); outs(b);
    if (h < 32) return 2;
    DWORD gv = gpa(hk, (LPCSTR)3), ga = gpa(hk, (LPCSTR)15), gvn = gpa(hk, "GETVERSION");
    DWORD u32 = gpa(h, (LPCSTR)1), c16 = gpa(h, (LPCSTR)2), tg = gpa(h, (LPCSTR)3);
    sprintf(b, "NEFIX: KERNEL.3 %08lx KERNEL.15 %08lx GETVERSION %08lx target %08lx u32 %08lx c16 %08lx\r\n",
            gv, ga, gvn, tg, u32, c16); outs(b);
    static const char *nm[] = { "s0 t11 imp", "s1 t11 int", "s2 t13 imp", "s3 t3 imp", "s4 t11 add", "s5 t11 name", "s6 t13 int", "s7 t11 GA" };
    for (int i = 0; i < 8; i++) dump(mapsl, nm[i], u32 + 8 * i);
    dump(mapsl, "t0 t11 imp16", c16);
    dump(mapsl, "t1 t13 imp16", c16 + 8);
    outs("NEFIX: END\r\n");
    if (f) fclose(f);
    return 0;
}
