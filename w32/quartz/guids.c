/* QUARTZ.DLL for win98rw: the interface and class IDs it uses (the
 * documented values), here instead of the large strmiids library.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "quartz.h"

#define DS(n, a) const GUID n = { a, 0x0ad4, 0x11ce, { 0xb0, 0x3a, 0x00, 0x20, 0xaf, 0x0b, 0xa7, 0x70 } }
#define OLE(n, a) const GUID n = { a, 0, 0, { 0xc0, 0, 0, 0, 0, 0, 0, 0x46 } }
OLE(IID_IUnknown, 0x00000000);
OLE(IID_IClassFactory, 0x00000001);
OLE(IID_IPersist, 0x0000010c);
DS(IID_IGraphBuilder, 0x56a868a9);
DS(IID_IFilterGraph, 0x56a8689f);
DS(IID_IMediaFilter, 0x56a86899);
DS(IID_IEnumFilters, 0x56a86893);
DS(IID_IMediaControl, 0x56a868b1);
DS(IID_IMediaPosition, 0x56a868b2);
DS(IID_IBasicAudio, 0x56a868b3);
DS(IID_IVideoWindow, 0x56a868b4);
DS(IID_IBasicVideo, 0x56a868b5);
DS(IID_IMediaEvent, 0x56a868b6);
DS(IID_IMediaEventEx, 0x56a868c0);
const GUID IID_IMediaSeeking = { 0x36b73880, 0xc2c8, 0x11cf, { 0x8b, 0x46, 0x00, 0x80, 0x5f, 0x6c, 0xef, 0x60 } };
const GUID CLSID_FilterGraph = { 0xe436ebb3, 0x524f, 0x11ce, { 0x9f, 0x53, 0x00, 0x20, 0xaf, 0x0b, 0xa7, 0x70 } };
const GUID CLSID_FilterGraphNoThread = { 0xe436ebb8, 0x524f, 0x11ce, { 0x9f, 0x53, 0x00, 0x20, 0xaf, 0x0b, 0xa7, 0x70 } };
const GUID TIME_FORMAT_NONE = { 0, 0, 0, { 0, 0, 0, 0, 0, 0, 0, 0 } };
const GUID TIME_FORMAT_MEDIA_TIME = { 0x7b785574, 0x8c82, 0x11cf, { 0xbc, 0x0c, 0x00, 0xaa, 0x00, 0xac, 0x74, 0xf6 } };
