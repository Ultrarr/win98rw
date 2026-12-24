/* Colours, vertices and matrices of the Direct3D 8 and 9 tests.
 * SPDX-License-Identifier: GPL-2.0-or-later */
struct tlv { float x, y, z, rhw; DWORD c; };

static int iabs(int v) { return v < 0 ? -v : v; }

static int near_col(DWORD a, DWORD b, int tol)
{
    return iabs((int)(a >> 16 & 255) - (int)(b >> 16 & 255)) <= tol &&
           iabs((int)(a >> 8 & 255) - (int)(b >> 8 & 255)) <= tol && iabs((int)(a & 255) - (int)(b & 255)) <= tol;
}

static void tl_quad(struct tlv *v, float x0, float y0, float x1, float y1, float z, DWORD c)
{
    struct tlv q[6] = { { x0, y0, z, 1, c }, { x1, y0, z, 1, c }, { x0, y1, z, 1, c },
                        { x1, y0, z, 1, c }, { x1, y1, z, 1, c }, { x0, y1, z, 1, c } };
    memcpy(v, q, sizeof q);
}

/* the projection of all tests: 90 degrees vertical, 4:3, near 1, far 100 */
static void mat_proj(D3DMATRIX *m)
{
    memset(m, 0, sizeof *m);
    float q = 100.0f / 99.0f;
    m->_11 = 0.75f;
    m->_22 = 1.0f;
    m->_33 = q;
    m->_34 = 1.0f;
    m->_43 = -q;
}
