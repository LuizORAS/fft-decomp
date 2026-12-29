#include "fft/world.h"
#include "psx/libc.h"
#ifdef PORT
#    include "fft/port.h"
#endif

/* Make the selected formation unit current: latch its index, fill its HP and MP, copy its status
 * summary, identity and stat details into the selected-unit display records and the unit into the
 * preview record (world_formation_copy_unit_to_temp), and ask every unit panel to redraw. An egg
 * hides the status banner; a unit staged while it is hidden brings it back nine frames later
 * (world_formation_step_unit_selection_slide). The shops stage their units the same way.
 *
 * The three display-data groups are copied separately before the full unit
 * snapshot. O1 preserves the target's load/store order and direct array
 * reference in the final branch; O2 emits 364 bytes instead of 388. */
void world_formation_stage_selected_unit(void) {
    /* Preserve the target's unused 128-byte stack area. */
    u8 unused[128];
    world_unit_t** units;
    s32 index;
#ifdef PORT
    world_unit_t* unit;
#endif

    g_world_formation_selected_unit_index_latch = g_world_formation_selected_unit_index;
    index = g_world_formation_selected_unit_index;
    units = g_world_formation_unit_pointers;
#ifdef PORT
    /* The Soldier Office's empty list has no unit: the RAM's start stands for it, as on the PS1 (QUIRKS.md). */
    unit = port_ram_if_null(units[index]);
    unit->status.gauges[BATTLE_MENU_UNIT_STATUS_GAUGE_HP].value
        = unit->status.gauges[BATTLE_MENU_UNIT_STATUS_GAUGE_HP].max;
    unit->status.gauges[BATTLE_MENU_UNIT_STATUS_GAUGE_MP].value
        = unit->status.gauges[BATTLE_MENU_UNIT_STATUS_GAUGE_MP].max;
    /* The status starts the record, and bcopy copies nothing from address 0. */
    bcopy(&units[index]->status, &g_world_selected_unit_stat_summary, sizeof(battle_menu_unit_status_record_t));
    bcopy(&unit->identity, &g_world_selected_unit_identity, sizeof(world_menu_unit_status_identity_t));
    bcopy(&unit->move, &g_world_selected_unit_stat_detail, 0x40);
    world_formation_copy_unit_to_temp(index, WORLD_FORMATION_PREVIEW_RECORD);
    if (g_world_status_display_thread_params.flags == MENU_STATUS_PANEL_HIDDEN) {
        g_world_formation_unit_slide_pending = !(unit->gender_flags & UNIT_FLAG_EGG);
    } else {
        g_world_status_display_thread_params.flags
            = (unit->gender_flags & UNIT_FLAG_EGG) ? MENU_STATUS_PANEL_HIDDEN : 0;
    }
#else
    units[index]->status.gauges[BATTLE_MENU_UNIT_STATUS_GAUGE_HP].value
        = units[index]->status.gauges[BATTLE_MENU_UNIT_STATUS_GAUGE_HP].max;
    units[index]->status.gauges[BATTLE_MENU_UNIT_STATUS_GAUGE_MP].value
        = units[index]->status.gauges[BATTLE_MENU_UNIT_STATUS_GAUGE_MP].max;
    bcopy(&units[index]->status, &g_world_selected_unit_stat_summary, sizeof(battle_menu_unit_status_record_t));
    bcopy(&units[g_world_formation_selected_unit_index]->identity, &g_world_selected_unit_identity,
        sizeof(world_menu_unit_status_identity_t));
    bcopy(&units[g_world_formation_selected_unit_index]->move, &g_world_selected_unit_stat_detail, 0x40);
    world_formation_copy_unit_to_temp(g_world_formation_selected_unit_index, WORLD_FORMATION_PREVIEW_RECORD);
    if (g_world_status_display_thread_params.flags == MENU_STATUS_PANEL_HIDDEN) {
        g_world_formation_unit_slide_pending
            = !(units[g_world_formation_selected_unit_index]->gender_flags & UNIT_FLAG_EGG);
    } else {
        g_world_status_display_thread_params.flags
            = (g_world_formation_unit_pointers[g_world_formation_selected_unit_index]->gender_flags & UNIT_FLAG_EGG)
            ? MENU_STATUS_PANEL_HIDDEN
            : 0;
    }
#endif
    world_menu_request_unit_panel_redraw();
}
