/* QZTEST.EXE - DirectShow checks for win98rw's QUARTZ.DLL (stage DX-9):
 * the filter graph manager made through COM (CoCreateInstance after
 * DllRegisterServer), RenderFile of the test videos, IMediaControl's
 * states, IMediaEventEx (the event handle, GetEvent, WaitForCompletion,
 * the notify window), IMediaSeeking and IMediaPosition (duration,
 * positions, a run to a stop position, seeking while paused),
 * IBasicVideo (sizes, rectangles, the picture after a run by CRC against
 * DrawDib's decoding), IVideoWindow (an owned child window, full screen
 * mode, the window going away with the graph) and IBasicAudio. Then
 * AMSTREAM.DLL: CVID.AVI as a multimedia stream into a DirectDraw surface
 * frame by frame (IDirectDrawStreamSample::Update), its sound played,
 * the end of the stream, a seek, the pictures by CRC. The sound of its
 * runs is in QEMU's recording with AVITEST's. MP3 files and one in a WAV
 * file: a run of each, and their sound as samples (IAudioMediaStream).
 *
 * Imports QUARTZ and AMSTREAM only through OLE32, and DDRAW, AVIFIL32,
 * MSVFW32, USER32, GDI32 and KERNEL32; runs on Windows 98 with DirectX Media too (there QUARTZ
 * is registered already and it writes QZTEST.LOG). "QZTEST /T" runs the
 * checks and exits. The exit code is the failed check, 0 = pass.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define COBJMACROS
#define STRSAFE_NO_DEPRECATE
#include <windows.h>
#include <vfw.h>
#include <dshow.h>
#include <ddraw.h>
#include <mmstream.h>
#include <amstream.h>
#include <ddstream.h>
#define TEST "QZTEST"
#define TEST_SCREEN
static char home[MAX_PATH];             /* the directory we started in */
#define TEST_CLEANUP if (home[0]) SetCurrentDirectoryA(home)
#include "lib/test.h"
#include "lib/crc.h"

static HWND win;

/* frame k of CVID.AVI as DrawDib gives it in a 32-bit DIB: what the
 * graph's picture must be after a run to k */
static unsigned expected_crc(LONG k)
{
    PAVISTREAM s;
    if (AVIStreamOpenFromFileA(&s, "CVID.AVI", streamtypeVIDEO, 0, OF_READ, NULL))
        return 0;
    struct { BITMAPINFOHEADER h; RGBQUAD p[256]; } in;
    LONG n = sizeof in, bytes, samples;
    AVIStreamReadFormat(s, 0, &in, &n);
    HDRAWDIB dd = DrawDibOpen();
    HDC dc = GetDC(win);
    void *buf = HeapAlloc(GetProcessHeap(), 0, 65536), *bits;
    for (LONG i = 0; i <= k; i++) {
        AVIStreamRead(s, i, 1, buf, 65536, &bytes, &samples);
        in.h.biSizeImage = (DWORD)bytes;
        DrawDibDraw(dd, dc, 0, 0, -1, -1, &in.h, buf, 0, 0, -1, -1, (i ? DDF_NOTKEYFRAME : 0) | DDF_HURRYUP);
    }
    ReleaseDC(win, dc);
    BITMAPINFO bi;
    memset(&bi, 0, sizeof bi);
    bi.bmiHeader.biSize = sizeof bi.bmiHeader;
    bi.bmiHeader.biWidth = 160;
    bi.bmiHeader.biHeight = 120;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    HDC mem = CreateCompatibleDC(NULL);
    HBITMAP bm = CreateDIBSection(mem, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
    SelectObject(mem, bm);
    DrawDibDraw(dd, mem, 0, 0, -1, -1, &in.h, NULL, 0, 0, -1, -1, DDF_UPDATE);
    GdiFlush();
    unsigned c = crc32(bits, 160 * 120 * 4);
    DeleteDC(mem);
    DeleteObject(bm);
    DrawDibClose(dd);
    HeapFree(GetProcessHeap(), 0, buf);
    AVIStreamRelease(s);
    return c;
}

/* frame k of CVID.AVI as IGetFrame gives it, drawn by DrawDib into a
 * 32-bit DIB: what AMSTREAM must put in a 32-bit surface */
static unsigned getframe_crc(LONG k)
{
    PAVISTREAM s;
    if (AVIStreamOpenFromFileA(&s, "CVID.AVI", streamtypeVIDEO, 0, OF_READ, NULL))
        return 0;
    PGETFRAME gf = AVIStreamGetFrameOpen(s, NULL);
    BITMAPINFOHEADER *bi = gf ? AVIStreamGetFrame(gf, k) : NULL;
    unsigned c = 0;
    if (bi) {
        BITMAPINFO b;
        void *bits;
        memset(&b, 0, sizeof b);
        b.bmiHeader.biSize = sizeof b.bmiHeader;
        b.bmiHeader.biWidth = 160;
        b.bmiHeader.biHeight = 120;
        b.bmiHeader.biPlanes = 1;
        b.bmiHeader.biBitCount = 32;
        HDC mem = CreateCompatibleDC(NULL);
        HBITMAP bm = CreateDIBSection(mem, &b, DIB_RGB_COLORS, &bits, NULL, 0);
        SelectObject(mem, bm);
        HDRAWDIB dd = DrawDibOpen();
        DrawDibDraw(dd, mem, 0, 0, 160, 120, bi, (BYTE *)bi + bi->biSize + bi->biClrUsed * sizeof(RGBQUAD), 0, 0,
                    160, 120, 0);
        GdiFlush();
        c = crc32(bits, 160 * 120 * 4);
        DrawDibClose(dd);
        DeleteDC(mem);
        DeleteObject(bm);
    }
    if (gf)
        AVIStreamGetFrameClose(gf);
    AVIStreamRelease(s);
    return c;
}

/* the events until EC_COMPLETE, taking messages, as a game's loop does */
static long wait_event(IMediaEventEx *me, DWORD ms, int *notified)
{
    DWORD t0 = GetTickCount();
    while (GetTickCount() - t0 < ms) {
        MSG m;
        while (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE)) {
            if (m.message == WM_APP && m.lParam == 77 && notified)
                (*notified)++;
            DispatchMessageA(&m);
        }
        long code;
        LONG_PTR a, b;
        while (IMediaEventEx_GetEvent(me, &code, &a, &b, 0) == S_OK) {
            IMediaEventEx_FreeEventParams(me, code, a, b);
            if (code == EC_COMPLETE || code == EC_USERABORT || code == EC_ERRORABORT)
                return code;
        }
        Sleep(10);
    }
    return -1;
}

struct qz {
    IGraphBuilder *gb;
    IMediaControl *mc;
    IMediaEventEx *me;
    IMediaSeeking *ms;
    IMediaPosition *mp;
    IVideoWindow *vw;
    IBasicVideo *bv;
    IBasicAudio *ba;
};

static void graph_new(struct qz *q)
{
    HRESULT r = CoCreateInstance(&CLSID_FilterGraph, NULL, CLSCTX_INPROC_SERVER, &IID_IGraphBuilder, (void **)&q->gb);
    CHECK(r == S_OK && q->gb, "CoCreateInstance(CLSID_FilterGraph): %x", r);
    CHECK(IGraphBuilder_QueryInterface(q->gb, &IID_IMediaControl, (void **)&q->mc) == S_OK &&
          IGraphBuilder_QueryInterface(q->gb, &IID_IMediaEventEx, (void **)&q->me) == S_OK &&
          IGraphBuilder_QueryInterface(q->gb, &IID_IMediaSeeking, (void **)&q->ms) == S_OK &&
          IGraphBuilder_QueryInterface(q->gb, &IID_IMediaPosition, (void **)&q->mp) == S_OK &&
          IGraphBuilder_QueryInterface(q->gb, &IID_IVideoWindow, (void **)&q->vw) == S_OK &&
          IGraphBuilder_QueryInterface(q->gb, &IID_IBasicVideo, (void **)&q->bv) == S_OK &&
          IGraphBuilder_QueryInterface(q->gb, &IID_IBasicAudio, (void **)&q->ba) == S_OK,
          "the graph's interfaces");
}

static void graph_free(struct qz *q)
{
    IBasicAudio_Release(q->ba);
    IBasicVideo_Release(q->bv);
    IVideoWindow_Release(q->vw);
    IMediaPosition_Release(q->mp);
    IMediaSeeking_Release(q->ms);
    IMediaEventEx_Release(q->me);
    IMediaControl_Release(q->mc);
    CHECK(IGraphBuilder_Release(q->gb) == 0, "the last Release");
}

/* the filter mapper: a filter with one pin and one type, as a codec's
 * DllRegisterServer registers it, and out again */
static void test_mapper(void)
{
    static const char key[] = "CLSID\\{57393872-0001-11D0-9B6D-0000C0781BC3}";
    CLSID filter = { 0x57393872, 1, 0x11D0, { 0x9B, 0x6D, 0, 0, 0xC0, 0x78, 0x1B, 0xC3 } };
    char pins[80], name[64];
    LONG n = sizeof name;
    HKEY k;
    IFilterMapper *fm = NULL;
    HRESULT r = CoCreateInstance(&CLSID_FilterMapper, NULL, CLSCTX_INPROC_SERVER, &IID_IFilterMapper, (void **)&fm);
    CHECK(r == S_OK && fm, "CoCreateInstance(CLSID_FilterMapper): %x", r);
    CHECK(IFilterMapper_RegisterFilter(fm, filter, L"QZTEST filter", MERIT_NORMAL) == S_OK, "RegisterFilter");
    CHECK(IFilterMapper_RegisterPin(fm, filter, L"Input", TRUE, FALSE, FALSE, FALSE, CLSID_NULL, NULL) == S_OK,
          "RegisterPin");
    CHECK(IFilterMapper_RegisterPinType(fm, filter, L"Input", MEDIATYPE_Video, MEDIASUBTYPE_RGB24) == S_OK,
          "RegisterPinType");
    CHECK(RegQueryValueA(HKEY_CLASSES_ROOT, key, name, &n) == ERROR_SUCCESS && !lstrcmpA(name, "QZTEST filter"),
          "the filter's name in the registry");
    wsprintfA(pins, "%s\\Pins\\Input\\Types", key);
    CHECK(RegOpenKeyA(HKEY_CLASSES_ROOT, pins, &k) == ERROR_SUCCESS, "the pin's types in the registry");
    CHECK(RegEnumKeyA(k, 0, name, sizeof name) == ERROR_SUCCESS &&
          !lstrcmpiA(name, "{73646976-0000-0010-8000-00AA00389B71}"), "the major type in the registry");
    RegCloseKey(k);
    CHECK(IFilterMapper_UnregisterPin(fm, filter, L"Input") == S_OK, "UnregisterPin");
    CHECK(RegOpenKeyA(HKEY_CLASSES_ROOT, pins, &k) != ERROR_SUCCESS, "the pin after UnregisterPin");
    CHECK(IFilterMapper_UnregisterFilter(fm, filter) == S_OK, "UnregisterFilter");
    wsprintfA(pins, "Filter\\%s", key + 6);
    CHECK(RegOpenKeyA(HKEY_CLASSES_ROOT, pins, &k) != ERROR_SUCCESS, "the filter after UnregisterFilter");
    CHECK(IFilterMapper_Release(fm) == 0, "the mapper's last Release");
    note("filter mapper: ok");
}

/* CVID.AVI in a child window of ours */
static void test_cvid(void)
{
    struct qz q;
    graph_new(&q);
    IMediaFilter *mf;
    IEnumFilters *ef;
    CHECK(IGraphBuilder_QueryInterface(q.gb, &IID_IMediaFilter, (void **)&mf) == S_OK, "IMediaFilter");
    IMediaFilter_Release(mf);
    long w, h, code;
    CHECK(IBasicVideo_GetVideoSize(q.bv, &w, &h) == E_NOINTERFACE, "no video before RenderFile");
    HRESULT r = IGraphBuilder_RenderFile(q.gb, L"NOFILE.AVI", NULL);
    CHECK(FAILED(r), "RenderFile of a file that is not there: %x", r);
    r = IGraphBuilder_RenderFile(q.gb, L"CVID.AVI", NULL);
    CHECK(r == S_OK, "RenderFile(CVID.AVI): %x", r);
    CHECK(IGraphBuilder_EnumFilters(q.gb, &ef) == S_OK, "EnumFilters");
    IEnumFilters_Release(ef);

    /* what the graph says about the file */
    LONGLONG d = 0, cur = -1, stop = 0;
    REFTIME t = 0;
    OAFilterState st = -1;
    CHECK(IBasicVideo_GetVideoSize(q.bv, &w, &h) == S_OK && w == 160 && h == 120, "video size %dx%d", w, h);
    CHECK(IBasicVideo_get_AvgTimePerFrame(q.bv, &t) == S_OK && t > 0.0999 && t < 0.1001, "time per frame");
    CHECK(IMediaSeeking_GetDuration(q.ms, &d) == S_OK && d == 10000000, "duration %d", (int)d);
    CHECK(IMediaSeeking_IsFormatSupported(q.ms, &TIME_FORMAT_MEDIA_TIME) == S_OK, "media time");
    CHECK(IMediaSeeking_GetPositions(q.ms, &cur, &stop) == S_OK && cur == 0 && stop == d, "positions at the start");
    CHECK(IMediaPosition_get_Duration(q.mp, &t) == S_OK && t > 0.999 && t < 1.001, "IMediaPosition duration");
    CHECK(IMediaControl_GetState(q.mc, 0, &st) == S_OK && st == State_Stopped, "stopped after RenderFile");
    long vis = 1;
    CHECK(IVideoWindow_get_Visible(q.vw, &vis) == S_OK && vis == OAFALSE, "the window is hidden before a run");

    /* the window: a child of ours */
    CHECK(IVideoWindow_put_Owner(q.vw, (OAHWND)win) == S_OK &&
          IVideoWindow_put_WindowStyle(q.vw, WS_CHILD | WS_CLIPSIBLINGS) == S_OK &&
          IVideoWindow_SetWindowPosition(q.vw, 200, 10, 160, 120) == S_OK, "owner, style, position");
    long l, tp, ww, hh;
    CHECK(IVideoWindow_GetWindowPosition(q.vw, &l, &tp, &ww, &hh) == S_OK && l == 200 && tp == 10 && ww == 160 &&
          hh == 120, "window position %d,%d %dx%d", l, tp, ww, hh);
    HWND vw = GetWindow(win, GW_CHILD);
    CHECK(vw != NULL, "the video window is our child");
    CHECK(IBasicVideo_GetDestinationPosition(q.bv, &l, &tp, &ww, &hh) == S_OK && l == 0 && tp == 0 && ww == 160 &&
          hh == 120 && IBasicVideo_IsUsingDefaultDestination(q.bv) == S_OK, "default destination");
    CHECK(IBasicAudio_put_Volume(q.ba, -600) == S_OK && IBasicAudio_get_Volume(q.ba, &l) == S_OK && l == -600,
          "volume");
    CHECK(IBasicAudio_put_Volume(q.ba, 0) == S_OK && IBasicAudio_put_Volume(q.ba, 1) == E_INVALIDARG, "volume range");

    /* a run to the end */
    OAEVENT ev;
    int notified = 0;
    CHECK(IMediaEventEx_GetEventHandle(q.me, &ev) == S_OK && ev, "event handle");
    CHECK(IMediaEventEx_SetNotifyWindow(q.me, (OAHWND)win, WM_APP, 77) == S_OK, "notify window");
    CHECK(IMediaEventEx_WaitForCompletion(q.me, 0, &code) == VFW_E_WRONG_STATE, "WaitForCompletion when stopped");
    DWORD t0 = GetTickCount();
    CHECK(IMediaControl_Run(q.mc) == S_OK, "Run");
    CHECK(IMediaControl_GetState(q.mc, 100, &st) == S_OK && st == State_Running, "running");
    CHECK(IVideoWindow_get_Visible(q.vw, &vis) == S_OK && vis == OATRUE, "AutoShow on Run");
    CHECK(WaitForSingleObject((HANDLE)ev, 8000) == WAIT_OBJECT_0, "the event handle while it plays");
    DWORD ms = GetTickCount() - t0;
    CHECK(ms >= 800 && ms < 8000, "a run of 1 s took %d ms", (int)ms);
    CHECK(IMediaEventEx_WaitForCompletion(q.me, 0, &code) == S_OK && code == EC_COMPLETE, "WaitForCompletion");
    CHECK(wait_event(q.me, 2000, &notified) == EC_COMPLETE && notified, "EC_COMPLETE and the window message");
    CHECK(WaitForSingleObject((HANDLE)ev, 0) == WAIT_TIMEOUT, "the event handle with the queue empty");
    CHECK(IMediaControl_GetState(q.mc, 0, &st) == S_OK && st == State_Running, "still running after the end");
    CHECK(IMediaSeeking_GetCurrentPosition(q.ms, &cur) == S_OK && cur == d, "position at the end");
    note("DirectShow: ran CVID.AVI in %d ms", (int)ms);

    /* the picture: the last frame */
    long size = 0;
    CHECK(IBasicVideo_GetCurrentImage(q.bv, &size, NULL) == S_OK && size == 40 + 160 * 120 * 4, "image size %d",
          size);
    long *img = HeapAlloc(GetProcessHeap(), 0, (SIZE_T)size);
    CHECK(IBasicVideo_GetCurrentImage(q.bv, &size, img) == S_OK, "GetCurrentImage");
    BITMAPINFOHEADER *bh = (BITMAPINFOHEADER *)img;
    unsigned got = crc32(bh + 1, 160 * 120 * 4), want = expected_crc(9);
    CHECK(bh->biBitCount == 32 && bh->biWidth == 160 && got == want, "the last frame: crc %x, want %x", got, want);

    /* a run from 0 to a stop position */
    CHECK(IMediaControl_Stop(q.mc) == S_OK, "Stop");
    cur = 0, stop = 3000000;
    CHECK(IMediaSeeking_SetPositions(q.ms, &cur, AM_SEEKING_AbsolutePositioning, &stop,
                                     AM_SEEKING_AbsolutePositioning) == S_OK, "SetPositions");
    t0 = GetTickCount();
    CHECK(IMediaControl_Run(q.mc) == S_OK, "Run to 0.3 s");
    CHECK(IMediaEventEx_WaitForCompletion(q.me, 8000, &code) == S_OK && code == EC_COMPLETE, "completion at 0.3 s");
    ms = GetTickCount() - t0;
    CHECK(ms >= 200 && ms < 4000, "a run of 0.3 s took %d ms", (int)ms);
    CHECK(IMediaSeeking_GetCurrentPosition(q.ms, &cur) == S_OK && cur == 3000000, "position at the stop");
    CHECK(wait_event(q.me, 1000, NULL) == EC_COMPLETE, "EC_COMPLETE at the stop position");

    /* paused, then a seek: the picture of frame 5 */
    CHECK(IMediaControl_Pause(q.mc) == S_OK && IMediaControl_GetState(q.mc, 0, &st) == S_OK && st == State_Paused,
          "paused");
    CHECK(IMediaPosition_put_StopTime(q.mp, 1.0) == S_OK && IMediaPosition_put_CurrentPosition(q.mp, 0.5) == S_OK,
          "put_CurrentPosition");
    CHECK(IMediaPosition_get_CurrentPosition(q.mp, &t) == S_OK && t > 0.499 && t < 0.501, "position 0.5 s");
    size = 40 + 160 * 120 * 4;
    CHECK(IBasicVideo_GetCurrentImage(q.bv, &size, img) == S_OK, "GetCurrentImage paused");
    got = crc32(bh + 1, 160 * 120 * 4), want = expected_crc(5);
    CHECK(got == want, "frame 5 after the seek: crc %x, want %x", got, want);
    HeapFree(GetProcessHeap(), 0, img);

    /* a destination of our own */
    CHECK(IBasicVideo_SetDestinationPosition(q.bv, 40, 30, 80, 60) == S_OK &&
          IBasicVideo_IsUsingDefaultDestination(q.bv) == S_FALSE, "SetDestinationPosition");
    CHECK(IBasicVideo_SetDefaultDestinationPosition(q.bv) == S_OK &&
          IBasicVideo_IsUsingDefaultDestination(q.bv) == S_OK, "SetDefaultDestinationPosition");
    CHECK(IBasicVideo_SetSourcePosition(q.bv, 0, 0, 200, 120) == E_INVALIDARG, "a source bigger than the video");

    /* full screen from frame 5 to the end */
    RECT wr;
    CHECK(IVideoWindow_put_FullScreenMode(q.vw, OATRUE) == S_OK && IVideoWindow_get_FullScreenMode(q.vw, &l) == S_OK &&
          l == OATRUE, "full screen mode");
    GetWindowRect(vw, &wr);
    CHECK(wr.left == 0 && wr.top == 0 && wr.right == GetSystemMetrics(SM_CXSCREEN) &&
          wr.bottom == GetSystemMetrics(SM_CYSCREEN), "the window covers the screen");
    CHECK(IMediaControl_Run(q.mc) == S_OK && IMediaEventEx_WaitForCompletion(q.me, 8000, &code) == S_OK,
          "a run full screen");
    pump();
    CHECK(IVideoWindow_put_FullScreenMode(q.vw, OAFALSE) == S_OK &&
          IVideoWindow_GetWindowPosition(q.vw, &l, &tp, &ww, &hh) == S_OK && l == 200 && tp == 10 && ww == 160,
          "back from full screen: %d,%d %dx%d", l, tp, ww, hh);
    CHECK(IMediaControl_Stop(q.mc) == S_OK, "Stop");
    graph_free(&q);
    CHECK(!IsWindow(vw), "the window goes with the graph");
}

/* MSVC.AVI in the graph's own window, stopped early; then RLE.AVI */
static void test_own_window(void)
{
    struct qz q;
    long code;
    graph_new(&q);
    CHECK(IGraphBuilder_RenderFile(q.gb, L"MSVC.AVI", NULL) == S_OK, "RenderFile(MSVC.AVI)");
    CHECK(IMediaControl_Run(q.mc) == S_OK, "Run");
    HWND w = FindWindowA(NULL, "ActiveMovie Window");
    CHECK(w && IsWindowVisible(w), "an ActiveMovie Window on the screen");
    CHECK(wait_event(q.me, 8000, NULL) == EC_COMPLETE, "MSVC.AVI to the end");
    CHECK(IMediaControl_Stop(q.mc) == S_OK, "Stop");
    graph_free(&q);

    graph_new(&q);
    CHECK(IGraphBuilder_RenderFile(q.gb, L"RLE.AVI", NULL) == S_OK, "RenderFile(RLE.AVI)");
    CHECK(IMediaControl_Run(q.mc) == S_OK, "Run");
    Sleep(300);
    CHECK(IMediaControl_Stop(q.mc) == S_OK, "Stop while it plays");
    LONGLONG cur = 0;
    CHECK(IMediaSeeking_GetCurrentPosition(q.ms, &cur) == S_OK && cur > 0 && cur < 8000000,
          "stopped part way: %d ms", (int)(cur / 10000));
    CHECK(wait_event(q.me, 300, NULL) == -1, "no EC_COMPLETE after Stop");
    CHECK(IMediaEventEx_WaitForCompletion(q.me, 0, &code) == VFW_E_WRONG_STATE, "WaitForCompletion when stopped");
    graph_free(&q);
}

/* a file with sound only */
static void test_sound(const WCHAR *file, const char *name)
{
    struct qz q;
    long code, vis;
    LONGLONG d = 0, cur = 0;
    graph_new(&q);
    HRESULT r = IGraphBuilder_RenderFile(q.gb, file, NULL);
    CHECK(r == S_OK, "RenderFile(%s): %x", name, r);
    CHECK(IMediaSeeking_GetDuration(q.ms, &d) == S_OK && d >= 10000000 && d < 12000000, "%s: %d ms", name, (int)(d / 10000));
    CHECK(IVideoWindow_get_Visible(q.vw, &vis) == E_NOINTERFACE, "%s: no window", name);
    CHECK(IBasicAudio_put_Volume(q.ba, -600) == S_OK, "%s: volume", name);
    DWORD t0 = GetTickCount();
    CHECK(SUCCEEDED(IMediaControl_Run(q.mc)) && IMediaEventEx_WaitForCompletion(q.me, 8000, &code) == S_OK && code == EC_COMPLETE,
          "%s to the end", name);
    DWORD ms = GetTickCount() - t0;
    CHECK(ms >= 900, "%s took %d ms", name, (int)ms);
    CHECK(IMediaSeeking_GetCurrentPosition(q.ms, &cur) == S_OK && cur == d, "%s: ends at %d ms", name, (int)(cur / 10000));
    graph_free(&q);
    note("DirectShow: ran %s in %d ms", name, (int)ms);
}

/* the surface's 160x120 32-bit picture, rows bottom up as in a DIB */
static unsigned surface_crc(IDirectDrawSurface *s)
{
    DDSURFACEDESC d;
    memset(&d, 0, sizeof d);
    d.dwSize = sizeof d;
    if (FAILED(IDirectDrawSurface_Lock(s, NULL, &d, DDLOCK_WAIT | DDLOCK_READONLY, NULL)))
        return 0;
    DWORD c = ~0u;
    for (int y = 119; y >= 0; y--)
        c = crc(c, (const BYTE *)d.lpSurface + y * d.lPitch, 160 * 4);
    IDirectDrawSurface_Unlock(s, NULL);
    return ~c;
}

/* CVID.AVI through AMSTREAM into a 32-bit surface of ours */
static void test_amstream(void)
{
    IAMMultiMediaStream *mm;
    HRESULT r = CoCreateInstance(&CLSID_AMMultiMediaStream, NULL, CLSCTX_INPROC_SERVER, &IID_IAMMultiMediaStream,
                                 (void **)&mm);
    CHECK(r == S_OK && mm, "CoCreateInstance(CLSID_AMMultiMediaStream): %x", r);
    IDirectDraw *dd;
    CHECK(DirectDrawCreate(NULL, &dd, NULL) == DD_OK && IDirectDraw_SetCooperativeLevel(dd, win, DDSCL_NORMAL) == DD_OK,
          "DirectDraw");
    CHECK(IAMMultiMediaStream_Initialize(mm, STREAMTYPE_READ, 0, NULL) == S_OK, "Initialize");
    CHECK(IAMMultiMediaStream_AddMediaStream(mm, (IUnknown *)dd, &MSPID_PrimaryVideo, 0, NULL) == S_OK,
          "AddMediaStream(video)");
    CHECK(IAMMultiMediaStream_AddMediaStream(mm, NULL, &MSPID_PrimaryAudio, AMMSF_ADDDEFAULTRENDERER, NULL) == S_OK,
          "AddMediaStream(audio, default renderer)");
    CHECK(IAMMultiMediaStream_AddMediaStream(mm, NULL, &MSPID_PrimaryVideo, 0, NULL) == MS_E_PURPOSEID,
          "a second video stream");
    CHECK(FAILED(IAMMultiMediaStream_OpenFile(mm, L"NOFILE.AVI", 0)), "OpenFile of a file that is not there");
    r = IAMMultiMediaStream_OpenFile(mm, L"CVID.AVI", 0);
    CHECK(r == S_OK, "OpenFile(CVID.AVI): %x", r);
    STREAM_TIME t = 0;
    CHECK(IAMMultiMediaStream_GetDuration(mm, &t) == S_OK && t == 10000000, "duration %d", (int)t);
    IMediaStream *ms;
    IDirectDrawMediaStream *vs;
    CHECK(IAMMultiMediaStream_GetMediaStream(mm, &MSPID_PrimaryVideo, &ms) == S_OK, "GetMediaStream(video)");
    CHECK(IMediaStream_QueryInterface(ms, &IID_IDirectDrawMediaStream, (void **)&vs) == S_OK, "IDirectDrawMediaStream");
    IMediaStream_Release(ms);
    CHECK(IAMMultiMediaStream_GetMediaStream(mm, &MSPID_PrimaryAudio, &ms) == MS_E_NOSTREAM,
          "no audio media stream with the default renderer");
    DDSURFACEDESC d;
    memset(&d, 0, sizeof d);
    d.dwSize = sizeof d;
    CHECK(IDirectDrawMediaStream_GetFormat(vs, &d, NULL, NULL, NULL) == S_OK && d.dwWidth == 160 && d.dwHeight == 120,
          "GetFormat: %dx%d", (int)d.dwWidth, (int)d.dwHeight);
    CHECK(IDirectDrawMediaStream_GetTimePerFrame(vs, &t) == S_OK && t == 1000000, "time per frame");

    /* a 32-bit surface in system memory */
    memset(&d, 0, sizeof d);
    d.dwSize = sizeof d;
    d.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT | DDSD_PIXELFORMAT;
    d.ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN | DDSCAPS_SYSTEMMEMORY;
    d.dwWidth = 160, d.dwHeight = 120;
    d.ddpfPixelFormat.dwSize = sizeof d.ddpfPixelFormat;
    d.ddpfPixelFormat.dwFlags = DDPF_RGB;
    d.ddpfPixelFormat.dwRGBBitCount = 32;
    d.ddpfPixelFormat.dwRBitMask = 0xff0000, d.ddpfPixelFormat.dwGBitMask = 0xff00;
    d.ddpfPixelFormat.dwBBitMask = 0xff;
    IDirectDrawSurface *surf;
    r = IDirectDraw_CreateSurface(dd, &d, &surf, NULL);
    CHECK(r == DD_OK, "a 32-bit surface: %x", r);
    IDirectDrawStreamSample *smp, *own;
    CHECK(IDirectDrawMediaStream_CreateSample(vs, surf, NULL, 0, &smp) == S_OK, "CreateSample");
    CHECK(IDirectDrawStreamSample_Update(smp, 0, NULL, NULL, 0) == MS_E_NOTRUNNING, "Update before the run");

    /* the run: each Update waits for its frame */
    HANDLE eos;
    CHECK(IAMMultiMediaStream_GetEndOfStreamEventHandle(mm, &eos) == S_OK && eos, "end of stream event");
    DWORD t0 = GetTickCount();
    CHECK(IAMMultiMediaStream_SetState(mm, STREAMSTATE_RUN) == S_OK, "SetState(RUN)");
    int n = 0;
    STREAM_TIME a = -1, b = -1;
    while ((r = IDirectDrawStreamSample_Update(smp, 0, NULL, NULL, 0)) == S_OK && n < 50)
        n++, IDirectDrawStreamSample_GetSampleTimes(smp, &a, &b, NULL);
    DWORD took = GetTickCount() - t0;
    CHECK(r == MS_S_ENDOFSTREAM, "the end of the stream: %x", r);
    CHECK(n >= 5 && n <= 10 && a == 9000000 && b == 10000000, "%d frames, the last at %d", n, (int)(a / 10000));
    CHECK(took >= 850 && took < 8000, "the stream took %d ms", (int)took);
    CHECK(WaitForSingleObject(eos, 0) == WAIT_OBJECT_0, "the end of stream event is set");
    unsigned got = surface_crc(surf), want = getframe_crc(9);
    CHECK(got == want && want != getframe_crc(5), "frame 9 in the surface: crc %x, want %x", got, want);
    note("AMSTREAM: CVID.AVI streamed into a surface, %d frames in %d ms", n, (int)took);

    /* a seek to 0.5 s: frame 5 */
    CHECK(IAMMultiMediaStream_Seek(mm, 5000000) == S_OK, "Seek");
    CHECK(IDirectDrawStreamSample_Update(smp, 0, NULL, NULL, 0) == S_OK &&
          IDirectDrawStreamSample_GetSampleTimes(smp, &a, &b, NULL) == S_OK && a == 5000000, "the frame after the seek");
    got = surface_crc(surf), want = getframe_crc(5);
    CHECK(got == want, "frame 5 in the surface: crc %x, want %x", got, want);
    CHECK(IAMMultiMediaStream_SetState(mm, STREAMSTATE_STOP) == S_OK, "SetState(STOP)");

    /* a sample with a surface of the stream's own */
    IDirectDrawSurface *os = NULL;
    RECT rc;
    CHECK(IDirectDrawMediaStream_CreateSample(vs, NULL, NULL, 0, &own) == S_OK &&
          IDirectDrawStreamSample_GetSurface(own, &os, &rc) == S_OK && os && rc.right == 160 && rc.bottom == 120,
          "a sample on a surface of its own");
    IDirectDrawSurface_Release(os);
    IDirectDrawStreamSample_Release(own);
    IDirectDrawStreamSample_Release(smp);
    IDirectDrawSurface_Release(surf);
    IDirectDrawMediaStream_Release(vs);
    CHECK(IAMMultiMediaStream_Release(mm) == 0, "the last Release of the stream");
    IDirectDraw_Release(dd);
}

static int same(const void *a, const void *b, unsigned n)
{
    for (unsigned i = 0; i < n; i++)
        if (((const BYTE *)a)[i] != ((const BYTE *)b)[i])
            return 0;
    return 1;
}

/* the sound of a file as samples through IAudioMediaStream: all of it in
 * the format want (NULL: the file's own), which takes `bytes` */
static void test_audio_stream(const WCHAR *file, const char *name, const WAVEFORMATEX *want, DWORD bytes)
{
    IAMMultiMediaStream *mm;
    IMediaStream *ms;
    IAudioMediaStream *as;
    IAudioData *data;
    IAudioStreamSample *smp;
    WAVEFORMATEX wf, other;
    HANDLE eos;
    CHECK(CoCreateInstance(&CLSID_AMMultiMediaStream, NULL, CLSCTX_INPROC_SERVER, &IID_IAMMultiMediaStream, (void **)&mm) == S_OK &&
          IAMMultiMediaStream_Initialize(mm, STREAMTYPE_READ, 0, NULL) == S_OK &&
          IAMMultiMediaStream_AddMediaStream(mm, NULL, &MSPID_PrimaryAudio, 0, &ms) == S_OK &&
          IMediaStream_QueryInterface(ms, &IID_IAudioMediaStream, (void **)&as) == S_OK, "an audio stream");
    IMediaStream_Release(ms);
    CHECK(IAudioMediaStream_GetFormat(as, &wf) == MS_E_NOSTREAM, "GetFormat before OpenFile");
    if (want)
        CHECK(IAudioMediaStream_SetFormat(as, want) == S_OK, "SetFormat before OpenFile");
    HRESULT r = IAMMultiMediaStream_OpenFile(mm, file, 0);
    CHECK(r == S_OK, "OpenFile(%s): %x", name, r);
    CHECK(IAudioMediaStream_GetFormat(as, &wf) == S_OK && wf.wFormatTag == WAVE_FORMAT_PCM &&
          (!want || same(&wf, want, sizeof(PCMWAVEFORMAT))), "%s: format", name);
    other = wf;
    other.nSamplesPerSec *= 2;
    CHECK(IAudioMediaStream_SetFormat(as, &wf) == S_OK && IAudioMediaStream_SetFormat(as, &other) == E_INVALIDARG,
          "SetFormat after OpenFile");

    static BYTE buf[6000], first[6000];
    DWORD size = 0, actual = 1, all = 0, n = 0;
    BYTE *p = NULL;
    CHECK(CoCreateInstance(&CLSID_AMAudioData, NULL, CLSCTX_INPROC_SERVER, &IID_IAudioData, (void **)&data) == S_OK, "AMAudioData");
    CHECK(IAudioData_GetInfo(data, &size, &p, &actual) == MS_E_NOTINIT, "GetInfo without a buffer");
    CHECK(IAudioData_SetBuffer(data, sizeof buf, buf, 0) == S_OK && IAudioData_SetFormat(data, &wf) == S_OK &&
          IAudioData_GetInfo(data, &size, &p, &actual) == S_OK && size == sizeof buf && p == buf && !actual, "the buffer");
    CHECK(IAudioMediaStream_CreateSample(as, data, 0, &smp) == S_OK, "CreateSample");
    CHECK(IAudioStreamSample_Update(smp, 0, NULL, NULL, 0) == MS_E_NOTRUNNING, "Update when stopped");
    CHECK(IAMMultiMediaStream_GetEndOfStreamEventHandle(mm, &eos) == S_OK && IAMMultiMediaStream_SetState(mm, STREAMSTATE_RUN) == S_OK,
          "SetState(RUN)");
    STREAM_TIME a = -1, b = -1, d = 0, now = 0;
    while ((r = IAudioStreamSample_Update(smp, 0, NULL, NULL, 0)) == S_OK && n < 1000) {
        CHECK(IAudioData_GetInfo(data, NULL, NULL, &actual) == S_OK && actual, "a sample with nothing in it");
        if (!n++)
            memcpy(first, buf, sizeof buf);
        all += actual;
    }
    /* a conversion may keep a sample or two back */
    CHECK(r == MS_S_ENDOFSTREAM && all <= bytes && all + 16 >= bytes, "%s: %x after %d bytes, not %d", name, r, (int)all, (int)bytes);
    CHECK(WaitForSingleObject(eos, 0) == WAIT_OBJECT_0, "the end of stream event");
    CHECK(IAMMultiMediaStream_GetDuration(mm, &d) == S_OK && IAMMultiMediaStream_GetTime(mm, &now) == S_OK && now == d,
          "%s: at the end it is %d ms", name, (int)(now / 10000));
    CHECK(IAMMultiMediaStream_Seek(mm, 0) == S_OK && IAudioStreamSample_Update(smp, 0, NULL, NULL, 0) == S_OK &&
          IAudioStreamSample_GetSampleTimes(smp, &a, &b, NULL) == S_OK && a == 0 &&
          b == (STREAM_TIME)sizeof buf * 10000000 / wf.nAvgBytesPerSec && same(buf, first, sizeof buf), "%s: from the start again", name);
    IAMMultiMediaStream_SetState(mm, STREAMSTATE_STOP);
    IAudioStreamSample_Release(smp);
    IAudioData_Release(data);
    IAudioMediaStream_Release(as);
    CHECK(IAMMultiMediaStream_Release(mm) == 0, "the last Release of the stream");
    note("AMSTREAM: %d bytes of %s in %d samples", (int)all, name, (int)n);
}

void WINAPI start(void)
{
    /* the videos and DLLs are next to the program (C:\VIDEO on the test disk) */
    char dir[MAX_PATH];
    DWORD dn = GetModuleFileNameA(NULL, dir, sizeof dir);
    while (dn && dir[dn - 1] != '\\' && dir[dn - 1] != '/')
        dn--;
    if (dn && GetCurrentDirectoryA(sizeof home, home)) {
        dir[dn > 3 ? dn - 1 : dn] = 0;
        SetCurrentDirectoryA(dir);
    }
    test_start();
    WNDCLASSA wc;
    memset(&wc, 0, sizeof wc);
    wc.lpfnWndProc = DefWindowProcA;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.hbrBackground = (HBRUSH)GetStockObject(GRAY_BRUSH);
    wc.lpszClassName = "QZTEST";
    RegisterClassA(&wc);
    win = CreateWindowA("QZTEST", "QZTEST", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN | WS_VISIBLE, 20, 20, 400, 300,
                        NULL, NULL, wc.hInstance, NULL);
    pump();
    CHECK(CoInitialize(NULL) == S_OK, "CoInitialize");
    if (on_w98rw) {                 /* what setup would have done */
        HMODULE h = LoadLibraryA("QUARTZ.DLL");
        HRESULT (WINAPI *reg)(void) = (HRESULT (WINAPI *)(void))(void *)GetProcAddress(h, "DllRegisterServer");
        CHECK(reg && reg() == S_OK, "QUARTZ DllRegisterServer");
        h = LoadLibraryA("AMSTREAM.DLL");
        reg = (HRESULT (WINAPI *)(void))(void *)GetProcAddress(h, "DllRegisterServer");
        CHECK(reg && reg() == S_OK, "AMSTREAM DllRegisterServer");
    }
    test_mapper();
    AVIFileInit();
    test_cvid();
    pump();
    test_own_window();
    pump();
    test_sound(L"MP3.WAV", "MP3.WAV");
    test_sound(L"JOINT.MP3", "JOINT.MP3");
    pump();
    test_amstream();
    test_audio_stream(L"JOINT.MP3", "JOINT.MP3", NULL, 46080 * 4);
    static const WAVEFORMATEX half = { WAVE_FORMAT_PCM, 1, 11025, 11025, 1, 8, 0 };
    test_audio_stream(L"MP3.WAV", "MP3.WAV", &half, 23616 / 2);
    pump();
    AVIFileExit();
    CoUninitialize();
    if (!test_mode)
        Sleep(2000);
    DestroyWindow(win);
    note("PASS");
    finish(0);
}
