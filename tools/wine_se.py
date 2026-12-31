"""Check the pinned Wine Direct3D tests against Windows 98 SE. See docs/directx/winetest.md.
SPDX-License-Identifier: GPL-2.0-or-later
"""

import hashlib
from pathlib import Path
import sys


def adapt(module, source, name="device.c"):
    path = f"./{module}/{name}"
    manifest = Path(__file__).resolve().parents[1] / "tests/wine/SHA256SUMS"
    if f"{hashlib.sha256(source).hexdigest()}  {path}" not in manifest.read_text().splitlines():
        raise ValueError(f"Unverified Wine source: {path}")
    lines = [""] + source.decode().splitlines()

    def edit(number, old, new):
        if lines[number].count(old) != 1:
            raise ValueError(f"Review SE expectation at {path}:{number}: {old}")
        lines[number] = lines[number].replace(old, new)

    def insert(number, code):
        lines[number] = f'{code}\n#line {number} "{name}"\n{lines[number]}'

    if module == "d3d8":
        # The managed surface and the containing texture report different second unlocks.
        edit(5760, "? D3D_OK", "&& resources[r].pool != D3DPOOL_MANAGED ? D3D_OK")
        edit(5903, "hr == D3D_OK",
             "hr == (resources[r].pool == D3DPOOL_MANAGED ? D3DERR_DRIVERINTERNALERROR : D3D_OK)")
        # DX8.1 REF reports independent caps. Test odd edges against the relevant one.
        edit(6902, "cube_pow2 == tex_pow2", "cube_pow2")
        edit(6902, "Cube texture and 2d texture pow2 restrictions mismatch.", "Missing cube power-of-two restriction.")
        edit(6903, "vol_pow2 == tex_pow2", "vol_pow2")
        edit(6903, "Volume texture and 2d texture pow2 restrictions mismatch.", "Missing volume power-of-two restriction.")
        edit(6937, "tex_pow2", "cube_pow2")
        edit(6951, "tex_pow2", "vol_pow2")
        edit(8426, "SUCCEEDED(hr)", "hr == D3DERR_INVALIDCALL")
        edit(8426, "Failed to update texture", "Unexpected locked-level update result")

        # A managed lock maps one subresource. Verify independent storage across unlocks.
        # Keep the original byte offsets for system and scratch allocations.
        for cube, start, end in ((False, 9088, 9101), (True, 9127, 9142)):
            iface = "IDirect3DCubeTexture8" if cube else "IDirect3DTexture8"
            args = "texture_cube, i, j" if cube else "texture_2d, i"
            tag = "i * level_count + j + 1" if cube else "i + 1"
            loop = ("for (i = 0; i < 6; ++i) for (j = 0; j < level_count; ++j)" if cube
                    else "for (i = 0; i < level_count; ++i)")
            insert(start, f'''                if (FAILED(hr)) continue;
                if (pools[pool_idx].pool == D3DPOOL_MANAGED)
                {{
                    ok(map_desc.Pitch > 0 && !!map_desc.pBits, "Invalid managed mapping.\\n");
                    if (map_desc.pBits) *(BYTE *)map_desc.pBits = {tag};
                }}
                else''')
            insert(end, f'''            if (pools[pool_idx].pool == D3DPOOL_MANAGED)
            {{
                {loop}
                {{
                    hr = {iface}_LockRect({args}, &map_desc, NULL, D3DLOCK_READONLY);
                    ok(hr == D3D_OK, "Managed relock failed, hr %#lx.\\n", hr);
                    if (FAILED(hr)) continue;
                    ok(map_desc.pBits && *(BYTE *)map_desc.pBits == {tag}, "Lost managed subresource %u.\\n", {tag});
                    hr = {iface}_UnlockRect({args});
                    ok(hr == D3D_OK, "Managed unlock failed, hr %#lx.\\n", hr);
                }}
            }}''')
    elif module != "d3d9":
        raise ValueError(module)

    # D32 matching follows the software device's depth support, independent of the host GPU.
    for number in ((8996, 9001) if module == "d3d8" else (12689, 12694)):
        query = (f"IDirect3D{module[-1]}_CheckDeviceFormat(d3d, D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, "
                 "D3DFMT_X8R8G8B8, D3DUSAGE_DEPTHSTENCIL, D3DRTYPE_SURFACE, D3DFMT_D32)")
        edit(number, "hr == D3DERR_NOTAVAILABLE || broken(hr == D3DERR_INVALIDCALL /* Windows 10 */)",
             f"hr == {query}")
    return "\n".join(lines[1:]) + "\n"


if __name__ == "__main__":
    _, module, src, dst = sys.argv
    Path(dst).write_bytes(adapt(module, Path(src).read_bytes(), Path(src).name).encode())
