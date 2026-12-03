#include "fft/battle.h"
#include "fft/battle_script.h"
#include "fft/battle_unit.h"
#include "fft/thread.h"

/* Undo an event's status changes on a staged unit (state 1), unless the scenario's finish operation
 * has bit 0x8000: restore its saved statuses, counts, HP, team and death counter, queue the graphics
 * of what the event added or removed, then apply the exit mode that the Inflict Status command left
 * (1 revive at 1 HP with Critical, 2 Crystal, 3 Poison) through battle_status_resolve_unit_changes,
 * restore the charged CT and refresh the graphics. State 2 marks the unit done. BATTLE and WORLD
 * compile this text. */
void unit_apply_staged_status_data(s32 battle_id, s32 runtime_id) {
    battle_stats_t* unit;
    s32 i;
    s32 byte_index;
    s32 mask;
    u8 inflict_status_mode;
    if (!(battle_script_get_current_scenario_finish_operation() & 0x8000)
        && g_battle_unit_status_staging_data->state[battle_id] == UNIT_STATUS_STAGING_SAVED) {
        unit = battle_unit_get_stats_from_battle_id(battle_id);
        for (i = 0; i < BATTLE_STATUS_BYTE_COUNT; i++) {
            g_battle_unit_status_staging_data->added[battle_id][i]
                = unit->status_sets.current[i] ^ g_battle_unit_status_staging_data->current[battle_id][i];
            g_battle_unit_status_staging_data->removed[battle_id][i]
                |= g_battle_unit_status_staging_data->added[battle_id][i]
                & g_battle_unit_status_staging_data->current[battle_id][i];
            g_battle_unit_status_staging_data->added[battle_id][i] &= unit->status_sets.current[i];
        }
        for (i = 0; i < BATTLE_STATUS_BYTE_COUNT; i++) {
            unit->status_sets.innate[i] = g_battle_unit_status_staging_data->innate[battle_id][i];
            unit->inflicted_status[i] = g_battle_unit_status_staging_data->inflicted[battle_id][i];
            unit->status_sets.current[i] = g_battle_unit_status_staging_data->current[battle_id][i];
        }
        for (i = 0; i < BATTLE_TIMED_STATUS_COUNT; i++) {
            unit->status_ct[i] = g_battle_unit_status_staging_data->status_ct[battle_id][i];
        }
        unit->hp = g_battle_unit_status_staging_data->hp[battle_id];
        unit->team_flags = g_battle_unit_status_staging_data->team_flags[battle_id];
        unit->death_counter = g_battle_unit_status_staging_data->death_counter[battle_id];
        g_thread_call_target = (void (*)(void))battle_status_queue_runtime_graphics_flag_change;
        for (i = 0; i < BATTLE_STATUS_COUNT; i++) {
            byte_index = i / 8;
            mask = 0x80 >> (i % 8);
            if (g_battle_unit_status_staging_data->added[battle_id][byte_index] & mask) {
                thread_call_on_main_stack(BATTLE_STATUS_HANDLER_INDEX(i), 0, battle_id);
            }
            if (g_battle_unit_status_staging_data->removed[battle_id][byte_index] & mask) {
                thread_call_on_main_stack(BATTLE_STATUS_HANDLER_INDEX(i), 1, battle_id);
            }
        }
        if (g_battle_unit_status_staging_data->removed[battle_id][BATTLE_STATUS_BYTE_INDEX(BATTLE_STATUS_ID_JUMP)]
            & BATTLE_STATUS_BYTE_MASK(BATTLE_STATUS_ID_JUMP)) {
            g_battle_unit_status_staging_data->jump_float_flags |= UNIT_STATUS_STAGING_JUMP_REMOVED;
        }
        if (g_battle_unit_status_staging_data->removed[battle_id][BATTLE_STATUS_BYTE_INDEX(BATTLE_STATUS_ID_FLOAT)]
            & BATTLE_STATUS_BYTE_MASK(BATTLE_STATUS_ID_FLOAT)) {
            g_battle_unit_status_staging_data->jump_float_flags |= UNIT_STATUS_STAGING_FLOAT_REMOVED;
        }
        inflict_status_mode = g_battle_unit_status_staging_data->inflict_status_mode[battle_id];
        if (inflict_status_mode != UNIT_INFLICT_STATUS_MODE_NONE) {
            if (inflict_status_mode == UNIT_INFLICT_STATUS_MODE_POISON) {
                unit->action.status_changes.infliction[BATTLE_STATUS_BYTE_INDEX(BATTLE_STATUS_ID_POISON)]
                    |= BATTLE_STATUS_BYTE_MASK(BATTLE_STATUS_ID_POISON);
            } else if (inflict_status_mode == UNIT_INFLICT_STATUS_MODE_CRYSTAL) {
                unit->action.status_changes.infliction[BATTLE_STATUS_BYTE_INDEX(BATTLE_STATUS_ID_CRYSTAL)]
                    |= BATTLE_STATUS_BYTE_MASK(BATTLE_STATUS_ID_CRYSTAL);
            } else if (inflict_status_mode == UNIT_INFLICT_STATUS_MODE_REVIVE) {
                unit->hp = 1;
                unit->action.status_changes.infliction[BATTLE_STATUS_BYTE_INDEX(BATTLE_STATUS_ID_CRITICAL)]
                    |= BATTLE_STATUS_BYTE_MASK(BATTLE_STATUS_ID_CRITICAL);
                unit->action.status_changes.removal[BATTLE_STATUS_BYTE_INDEX(BATTLE_STATUS_ID_DEAD)]
                    |= BATTLE_STATUS_BYTE_MASK(BATTLE_STATUS_ID_DEAD);
            }
            g_thread_call_target = (void (*)(void))battle_status_resolve_unit_changes;
            thread_call_on_main_stack(battle_id, 1);
        }
        if (!(unit->status_sets.current[BATTLE_STATUS_BYTE_INDEX(BATTLE_STATUS_ID_CHARGING)]
                & (BATTLE_STATUS_BYTE_MASK(BATTLE_STATUS_ID_CHARGING) | BATTLE_STATUS_BYTE_MASK(BATTLE_STATUS_ID_JUMP)
                    | BATTLE_STATUS_BYTE_MASK(BATTLE_STATUS_ID_PERFORMING)))) {
            unit->charged_ability_ct = 0xff;
        } else {
            unit->charged_ability_ct = g_battle_unit_status_staging_data->charged_ability_ct[battle_id];
        }
        g_battle_unit_status_staging_data->state[battle_id] = UNIT_STATUS_STAGING_RESTORED;
        g_thread_call_target = (void (*)(void))battle_unit_update_graphics_by_runtime_id;
        thread_call_on_main_stack(runtime_id);
    }
}
