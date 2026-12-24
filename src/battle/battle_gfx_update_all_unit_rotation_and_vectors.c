#include "fft/battle_camera.h"
#include "fft/battle_gfx.h"
#include "fft/battle_map.h"
#include "fft/battle_move.h"
#include "psx/libgte.h"
#ifdef PORT
#    include "fft/port.h"
#endif

/* Projects every display unit into camera space.
 *
 * Refreshes each item-effect origin and ordering-table depth. Terrain depth
 * lowers grounded units, while In Water, Float, and Walk on Water select
 * their original exceptions. */
void battle_gfx_update_all_unit_rotation_and_vectors(void) {
    VECTOR transformed;
    SVECTOR screen;
    SVECTOR adjusted;
    long gte_flag;
    battle_unit_t* unit;
    map_tile_t* tile;
    battle_move_effective_flags_e movement_flags;

    SetRotMatrix(&g_battle_camera_matrix);
    SetTransMatrix(&g_battle_camera_matrix);

    unit = g_battle_unit_list_head;
    while (unit != 0) {
        battle_unit_copy_draw_coords(&screen, unit);
        RotTrans(&screen, &transformed, &unit->gte_flag);

        if ((unit->sprite_display_flags & BATTLE_SPRITE_DISPLAY_HORIZONTAL_FLIP) != 0) {
            unit->camera_relative_x = transformed.vx - unit->screen_offset.vx;
        } else {
            unit->camera_relative_x = transformed.vx + unit->screen_offset.vx;
        }
        if ((unit->sprite_display_flags & BATTLE_SPRITE_DISPLAY_VERTICAL_FLIP) != 0) {
            unit->camera_relative_y = transformed.vy - unit->screen_offset.vy;
        } else {
            unit->camera_relative_y = transformed.vy + unit->screen_offset.vy;
        }

        tile = battle_map_get_tile_data_pointer(
            unit->world_coords.vx / BATTLE_MAP_TILE_SIZE, unit->world_coords.vz / BATTLE_MAP_TILE_SIZE, unit->map_z);
#ifdef PORT
        /* An off-map point has no tile: the RAM's start stands for it, as on the PS1 (QUIRKS.md). */
        tile = port_ram_if_null(tile);
#endif
        if (unit->step_phase != BATTLE_MOVE_STEP_PHASE_NONE) {
            if ((tile->surface.depth_bias) != 0) {
                battle_camera_get_step_sort_point_biased(&screen, &adjusted);
            } else {
                battle_camera_get_step_sort_point_unbiased(&screen, &adjusted);
            }
        } else if ((tile->surface.depth_bias) != 0) {
            battle_camera_get_tile_sort_point_biased(&screen, &adjusted);
        } else {
            battle_camera_get_tile_sort_point_unbiased(&screen, &adjusted);
        }

        if (unit->stats != 0) {
            movement_flags = battle_move_get_effective_flags(unit->stats);
            if ((movement_flags & BATTLE_EFFECTIVE_MOVEMENT_IN_WATER) != 0) {
                if (tile->depth_half_height.depth != 0) {
                    adjusted.vy -= 12;
                }
            } else if ((movement_flags & BATTLE_EFFECTIVE_MOVEMENT_FLOAT) == 0) {
                if ((movement_flags & BATTLE_EFFECTIVE_MOVEMENT_ON_WATER) == 0) {
                    adjusted.vy -= tile->depth_half_height.depth * 12;
                }
            }
        }

        RotTrans(&adjusted, &transformed, &gte_flag);
        unit->otag_depth_index = transformed.vz / 4;
        unit = unit->previous;
    }
}
