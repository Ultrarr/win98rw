/* MPU-401 UART for WINMM. SPDX-License-Identifier: GPL-2.0-or-later */
static u8 mpu_state;                    /* 0 not probed, 1 present, 2 absent */
static u16 mpu;

static int mpu_ready(void)              /* may write: DRR (bit 6) clear */
{
    for (u32 i = 0; i < 30000; i++) {
        u8 s = inb((u16)(mpu + 1));
        if (!(s & 0x80))
            (void)inb(mpu);             /* drop incoming data, or the port stalls */
        if (!(s & 0x40))
            return 1;
    }
    return 0;
}

static int mpu_cmd(u8 c)
{
    if (!mpu_ready())
        return 0;
    outb((u16)(mpu + 1), c);
    for (u32 i = 0; i < 30000; i++)
        if (!(inb((u16)(mpu + 1)) & 0x80) && inb(mpu) == 0xFE)
            return 1;
    return 0;
}

int mpu_probe(void)
{
    if (mpu_state)
        return mpu_state == 1;
    mpu_state = 2;
    mpu = card.mpu ? card.mpu : 0x330;
    if (!mpu_cmd(0xFF) && !mpu_cmd(0xFF))   /* reset (a port in UART mode ignores the first) */
        return 0;
    mpu_cmd(0x3F);                      /* UART mode */
    mpu_state = 1;
    dbgout("winmm: MPU-401 at %x\n", mpu);
    return 1;
}

static void put(u8 b)
{
    if (mpu_ready())
        outb(mpu, b);
}
