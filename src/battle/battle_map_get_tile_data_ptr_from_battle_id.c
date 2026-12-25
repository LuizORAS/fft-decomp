#include "fft/battle_map.h"
#include "psx/types.h"
#ifdef PORT
#    include "fft/port.h"
#endif

/* The tile of the map square of the unit with that battle id (battle_map_get_tile_data_pointer).
 * The unit lookup is not checked: an id without a runtime record is read through address 0
 * (QUIRKS.md). */
map_tile_t* battle_map_get_tile_data_ptr_from_battle_id(u32 battle_id) {
    battle_unit_t* unit = battle_unit_get_by_battle_id(battle_id & 0xffff);

#ifdef PORT
    /* A unit without a runtime record reads the RAM's start, as on the PS1 (QUIRKS.md). */
    unit = port_ram_if_null(unit);
#endif
    return battle_map_get_tile_data_pointer(unit->map_x, unit->map_y, unit->map_z);
}
