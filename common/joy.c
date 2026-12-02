/* SPDX-License-Identifier: GPL-2.0-or-later
 * Game port joysticks: decoding a read of the port (see joy.h). Alone in
 * this file because the kernel needs only this. */
#include "joy.h"

void joy_decode(const struct joy_edge *e, int n, uint16_t out[4])
{
    for (int a = 0; a < 4; a++) {
        uint8_t bit = (uint8_t)(1u << a);
        out[a] = JOY_NOAXIS;
        if (n <= 0 || !(e[0].bits & bit) || (e[n - 1].bits & bit))
            continue;
        for (int i = n - 1; i > 0; i--)
            if ((e[i - 1].bits & bit) && !(e[i].bits & bit)) {
                uint32_t t = ((uint32_t)e[i].before + e[i].t + 1) / 2;
                out[a] = (uint16_t)(t >= JOY_NOAXIS ? JOY_NOAXIS - 1 : t);
                break;
            }
    }
}
