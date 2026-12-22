# TAPI32 without a telephony device

Games with modem play import `TAPI32.DLL`, and Windows 98 SE always has
it. StarCraft 1.16.1 loads its modem, IPX and local connections from one
DLL (`STANDARD.SNP`, 13 imports from TAPI32): without TAPI32 a game
against the computer stops with "Error initializing standard.snp".
win98rw has no modems and no telephony providers, so `w32/tapi32/`
answers as SE does with no modem installed and no location entered. It
exports the 232 documented functions (`line*`, `phone*`, `tapi*`) of SE's
DLL and none of its internal ones.

Written from the TAPI 2.0 documentation in the Platform SDK. The codes
below were measured on Windows 98 SE in QEMU with two small programs that
call the functions with valid, zero and wrong handles; win98rw gives the
same codes for all of those calls except the ones listed under Limits.

## Applications

- `lineInitialize` and `phoneInitialize` succeed with 0 devices. A NULL
  callback is `INVALPOINTER`, an instance that is no module
  `LINEERR_INVALPARAM`; NULL is accepted as the instance, the name, the
  handle's or the count's place.
- `lineInitializeEx` takes versions from 2.0 and answers 2.0
  (`INCOMPATIBLEAPIVERSION` below). A structure that is too short is
  `STRUCTURETOOSMALL`. Messages come through a window (it needs the
  callback) or an event; a completion port is `LINEERR_INVALFEATURE`.
- `lineShutdown` takes a handle once, then `INVALAPPHANDLE`, or
  `UNINITIALIZED` when the program has no other.
- `lineGetMessage` waits its time and gives `OPERATIONFAILED`; the
  handle of an application without an event is `INVALAPPHANDLE`.

## Calls without a device

Before the first `lineInitialize` every call on a device, line or call
gives `LINEERR_UNINITIALIZED` (the phone calls `PHONEERR_UNINITIALIZED`
before `phoneInitialize`). After it:

| First parameter | Result |
|---|---|
| a device number (`lineNegotiateAPIVersion`, `lineGetDevCaps`, `lineOpen`, `lineGetIcon`, ...) | `LINEERR_BADDEVICEID`, `PHONEERR_BADDEVICEID` |
| `LINEMAPPER` in `lineOpen` | `LINEERR_LINEMAPPERFAILED`, before `lineInitialize` too |
| a line (`lineClose`, `lineMakeCall`, `lineGetID`, ...) | `LINEERR_INVALLINEHANDLE` |
| a call (`lineDrop`, `lineAnswer`, `lineGetCallStatus`, ...) | `LINEERR_INVALCALLHANDLE` |
| a phone | `PHONEERR_INVALPHONEHANDLE` |

What needs a location (`lineTranslateAddress`, `lineGetTranslateCaps`,
`lineSetCurrentLocation`, `lineSetTollList`) gives
`LINEERR_INIFILECORRUPT`; `tapiGetLocationInfo` gives
`TAPIERR_REQUESTFAILED`. `lineSetAppPriority` is kept, in `TELEPHON.INI`.

## Limits

- `lineGetProviderList` is empty; SE lists three service providers that
  come with it.
- `lineGetCountry` knows no country (`LINEERR_INVALCOUNTRYCODE`, an empty
  list for 0); SE has the dialing rules of all of them.
- A program may register for dialing requests
  (`lineRegisterRequestRecipient`), but `tapiRequestMakeCall` finds no
  recipient; SE starts Phone Dialer.
- The phone calls' answers for a completion port and a wrong instance
  were not measured.

GUITEST 241 checks the applications and the first codes.
