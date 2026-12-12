/* Environment setting rules shared by kernel subsystems.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <stdio.h>
#include "../../kernel/settings.h"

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

int main(void)
{
    test_switches();
    test_memory();
    puts("settingtest: PASS");
    return 0;
}
