#include "fft/battle_unit.h"

/* Clear every unit slot's event staging state and exit mode (g_battle_unit_status_staging_data); the
 * event interpreter calls it once on entry, and a chained event (`goto restart_*`) does not clear it
 * again. BATTLE and WORLD compile this text. */
void unit_clear_status_staging_data(void) {
    s32 i;

#ifdef PORT
    /* The first event after the module loads finds no staging record; the PS1 zeroes kernel RAM (QUIRKS.md). */
    if (g_battle_unit_status_staging_data == 0) {
        return;
    }
#endif
    for (i = 0; i < BATTLE_UNIT_SLOT_COUNT; i++) {
        g_battle_unit_status_staging_data->state[i] = UNIT_STATUS_STAGING_NONE;
        g_battle_unit_status_staging_data->inflict_status_mode[i] = UNIT_INFLICT_STATUS_MODE_NONE;
    }
}
