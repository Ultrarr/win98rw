/* Opening a media file for a player: by AVIFIL32, which knows AVI and WAV
 * files and otherwise goes by the extension, and, as DirectShow looks at
 * what is in a file and not at its name, by our MPEG reader (MPGFILE.DLL)
 * if that fails.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef OPENMEDIA_H
#define OPENMEDIA_H
#include <vfw.h>

/* {D23571A7-C75B-409A-BDFE-AF85A5C0EE9A}: MPGFILE's class */
#define CLSID_MPGFILE_INIT { 0xd23571a7, 0xc75b, 0x409a, { 0xbd, 0xfe, 0xaf, 0x85, 0xa5, 0xc0, 0xee, 0x9a } }

static inline HRESULT open_media(PAVIFILE *f, const char *name)
{
    CLSID mpeg = CLSID_MPGFILE_INIT;
    HRESULT r = AVIFileOpenA(f, name, OF_READ | OF_SHARE_DENY_WRITE, NULL);
    if (r != AVIERR_OK && r != AVIERR_FILEOPEN && AVIFileOpenA(f, name, OF_READ | OF_SHARE_DENY_WRITE, &mpeg) == AVIERR_OK)
        r = AVIERR_OK;
    if (r != AVIERR_OK)
        *f = NULL;
    return r;
}
#endif
