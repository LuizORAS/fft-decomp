#include "fft/battle.h"
#include "fft/battle_action.h"
#include "fft/battle_formula.h"
#include "psx/types.h"

/* The target's affinities for the weapon's element (battle_formula_apply_element_affinities). Unlike
 * battle_formula_apply_ability_element, the strike never tests Oil or Float (QUIRKS.md). */
void battle_formula_apply_weapon_element(void) {
#ifdef IMPROVEMENTS
    /* The Developer's Cut lets Oil double a fire weapon's stored damage, as a fire ability's (QUIRKS.md). */
    u8 element;
    battle_action_data_t* action;

    element = g_battle_action_current_ability.weapon_data.element;
    if ((g_battle_action_target->status_sets.current[BATTLE_STATUS_BYTE_INDEX(BATTLE_STATUS_ID_OIL)]
            & BATTLE_STATUS_BYTE_MASK(BATTLE_STATUS_ID_OIL))
        && (element & BATTLE_ELEMENT_FIRE)) {
        action = g_battle_action_target_data;
        action->hp_damage = action->hp_damage * 2;
        action->status_changes.removal[BATTLE_STATUS_BYTE_INDEX(BATTLE_STATUS_ID_OIL)]
            |= BATTLE_STATUS_BYTE_MASK(BATTLE_STATUS_ID_OIL);
        if (battle_status_modify_inflictions(0) != 0) {
            g_battle_action_target_data->attack_type = BATTLE_ACTION_TYPE_STATUS_CHANGE;
        }
    }
    battle_formula_apply_element_affinities(element);
#else
    battle_formula_apply_element_affinities(g_battle_action_current_ability.weapon_data.element);
#endif
}
