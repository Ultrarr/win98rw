# Type libraries: specification

What `OLEAUT32.DLL` does with type libraries, as far as installers and
self-registering servers need it: load one, read the library's and each
type's attributes and documentation, and write or remove its registry
entries. Written for `w32/oleaut32/typelib.c`; the first user is
`ATL.DLL`'s `DllRegisterServer`, which the Visual C++ 6.0 run-time
installer calls ([../VCREDIST.md](../VCREDIST.md)).

Sources, all allowed by [../CLEANROOM.md](../CLEANROOM.md):

- The Windows SDK headers `oaidl.h` and `oleauto.h`: `ITypeLib`,
  `ITypeInfo`, `TLIBATTR`, `TYPEATTR`, `TYPEKIND`, `TYPEFLAG_*`,
  `REGKIND`, the `TYPE_E_*` errors, the ordinals of the exports.
- The documentation of `LoadTypeLib`, `LoadTypeLibEx`, `LoadRegTypeLib`,
  `RegisterTypeLib`, `UnRegisterTypeLib` and `QueryPathOfRegTypeLib`,
  and of the `TypeLib` and `Interface` registry keys.
- Wine's `dlls/oleaut32/typelib.h` and `typelib.c` (LGPL), read as a
  description of the MSFT file format and of the keys `RegisterTypeLib`
  writes.
- Observed behaviour: the type libraries in `ATL.DLL` and `STDOLE2.TLB`
  read with a parser written from this description.

"Our choice" marks decisions that no source dictates.

## 1. Entry points

All `WINAPI`, exported by ordinal.

| ordinal | function | |
|--------:|----------|---|
| 161 | `LoadTypeLib(LPCOLESTR file, ITypeLib **)` | `LoadTypeLibEx(file, REGKIND_DEFAULT, ...)` |
| 162 | `LoadRegTypeLib(REFGUID, WORD major, WORD minor, LCID, ITypeLib **)` | `QueryPathOfRegTypeLib`, then `LoadTypeLibEx(path, REGKIND_NONE)` |
| 163 | `RegisterTypeLib(ITypeLib *, LPCOLESTR path, LPCOLESTR helpdir)` | section 4 |
| 164 | `QueryPathOfRegTypeLib(REFGUID, WORD major, WORD minor, LCID, BSTR *path)` | section 4.3 |
| 183 | `LoadTypeLibEx(LPCOLESTR file, REGKIND, ITypeLib **)` | section 3 |
| 186 | `UnRegisterTypeLib(REFGUID, WORD major, WORD minor, LCID, SYSKIND)` | section 4.4 |

## 2. The MSFT format

A type library is a little-endian file starting with `MSFT`. Offsets
below are in bytes; "an offset" into a table is from the start of that
table's segment, -1 meaning none.

### 2.1 Header (54h bytes)

| offset | field |
|---:|---|
| 00 | magic `MSFT` |
| 04 | format version, 00010002h |
| 08 | the library's GUID: an offset into the GUID table |
| 0C | lcid |
| 10 | second lcid |
| 14 | flags: bits 0-3 the `SYSKIND`; 10h a help file is named; 100h one more 32-bit value (the help string DLL) follows the header |
| 18 | version: major in the low word, minor in the high word |
| 1C | library flags (`LIBFLAG_*`) |
| 20 | number of types |
| 24 | doc string: an offset into the string table |
| 28 | help string context |
| 2C | help context |
| 30, 34 | name table: entries, characters |
| 38 | the library's name: an offset into the name table |
| 3C | the help file: an offset into the string table |
| 40 | custom data: an offset |
| 44, 48 | reserved |
| 4C | the `IDispatch` type, if any |
| 50 | number of imported type infos |

Then (after the extra value when flag 100h is set) one 32-bit offset
into the type info table per type, then the segment directory: 15
entries of 16 bytes each, `offset` (from the start of the file),
`length`, -1, 0Fh, in this order: type infos, import infos, import
files, references, GUID hash, GUIDs, name hash, names, strings, type
descriptions, array descriptions, custom data, custom data GUIDs, two
reserved.

### 2.2 Type info entries (64h bytes)

| offset | field |
|---:|---|
| 00 | bits 0-3 the `TYPEKIND` |
| 04 | offset of the function and variable records |
| 18 | number of functions (low word), of variables (high word) |
| 2C | the type's GUID: an offset into the GUID table |
| 30 | `TYPEFLAG_*` |
| 34 | name: an offset into the name table |
| 38 | version (as in the header) |
| 3C | doc string: an offset into the string table |
| 40 | help string context |
| 44 | help context |
| 48 | custom data |
| 4C | implemented interfaces (low word), virtual table size in bytes (high word) |
| 50 | instance size |
| 54, 58 | type descriptions (the alias's type, the dual interface's other half) |

### 2.3 Tables

- GUID table entries are 24 bytes: the GUID, a type reference, the next
  entry with the same hash.
- Name table entries: a type reference (4), the next entry with the same
  hash (4), the name's length (1 byte at +8), then from +12 the
  characters (not terminated).
- String table entries: a 16-bit length, then the characters.

Characters are in the code page of the library; we read them as the
ANSI code page (our choice).

### 2.4 Where the library is

`LoadTypeLibEx` takes:

- a file starting with `MSFT`: the whole file;
- a PE file (a DLL, EXE or OCX): its resource of type `"TYPELIB"` and
  number 1 (the first language). `file\n` names resource number n
  when `file\n` itself is not a file;
- a file starting with `SLTG` (another, older format), or a PE resource
  that does: `TYPE_E_UNSUPFORMAT`, with a debug message. Not supported
  (our choice).

A name without a path is looked for along the search path
(`SearchPath`). A file that is not there or has no type library is
`TYPE_E_CANTLOADLIBRARY`; a malformed one (offsets outside the file)
`TYPE_E_UNSUPFORMAT`. The PE file is read as bytes, not loaded as a
module.

## 3. The objects

`ITypeLib`:

- `GetTypeInfoCount`, `GetTypeInfo` (the same `ITypeInfo` for the same
  index while it lives), `GetTypeInfoType`, `GetTypeInfoOfGuid`
  (`TYPE_E_ELEMENTNOTFOUND` when absent).
- `GetLibAttr`: GUID, lcid, `SYSKIND`, version, flags.
- `GetDocumentation(index, ...)`: index -1 is the library; name, doc
  string, help context, help file (the library's, when it has one).
- `GetTypeComp`, `IsName`, `FindName`: `E_NOTIMPL` (our choice).

`ITypeInfo`:

- `GetTypeAttr`: GUID, lcid (the library's), `typekind`, `cFuncs`,
  `cVars`, `cImplTypes`, `cbSizeVft`, `cbSizeInstance`, `wTypeFlags`,
  version; `memidConstructor`, `memidDestructor` are `MEMBERID_NIL`;
  `cbAlignment` 4 (our choice).
- `GetDocumentation(MEMBERID_NIL, ...)`: the type's; for a member,
  `TYPE_E_ELEMENTNOTFOUND`.
- `GetContainingTypeLib`.
- The function and variable descriptions and everything built on them
  (`GetFuncDesc`, `GetIDsOfNames`, `Invoke`, ...): `E_NOTIMPL` (our
  choice).

`LoadTypeLibEx` with `REGKIND_REGISTER`, or `REGKIND_DEFAULT` and a
file name that is not a full path (a drive letter or `\\`), registers
the library under the full path it was found at; `REGKIND_NONE` does
not.

## 4. Registry

All keys are under `HKEY_CLASSES_ROOT`. A GUID is written
`{XXXXXXXX-XXXX-XXXX-XXXX-XXXXXXXXXXXX}` in upper case; versions and
lcids in lower-case hexadecimal without leading zeros.

### 4.1 RegisterTypeLib: the library

- `TypeLib\{libid}\major.minor` = the doc string, else the name.
- `...\major.minor\lcid\win32` = the path given (`win16` for
  `SYS_WIN16`).
- `...\major.minor\FLAGS` = the library flags in decimal.
- `...\major.minor\HELPDIR` = the help directory given; without one, a
  newly created `HELPDIR` gets the directory of the path (a trailing
  `\n` resource number dropped).

### 4.2 RegisterTypeLib: the interfaces

Each dispinterface (`TKIND_DISPATCH`, dual ones included) and each
interface marked `TYPEFLAG_FOLEAUTOMATION` gets:

- `Interface\{iid}` = the type's name;
- `ProxyStubClsid` and `ProxyStubClsid32` =
  `{00020424-0000-0000-C000-000000000046}` (the automation marshaller)
  for an interface or a dual dispinterface,
  `{00020420-0000-0000-C000-000000000046}` (`IDispatch`'s) for a plain
  dispinterface;
- `TypeLib` = `{libid}`, with the value `Version` = `major.minor`.

Other types (coclasses, modules, plain interfaces, records) are not
registered. A failure writing the library's keys is `E_FAIL`.

### 4.3 QueryPathOfRegTypeLib

The version used is the registered one with the same major version and
the highest minor version at or above the one asked for. The path is
`...\lcid\win32` tried for the lcid, then its primary language
(`lcid & 3FFh`), then 0. None of them: `TYPE_E_LIBNOTREGISTERED`.

### 4.4 UnRegisterTypeLib

Removes the `Interface` keys whose `TypeLib` names this library (found
by loading the registered file and listing its types, as 4.2 chose
them), then `TypeLib\{libid}\major.minor` with its subkeys, then
`TypeLib\{libid}` when nothing is left under it. A library not
registered is `TYPE_E_REGISTRYACCESS`.
