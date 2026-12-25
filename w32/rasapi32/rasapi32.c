/* RASAPI32.DLL for win98rw: Dial-Up Networking of a system without a modem.
 * There is no network and no modem, so the DLL answers as Windows 98 SE's
 * does where nobody has set up a connection: no devices, no connections,
 * no phone book. Games and network tools import it to ask whether the
 * machine is online. Written from the documented API; the error codes were
 * measured on Windows 98 SE (docs/cleanroom/no-printer.md). The calls
 * return the code and leave the last error alone.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "../lib/mini.h"

#pragma GCC diagnostic ignored "-Wunused-parameter"

#define RASBASE 600
enum {
    BUFFER_TOO_SMALL = 603, BUFFER_INVALID = 610, CANNOT_OPEN_PHONEBOOK = 621, INVALID_SIZE = 632,
    TAPI_CONFIGURATION = 740, LAST_WITH_TEXT = 750,
    BAD_POINTER = 1784                  /* ERROR_INVALID_USER_BUFFER */
};
/* what the structures of Windows 95 and 98 give as their size; ras.h has
 * those of later versions */
enum { SIZE_RASCONN = 412, SIZE_RASCONNSTATUS = 160, SIZE_RASENTRY = 1768 };

#define RAS(name, args) EXPORT DWORD WINAPI name args
/* the old names without a letter are the ANSI functions too */
#define ALSO(name, n) __asm__(".section .drectve\n.ascii \" -export:" #name "=" #name "A@" #n "\"\n.text")

/* ------------------------------------------------- devices, connections */

RAS(RasEnumConnectionsA, (DWORD *conn, DWORD *size, DWORD *count))
{
    if (!size || !count || (conn && *size >= 4 && *conn != SIZE_RASCONN))
        return BUFFER_INVALID;
    *size = *count = 0;
    return 0;
}
RAS(RasEnumDevicesA, (DWORD *dev, DWORD *size, DWORD *count))
{
    if (!size || !count)
        return ERROR_INVALID_PARAMETER;
    *size = *count = 0;
    return 0;
}
ALSO(RasEnumDevices, 12);

/* no handle is a connection's */
RAS(RasGetConnectStatusA, (HANDLE h, DWORD *status))
{
    return !status ? BUFFER_INVALID : *status != SIZE_RASCONNSTATUS ? INVALID_SIZE : ERROR_INVALID_HANDLE;
}
RAS(RasGetProjectionInfoA, (HANDLE h, DWORD what, void *p, DWORD *size))
{
    return p && size ? ERROR_INVALID_HANDLE : BUFFER_INVALID;
}
RAS(RasHangUpA, (HANDLE h)) { return ERROR_INVALID_HANDLE; }
RAS(RasConnectionNotificationA, (HANDLE h, HANDLE event, DWORD what)) { return ERROR_INVALID_HANDLE; }

/* ------------------------------------------- the phone book, which is not */

static int empty(LPCSTR s) { return !s || !*s; }

RAS(RasEnumEntriesA, (LPCSTR r, LPCSTR book, void *e, DWORD *size, DWORD *count)) { return CANNOT_OPEN_PHONEBOOK; }
RAS(RasDialA, (void *ext, LPCSTR book, void *params, DWORD how, void *notify, HANDLE *h))
{
    if (h)
        *h = NULL;
    return CANNOT_OPEN_PHONEBOOK;
}
RAS(RasCreatePhonebookEntryA, (HWND w, LPCSTR book)) { return CANNOT_OPEN_PHONEBOOK; }
RAS(RasEditPhonebookEntryA, (HWND w, LPCSTR book, LPCSTR entry)) { return CANNOT_OPEN_PHONEBOOK; }
RAS(RasGetEntryDialParamsA, (LPCSTR book, void *params, BOOL *pw)) { return CANNOT_OPEN_PHONEBOOK; }
RAS(RasSetEntryDialParamsA, (LPCSTR book, void *params, BOOL drop)) { return CANNOT_OPEN_PHONEBOOK; }

RAS(RasGetEntryPropertiesA, (LPCSTR book, LPCSTR entry, void *e, DWORD *size, void *dev, DWORD *dsize))
{
    if (!size)
        return ERROR_INVALID_PARAMETER;
    if (!e || *size < SIZE_RASENTRY) {
        *size = SIZE_RASENTRY;
        return BUFFER_TOO_SMALL;
    }
    return ERROR_INVALID_PARAMETER;     /* no such entry */
}
ALSO(RasGetEntryProperties, 24);
RAS(RasSetEntryPropertiesA, (LPCSTR book, LPCSTR entry, void *e, DWORD size, void *dev, DWORD dsize))
{
    return empty(entry) ? ERROR_INVALID_NAME : CANNOT_OPEN_PHONEBOOK;
}
ALSO(RasSetEntryProperties, 24);
RAS(RasDeleteEntryA, (LPCSTR book, LPCSTR entry)) { return ERROR_INVALID_NAME; }
ALSO(RasDeleteEntry, 8);
RAS(RasRenameEntryA, (LPCSTR book, LPCSTR from, LPCSTR to))
{
    return empty(from) || empty(to) ? ERROR_INVALID_NAME : CANNOT_OPEN_PHONEBOOK;
}
ALSO(RasRenameEntry, 12);
/* could an entry have this name? */
RAS(RasValidateEntryNameA, (LPCSTR book, LPCSTR entry))
{
    if (empty(entry))
        return ERROR_INVALID_NAME;
    for (; *entry; entry++)
        for (const char *bad = "\\/:*?\"<>|"; *bad; bad++)
            if (*entry == *bad)
                return ERROR_INVALID_NAME;
    return 0;
}
ALSO(RasValidateEntryName, 8);

/* As lineGetCountry of TAPI32, it knows no country. */
RAS(RasGetCountryInfoA, (DWORD *info, DWORD *size)) { return info && size ? TAPI_CONFIGURATION : BAD_POINTER; }
ALSO(RasGetCountryInfo, 8);

/* ------------------------------------------------------ texts of errors */

static const char *const texts[LAST_WITH_TEXT - RASBASE + 1] = {
    "The operation has not finished yet.",
    "The handle is not that of a port.",
    "The port has been opened already.",
    "The buffer is too small.",
    "The information given is of the wrong kind.",
    "The port could not be set up.",
    "The port has no connection.",
    "The event is not valid.",
    "There is no such device.",
    "There is no such type of device.",
    "The buffer is not valid.",
    "The route cannot be used.",
    "The route is not in use.",
    "This kind of compression is not known.",
    "There are no buffers left.",
    "There is no such port.",
    "A request for the port is still waiting.",
    "The port is disconnecting already.",
    "The port is not open.",
    "The port has been disconnected.",
    "There are no end points.",
    "The phone book could not be opened.",
    "The phone book could not be read into memory.",
    "The phone book has no such entry.",
    "The phone book could not be written.",
    "The phone book is damaged.",
    "A message text could not be loaded.",
    "The key was not found.",
    "The connection has ended.",
    "The other computer ended the connection.",
    "The connection ended because the hardware failed.",
    "You ended the connection.",
    "A structure has the wrong size.",
    "The port is in use or not set up for dialing out.",
    "This computer could not be made known to the network.",
    "An unknown error happened.",
    "Another device than expected is on the port.",
    "A text could not be understood.",
    "The request took too long.",
    "No network adapter number is free.",
    "NetBIOS reported an error.",
    "The server has run out of resources.",
    "The network has a computer of this name already.",
    "The server's network failed.",
    "The computer hides its messages on the network.",
    "Checking the user's name failed inside the system.",
    "The account may not log on at this time.",
    "The account is turned off.",
    "The password is too old.",
    "The account may not dial in.",
    "The server does not answer.",
    "The device reported an error.",
    "The device's answer was not understood.",
    "The device's file lacks a macro it needs.",
    "A macro of the device's file has no meaning.",
    "The device's file lacks a message macro.",
    "The device's file lacks the macro for its default.",
    "A file could not be opened.",
    "The device's name is too long.",
    "The device's name is not known.",
    "The device's file has no answers for this command.",
    "The device's file has no such command.",
    "A wrong key was asked for.",
    "The type of the device is not known.",
    "There is not enough memory.",
    "The port has not been set up.",
    "The device is not ready.",
    "The settings file could not be read.",
    "The connection was lost.",
    "The settings file is wrong in its use of a key.",
    "A section's name could not be read.",
    "The device's type could not be read.",
    "The device's name could not be read.",
    "The device's use could not be read.",
    "The fastest connection speed could not be read.",
    "The fastest carrier speed could not be read.",
    "The line is busy.",
    "A person answered instead of a modem.",
    "Nobody answered.",
    "No carrier was detected.",
    "There is no dial tone.",
    "The device reported an error in a command.",
    "A section's name could not be written.",
    "The device's type could not be written.",
    "The device's name could not be written.",
    "The fastest connection speed could not be written.",
    "The fastest carrier speed could not be written.",
    "The device's use could not be written.",
    "The default for off could not be written.",
    "The default for off could not be read.",
    "The settings file is empty.",
    "The user name or the password was refused.",
    "The port or its device failed.",
    "The macro is not one of two states.",
    "The port's settings block was not found.",
    "The state machines have not been started.",
    "The state machines are running already.",
    "The device keeps sending parts of an answer.",
    "The device answered with an unknown key.",
    "The device's answer is too long for the buffer.",
    "The command for the device is too long.",
    "The device does not support this speed.",
    "The device gave an answer nobody asked for.",
    "The program must allow questions to be shown.",
    "The number to be called back at is wrong.",
    "The state of the logon check is not valid.",
    "The first speed could not be written.",
    "The X.25 network reported a problem.",
    "The account is too old.",
    "The password could not be changed.",
    "Characters came in faster than they were read.",
    "The connection manager could not start.",
    "The second port of the pair cannot be used.",
    "No ISDN channel is free.",
    "No ISDN line is active.",
    "The line has too many errors.",
    "The IP settings do not work.",
    "No IP address is free.",
    "The other computer did not answer in time.",
    "The other computer ended the protocol.",
    "No network protocol is set up.",
    "The other computer does not answer the protocol.",
    "The other computer sent a wrong packet.",
    "The phone number is too long.",
    "IPX is not set up for dialing out.",
    "IPX is not set up for being called.",
    "IPX is dialing out already.",
    "The TCP/IP settings library could not be used.",
    "No adapter carries IP for this connection.",
    "SLIP needs IP.",
    "Not all protocols have been set up yet.",
    "The protocol is not set up.",
    "The two computers could not agree on the protocol.",
    "The other computer refused the protocol.",
    "The connection's control protocol was ended.",
    "The address this computer needs was refused.",
    "The other computer ended the network protocol.",
    "The line sends back what this computer sent.",
    "The other computer gave no address.",
    "The logon password cannot be used for this.",
    "The dialing settings are wrong or missing.",
    "This computer cannot encrypt as asked.",
    "The other computer cannot encrypt as asked.",
    "The other computer insists on encryption.",
    "The IPX network number is used already.",
    "The security module is not valid.",
    "The security module has not been started.",
    "The port has no network adapter.",
    "The security module did not answer in time.",
    "The phone number is wrong.",
    "The security module is the wrong one.",
};

RAS(RasGetErrorStringA, (UINT code, LPSTR s, DWORD size))
{
    if (!s || !size)
        return BUFFER_INVALID;
    if (code < RASBASE || code > LAST_WITH_TEXT)
        return ERROR_INVALID_PARAMETER;
    lstrcpynA(s, texts[code - RASBASE], (int)size);
    return 0;
}

/* ----------------------------------------------------------- Unicode ones
 * They only return the code for "not implemented", on Windows 98 too. */
#define NOT98(name, args) RAS(name, args) { return ERROR_CALL_NOT_IMPLEMENTED; }
NOT98(RasHangUpW, (int a))
NOT98(RasCreatePhonebookEntryW, (int a, int b))
NOT98(RasGetConnectStatusW, (int a, int b))
NOT98(RasConnectionNotificationW, (int a, int b, int c))
NOT98(RasEditPhonebookEntryW, (int a, int b, int c))
NOT98(RasEnumConnectionsW, (int a, int b, int c))
NOT98(RasGetEntryDialParamsW, (int a, int b, int c))
NOT98(RasGetErrorStringW, (int a, int b, int c))
NOT98(RasSetEntryDialParamsW, (int a, int b, int c))
NOT98(RasGetProjectionInfoW, (int a, int b, int c, int d))
NOT98(RasEnumEntriesW, (int a, int b, int c, int d, int e))
NOT98(RasDialW, (int a, int b, int c, int d, int e, int f))

BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID r) { return TRUE; }
