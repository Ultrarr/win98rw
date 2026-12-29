/* For the DirectMusic test and probe: its objects, and a DLS collection
 * made in memory. Needs tone.h.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef DMUSIC_H
#define DMUSIC_H

/* CoCreateInstance, and while OLE32 has no registry entries for these
 * classes, the class factory of the DLL itself */
static HRESULT create(REFCLSID c, const char *dll, REFIID r, void **o)
{
    HRESULT hr = CoCreateInstance(c, NULL, CLSCTX_INPROC_SERVER, r, o);
    if (SUCCEEDED(hr))
        return hr;
    HMODULE m = LoadLibraryA(dll);
    if (!m)
        return hr;
    HRESULT(WINAPI * get)(REFCLSID, REFIID, void **) =
        (HRESULT(WINAPI *)(REFCLSID, REFIID, void **))(void *)GetProcAddress(m, "DllGetClassObject");
    IClassFactory *f;
    if (!get || FAILED(hr = get(c, &IID_IClassFactory, (void **)&f)))
        return hr;
    hr = IClassFactory_CreateInstance(f, NULL, r, o);
    IClassFactory_Release(f);
    return hr;
}

/* a DLS level 1 collection: one instrument (bank 0, program 80) with one
 * region over all keys playing one looped wave, a sine of 12 samples at
 * 22050 Hz with its unity note at C4 */
#ifndef DLS_CAP
#define DLS_CAP 4096
#endif
static unsigned char dls[DLS_CAP];
static int dn;
static void put(unsigned v, int n) { while (n--) { dls[dn++] = (unsigned char)v; v >>= 8; } }
static void fcc(const char *s) { for (int i = 0; i < 4; i++) dls[dn++] = (unsigned char)s[i]; }
static int open_ck(const char *id, const char *type)
{
    fcc(id);
    int at = dn;
    put(0, 4);
    if (type)
        fcc(type);
    return at;
}
static void close_ck(int at)
{
    unsigned n = (unsigned)(dn - at - 4);
    dls[at] = (unsigned char)n;
    dls[at + 1] = (unsigned char)(n >> 8);
    dls[at + 2] = (unsigned char)(n >> 16);
    dls[at + 3] = (unsigned char)(n >> 24);
    if (n & 1)
        dls[dn++] = 0;
}

/* The SE port needs names and an articulation to download the instrument. */
static void sine_name(void)
{
    int info = open_ck("LIST", "INFO");
    int name = open_ck("INAM", NULL);
    fcc("Sin");                         /* including the terminator */
    close_ck(name);
    close_ck(info);
}

#define WAVE_N 1200
/* returns its size */
static int make_dls(void)
{
    int riff = open_ck("RIFF", "DLS ");
    int c = open_ck("colh", NULL);
    put(1, 4);
    close_ck(c);
    int lins = open_ck("LIST", "lins");
    int ins = open_ck("LIST", "ins ");
    c = open_ck("insh", NULL);
    put(1, 4);                              /* regions */
    put(0, 4);                              /* bank */
    put(80, 4);                             /* program */
    close_ck(c);
    int lrgn = open_ck("LIST", "lrgn");
    int rgn = open_ck("LIST", "rgn ");
    c = open_ck("rgnh", NULL);
    put(0, 2); put(127, 2); put(0, 2); put(127, 2); put(0, 2); put(0, 2);
    close_ck(c);
    c = open_ck("wsmp", NULL);
    put(20, 4); put(60, 2); put(0, 2); put(0, 4); put(0, 4); put(1, 4);
    put(16, 4); put(0, 4); put(0, 4); put(WAVE_N, 4);
    close_ck(c);
    c = open_ck("wlnk", NULL);
    put(0, 2); put(0, 2); put(1, 4); put(0, 4);
    close_ck(c);
    close_ck(rgn);
    close_ck(lrgn);
    int art = open_ck("LIST", "lart");
    c = open_ck("art1", NULL);
    put(8, 4); put(1, 4);               /* header size, one connection */
    put(0, 2); put(0, 2); put(1, 2);    /* constant gain */
    put(0, 2); put(0, 4);               /* no transform, 0 dB */
    close_ck(c);
    close_ck(art);
    sine_name();
    close_ck(ins);
    close_ck(lins);
    c = open_ck("ptbl", NULL);
    put(8, 4); put(1, 4); put(0, 4);
    close_ck(c);
    int wvpl = open_ck("LIST", "wvpl");
    int wave = open_ck("LIST", "wave");
    c = open_ck("fmt ", NULL);
    put(1, 2); put(1, 2); put(22050, 4); put(44100, 4); put(2, 2); put(16, 2);
    close_ck(c);
    c = open_ck("data", NULL);
    for (int i = 0; i < WAVE_N; i++)
        put((unsigned)(sine((unsigned)((i % 12) * 65536 / 12)) / 2), 2);
    close_ck(c);
    sine_name();
    close_ck(wave);
    close_ck(wvpl);
    close_ck(riff);
    return dn;
}

#endif
