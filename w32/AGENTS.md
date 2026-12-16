# Win32 DLLs

- The [DLL map](../docs/structure/w32.md) identifies the owner of an API.
  Check the DLL's Makefile rule, exports, image base and imports before
  changing a public entry point. Most DLLs are freestanding.
- System DLLs can share data across processes. Check object ownership,
  cleanup on exit, and callbacks that can re-enter the DLL.
- `lib/w98disp.h` connects GDI32 and DirectDraw, `lib/w98d3d.h` connects
  DirectDraw and Direct3D. Check both sides of a shared struct change.
- Use `make help` to find the build and test for the affected DLL.
  [DirectX](../docs/directx/README.md) has a guide per component.
