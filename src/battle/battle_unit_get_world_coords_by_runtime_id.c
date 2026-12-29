#include "fft/battle_unit.h"
#ifdef PORT
#    include "fft/port.h"
#endif

/* The integer world position of the unit with this runtime id, or 0 for a missing unit.
 * unit_copy_world_coords and unit_project_to_screen test
 * the result against -1 instead. */
SVECTOR* battle_unit_get_world_coords_by_runtime_id(u32 runtime_id) {
    battle_unit_t* unit = battle_unit_get_by_runtime_id(runtime_id & 0xffff);

    if (unit == 0) {
#ifdef PORT
        /* The callers read through it: the RAM's start, as on the PS1 (QUIRKS.md). */
        return port_ram_if_null(0);
#else
        return 0;
#endif
    }
    return &unit->world_coords;
}
