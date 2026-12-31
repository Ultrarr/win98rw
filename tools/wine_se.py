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
        # DirectX 8.1 HAL paints the focus window during Release. Creation
        # also delivers activation messages when the two windows differ.
        insert(2778, "static BOOL se_split_release, se_split_create;")
        insert(3312, "    se_split_release = TRUE;")
        insert(3314, "    se_split_release = FALSE;")
        insert(3418, "    se_split_create = TRUE;")
        insert(3460, "    se_split_create = FALSE;")
        edit(2784, "message != WM_IME_NOTIFY",
             "message != WM_IME_NOTIFY"
             " && !((se_split_release || se_split_create) && hwnd == focus_window"
             " && (message == WM_NCPAINT || message == WM_ERASEBKGND || message == WM_GETTEXT))"
             " && !(se_split_create && hwnd == focus_window"
             " && (message == WM_NCACTIVATE || message == WM_ACTIVATE || message == WM_KILLFOCUS))")

        def sequence(start, end, expected):
            if "struct message " not in lines[start] or lines[end].strip() != "};":
                raise ValueError(f"Review message sequence at {start}")
            for i in range(start + 2, end - 1):
                lines[i] = ""
            for i, event in enumerate(expected, start + 2):
                if i >= end - 1:
                    raise ValueError("Too many expected messages")
                lines[i] = "        {" + event + "},"

        sequence(2897, 2909, [
            "WM_WINDOWPOSCHANGING, DEVICE_WINDOW", "WM_WINDOWPOSCHANGED, DEVICE_WINDOW",
            "WM_MOVE, DEVICE_WINDOW", "WM_SIZE, DEVICE_WINDOW",
            "WM_ACTIVATE, DEVICE_WINDOW", "WM_SETFOCUS, DEVICE_WINDOW",
            "WM_DISPLAYCHANGE, DEVICE_WINDOW",
        ])
        # A desktop mode set by the caller survives deactivation and Release.
        sequence(2910, 2934, [
            "WM_ACTIVATE, FOCUS_WINDOW, TRUE, WA_INACTIVE, D3DERR_DEVICENOTRESET",
            "WM_ACTIVATEAPP, FOCUS_WINDOW, TRUE, FALSE, D3DERR_DEVICELOST",
        ])
        sequence(2935, 2941, [
            "WM_WINDOWPOSCHANGING, FOCUS_WINDOW", "WM_ACTIVATEAPP, DEVICE_WINDOW, TRUE, TRUE",
        ])
        # The application receives SC_RESTORE before the default procedure resizes the window.
        lines[2970:2974] = [lines[2973], *lines[2970:2973]]
        for i in (3156, 3158):
            lines[i] = lines[i].replace("focus_window", "device_window")
        # The SE image defaults to 8 bits when no depth is specified.
        # Match the Wine desktop at 32 bits. D3D8TEST also covers 8 and 16.
        insert(3173, "    devmode.dmFields |= DM_BITSPERPEL; devmode.dmBitsPerPel = 32;")
        edit(3235, "D3DERR_DEVICENOTRESET", "D3DERR_DEVICELOST")
        for i in (3209, 3210, 3239, 3240, 3269, 3270, 4387, 4388, 4390, 4417, 4418, 4419, 4420):
            lines[i] = lines[i].replace("registry_mode.dmPelsWidth", "user32_width").replace(
                "registry_mode.dmPelsHeight", "user32_height")
        edit(4340, "d3d_width, d3d_height", "user32_width, user32_height")

        # Reset after displacement and loss of focus drops the hook.
        # Deactivation must not displace the caller's mode a second time.
        edit(3244, "SUCCEEDED(hr)", "hr == D3DERR_DEVICELOST")
        edit(3244, "Failed to reset device", "Unexpected reset result")
        edit(3256, "!expect_messages->message", "expect_messages == focus_loss_messages_hidden")
        edit(3256, "Expected message %#x for window %#x, but didn't receive it.",
             "Unexpected display change (next message %#x, window %#x).")

        # Reset resizes a hidden presentation window without showing it.
        for i in (3025, 3026, 3027):
            lines[i] = ""
        edit(3023, "FALSE,  0}", "FALSE,  0, ~0U, &windowpos}")
        edit(3463, "!windowpos.cx && !windowpos.cy",
             "windowpos.cx == d3d_width && windowpos.cy == d3d_height")
        edit(3464, "windowpos.flags == (SWP_SHOWWINDOW | SWP_NOMOVE | SWP_NOSIZE)",
             "!(windowpos.flags & SWP_SHOWWINDOW)")
        edit(3470, "device_style & WS_VISIBLE", "!(device_style & WS_VISIBLE)")
        edit(3470, "to be visible", "to stay hidden")
        # Entering fullscreen via Reset hooks the presentation window.
        for i in (3593, 3669):
            edit(i, "device_window", "focus_window")
            edit(i + 4, "focus_window", "device_window")
        for i in (4037, 4069):
            edit(i, " | WS_VISIBLE", "")
        for i in (4042, 4073):
            edit(i, " | WS_EX_TOPMOST", "")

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
