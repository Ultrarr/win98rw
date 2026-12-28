/* DirectInput absolute axes after WinMM calibration.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef DINPUT_AXIS_H
#define DINPUT_AXIS_H
#include <stdint.h>

/* The two halves have different lengths. Keep the centre and both
 * limits exact, including ranges wider than INT32_MAX. */
static inline int32_t di_axis(uint16_t raw, int32_t lo, int32_t hi, uint32_t dead, uint32_t sat)
{
    if (!dead && sat == 10000 && !lo && hi == 65535)
        return raw;
    int positive = raw >= 32768;
    int32_t half = positive ? 32767 : 32768;
    int32_t dist = positive ? raw - 32768 : 32768 - raw;
    int32_t start = dead * half / 10000, end = sat * half / 10000;
    int64_t centre = lo + ((int64_t)hi - lo + 1) / 2;
    if (dist <= start)
        return (int32_t)centre;
    int32_t limit = positive ? hi : lo;
    if (dist >= end)
        return limit;
    int32_t width = end - start;
    int64_t span = positive ? hi - centre : centre - lo;
    int64_t offset = (span * (dist - start) + width / 2) / width;
    return (int32_t)(positive ? centre + offset : centre - offset);
}
#endif
