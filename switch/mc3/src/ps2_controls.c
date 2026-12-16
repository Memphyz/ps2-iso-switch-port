/* The PS2's button layout as the default one.
 *
 * The game reads its layouts from assets_x.dat. The record of the default
 * Xbox layout is replaced in the guest's buffer as it is read, so the files on
 * the card stay as they are. Both records come from the user's disc
 * (tools/ps2_controls.py). MC3_PS2_CONTROLS=0 keeps the Xbox's.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ps2_controls.h"

extern void (*xbox_file_read_hook)(void *buf, size_t len, int64_t offset);

static void replace_table(void *buf, size_t len, int64_t offset)
{
    const int64_t size = sizeof table_xbox;
    int64_t from = offset > TABLE_AT ? offset : TABLE_AT;
    int64_t to = offset + (int64_t)len < TABLE_AT + size ? offset + (int64_t)len : TABLE_AT + size;
    if (offset < 0 || from >= to)
        return;
    char *at = (char *)buf + (from - offset);
    /* the hook does not say which file it is: the bytes do */
    if (memcmp(at, table_xbox + (from - TABLE_AT), (size_t)(to - from)) != 0)
        return;
    const char *setting = getenv("MC3_PS2_CONTROLS");
    if (setting && strcmp(setting, "0") == 0)
        return;
    memcpy(at, table_ps2 + (from - TABLE_AT), (size_t)(to - from));
    fprintf(stderr, "[controls] PS2 layout in place of the Xbox's\n");
}

__attribute__((constructor)) static void install_hook(void)
{
    xbox_file_read_hook = replace_table;
}
