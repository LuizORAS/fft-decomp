#include "fft/battle.h"
#include "fft/battle_map.h"
#include "fft/battle_target.h"
#include "psx/types.h"

/* Project the cursor tile and draw the map cursor and its tile glow, while the cursor is
 * visible (battle_target_update_cursor). */
void battle_target_draw_cursor_and_tile_glow(void) {
    SVECTOR secondary;
    SVECTOR tertiary;
    SVECTOR corner0;
    SVECTOR corner1;
    SVECTOR corner2;
    SVECTOR corner3;
    VECTOR primary;
    s32 depth;
    s32 result;
    map_tile_t* tile;

    battle_target_project_cursor_tile_to_screen(&primary, &secondary, &tertiary);
    /* The projected z is the ordering-table depth for the cursor glow. */
    depth = primary.vz / 4;
    battle_gfx_draw_map_selection_cursor(&secondary, main_gfx_get_otag());
    /* The polygon routine reads the same three 16-bit values in renderer x, z, y order. */
#ifdef PORT
    /* The routine writes four corners in a row, as the PS1's stack lays these out (QUIRKS.md). */
    {
        SVECTOR corners[4];

        result = battle_target_calculate_cursor_tile_polygon(&secondary, g_battle_cursor_z, corners);
        corner0 = corners[0];
        corner1 = corners[1];
        corner2 = corners[2];
        corner3 = corners[3];
    }
#else
    result = battle_target_calculate_cursor_tile_polygon(&secondary, g_battle_cursor_z, &corner0);
#endif
    tile = battle_map_get_tile_data_pointer(
        secondary.vx / BATTLE_MAP_TILE_SIZE, secondary.vz / BATTLE_MAP_TILE_SIZE, g_battle_cursor_z);
    battle_gfx_build_cursor_tile_glow(
        tile->flags.untargetable, result, &corner0, &corner1, &corner2, &corner3, main_gfx_get_otag() + depth);
}
