/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Run on a disposable disk only. Write diagnostic records to QEMU E9. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

static void note(const char *s)
{
    while (*s)
        __asm__ volatile ("outb %0, $0xe9" :: "a"(*s++));
}

static void check(int ok)
{
    if (!ok) {
        char s[90];
        wsprintfA(s, "FILECTRL FAIL error=%lu\r\n", GetLastError());
        note(s);
        ExitProcess(1);
    }
}

static unsigned char fill[32768];
static void profile(const char *path, unsigned length)
{
    HANDLE f = CreateFileA(path, GENERIC_WRITE, 0, NULL, CREATE_NEW, 0, NULL);
    check(f != INVALID_HANDLE_VALUE);
    DWORD n;
    for (unsigned i=0;i<sizeof fill;i++)
        fill[i]=";x\r\n"[i%4];
    for (unsigned offset=0;offset<length;offset+=sizeof fill) {
        unsigned want=length-offset;
        if (want>sizeof fill)
            want=sizeof fill;
        check(WriteFile(f,fill,want,&n,NULL) && n==want);
    }
    static const char tail[]="[probe]\r\nvalue=ok\r\n";
    check(WriteFile(f,tail,sizeof tail-1,&n,NULL) && n==sizeof tail-1 && CloseHandle(f));
    char value[32], text[180];
    SetLastError(74565);
    n=GetPrivateProfileStringA("probe","value","missing",value,sizeof value,path);
    DWORD err=GetLastError();
    wsprintfA(text,"FILECTRL read pad=%lu n=%lu value=%s err=%lu\r\n",length,n,value,err);
    note(text);
    SetLastError(74565);
    BOOL ok=WritePrivateProfileStringA("probe","value","changed",path);
    err=GetLastError();
    n=GetPrivateProfileStringA("probe","value","missing",value,sizeof value,path);
    wsprintfA(text,"FILECTRL write pad=%lu ok=%u err=%lu n=%lu value=%s\r\n",length,!!ok,err,n,value);
    note(text);
    SetLastError(74565);
    ok=WritePrivateProfileSectionA("probe","value=section\0",path);
    err=GetLastError();
    n=GetPrivateProfileStringA("probe","value","missing",value,sizeof value,path);
    wsprintfA(text,"FILECTRL section pad=%lu ok=%u err=%lu n=%lu value=%s\r\n",length,!!ok,err,n,value);
    note(text);
}

static void run(char *cmd)
{
    STARTUPINFOA si = { .cb = sizeof si };
    PROCESS_INFORMATION pi;
    char buf[120],line[150];
    lstrcpyA(buf,cmd);
    check(CreateProcessA(NULL,buf,NULL,NULL,FALSE,0,NULL,"C:\\",&si,&pi));
    DWORD code;
    check(WaitForSingleObject(pi.hProcess,120000)==WAIT_OBJECT_0 && GetExitCodeProcess(pi.hProcess,&code));
    wsprintfA(line,"FILECTRL child %s code=%lu\r\n",cmd,code);
    note(line);
    check(CloseHandle(pi.hThread) && CloseHandle(pi.hProcess));
}

void WINAPI start(void)
{
    note("FILECTRL begin\r\n");
    profile("C:\\H02TINY.INI",0);
    profile("C:\\H02MID.INI",32768);
    profile("C:\\H02BIG.INI",524288);
    run("C:\\WRITEC.EXE write");
    run("C:\\WRITEC.EXE verify");
    run("C:\\LOADTEST.EXE");
    note("FILECTRL done\r\n");
    ExitProcess(0);
}
