/* A DLL's classes in the registry (com.h).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "com.h"
#include "guidstr.h"

extern IMAGE_DOS_HEADER __ImageBase;    /* this DLL */

static void class_keys(const struct com_class *c, char key[96], char server[96])
{
    char id[GUID_TEXT];
    guid_str(c->clsid, id);
    snprintf_(key, 96, "CLSID\\%s", id);
    snprintf_(server, 96, "%s\\InprocServer32", key);
}

static int set(const char *key, const char *name, const char *v)
{
    HKEY k;
    if (RegCreateKeyA(HKEY_CLASSES_ROOT, key, &k))
        return 0;
    RegSetValueExA(k, name, 0, REG_SZ, (const BYTE *)v, strlen(v) + 1);
    RegCloseKey(k);
    return 1;
}

HRESULT com_register(void)
{
    char key[96], server[96], dll[MAX_PATH];
    GetModuleFileNameA((HINSTANCE)&__ImageBase, dll, sizeof dll);
    for (unsigned i = 0; i < com_nclasses; i++) {
        const struct com_class *c = &com_classes[i];
        if (!c->name)
            continue;
        class_keys(c, key, server);
        if (!set(key, NULL, c->name) || !set(server, NULL, dll) || !set(server, "ThreadingModel", "Both"))
            return E_FAIL;
    }
    return S_OK;
}

HRESULT com_unregister(void)
{
    char key[96], server[96];
    for (unsigned i = 0; i < com_nclasses; i++)
        if (com_classes[i].name) {
            class_keys(&com_classes[i], key, server);
            RegDeleteKeyA(HKEY_CLASSES_ROOT, server);
            RegDeleteKeyA(HKEY_CLASSES_ROOT, key);
        }
    return S_OK;
}
