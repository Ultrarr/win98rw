/* Environment setting rules shared by kernel subsystems.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <stdio.h>
#include "../../kernel/settings.h"
#include "../../common/isasound.h"

static const char *value;
const char *vmm_getenv(const char *name)
{
    (void)name;
    return value;
}

static void test_switches(void)
{
    assert(!setting_is_off(NULL) && !setting_off_or_zero(NULL));
    assert(!setting_is_off("") && !setting_is_off("o"));
    assert(!setting_is_off("ON") && !setting_is_off("0"));
    assert(setting_is_off("Of") && !setting_off_or_zero("Of"));
    assert(setting_is_off("off ") && !setting_off_or_zero("off "));
    assert(setting_is_off("oFf") && setting_off_or_zero("oFf"));
    assert(setting_off_or_zero("0") && !setting_off_or_zero("00"));
    value = NULL;
    assert(!vmm_flag("flag"));
    value = "1";
    assert(vmm_flag("flag"));
    value = "10";
    assert(!vmm_flag("flag"));
}

static void test_memory(void)
{
    value = NULL;
    assert(vmm_memory_kb("size") == 0);
    value = "auto";
    assert(vmm_memory_kb("size") == 0);
    value = "01234K";
    assert(vmm_memory_kb("size") == 1234);
    value = "419430400000";
    assert(vmm_memory_kb("size") == 0x400000u);
}

static void test_sound(void)
{
    struct isa_sound cfg = parse_isa_sound(NULL, SOUND_FIRST);
    assert(!cfg.valid && sound_get(&cfg, SOUND_BASE, 0x220) == 0x220);
    cfg = parse_isa_sound("  a22f I10 d1  H5 P330 T6  ", SOUND_FIRST);
    assert(sound_get(&cfg, SOUND_BASE, 0) == 0x22f);
    assert(sound_get(&cfg, SOUND_IRQ, 0) == 10);
    assert(sound_get(&cfg, SOUND_DMA8, 0) == 1);
    assert(sound_get(&cfg, SOUND_DMA16, 0) == 5);
    assert(sound_get(&cfg, SOUND_MPU, 0) == 0x330);
    cfg = parse_isa_sound("A530 I9 D0", SOUND_LAST_VALID);
    assert(sound_get(&cfg, SOUND_BASE, 0) == 0x530);
    assert(sound_get(&cfg, SOUND_DMA8, 1) == 0);
    assert(sound_get(&cfg, SOUND_DMA16, 0xff) == 0xff);
    const char *repeated = "A A240 I5 I7 IZ xD3 P3Fa";
    cfg = parse_isa_sound(repeated, SOUND_FIRST);
    assert(sound_get(&cfg, SOUND_BASE, 0x220) == 0x220);
    assert(sound_get(&cfg, SOUND_IRQ, 0) == 5);
    assert(sound_get(&cfg, SOUND_DMA8, 1) == 1);
    assert(sound_get(&cfg, SOUND_MPU, 0) == 0x3fa);
    cfg = parse_isa_sound(repeated, SOUND_LAST_VALID);
    assert(sound_get(&cfg, SOUND_BASE, 0) == 0x240);
    assert(sound_get(&cfg, SOUND_IRQ, 0) == 7);
    assert(sound_get(&cfg, SOUND_DMA8, 1) == 1);
    cfg = parse_isa_sound("A220X P", SOUND_FIRST);
    assert(sound_get(&cfg, SOUND_BASE, 0) == 0x220);
    assert(sound_get(&cfg, SOUND_MPU, 0x330) == 0x330);

    struct isa_res r;
    assert(parse_isa_resources("IO 220-22F,388-38B,330-331 IRQ 7 DMA 1", &r));
    assert(r.nio == 3 && r.io[0] == 0x220 && r.iolen[0] == 16 && r.io[1] == 0x388 && r.iolen[1] == 4);
    assert(r.io[2] == 0x330 && r.iolen[2] == 2 && r.irq == 7 && r.ndma == 1 && r.dma[0] == 1);
    assert(parse_isa_resources("io 530-537 irq 10 dma 0,3", &r) && r.irq == 10 && r.ndma == 2 && r.dma[1] == 3);
    assert(parse_isa_resources("IO 201 IRQ 5", &r) && r.iolen[0] == 1 && !r.ndma);
    assert(parse_isa_resources("IO 388-38B", &r) && r.nio == 1 && r.irq == 0xFF && !r.ndma);   /* an AdLib */
    assert(!parse_isa_resources("IRQ 5 DMA 1", &r));               /* no ports */
    assert(!parse_isa_resources("IO 22F-220 IRQ 5", &r));          /* backwards */
    assert(!parse_isa_resources("IRQ 16 IO 220", &r));
    assert(!parse_isa_resources("IO 220X IRQ 5", &r));
    assert(!parse_isa_resources("220 IRQ 5", &r));                /* no keyword */
    assert(!parse_isa_resources(NULL, &r));
}

int main(void)
{
    test_switches();
    test_memory();
    test_sound();
    puts("settingtest: PASS");
    return 0;
}
