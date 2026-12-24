/* A stream's state, for the tests of kernel streaming; needs <ks.h>.
 * SPDX-License-Identifier: GPL-2.0-or-later */
static BOOL set_state(HANDLE pin, KSSTATE st)
{
    KSPROPERTY p;
    p.Set = KSPROPSETID_Connection;
    p.Id = KSPROPERTY_CONNECTION_STATE;
    p.Flags = KSPROPERTY_TYPE_SET;
    DWORD n;
    return DeviceIoControl(pin, IOCTL_KS_PROPERTY, &p, sizeof p, &st, sizeof st, &n, NULL);
}
