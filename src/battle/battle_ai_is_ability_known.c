#include "fft/battle_ai.h"
#include "fft/battle_unit.h"

/* Whether the unit has learned the given ability bit of a skillset: returns 1
 * for monsters (every ability known) and for skillsets the unit does not own.
 * Job skillsets 5..23 map to learned_abilities rows 0..18; the unit's own
 * primary or base-job skillset maps to row 0. */
s32 battle_ai_is_ability_known(s32 unit_id, s32 skillset_id, s32 bit) {
    battle_stats_t* unit = &g_battle_unit_stats[unit_id];

    if ((unit->unit_flags & UNIT_FLAG_MONSTER) != 0) {
        return 1;
    }
    if (skillset_id >= SKILLSET_ID_BASIC_SKILL && skillset_id < SKILLSET_ID_MIMIC) {
        skillset_id = skillset_id - SKILLSET_ID_BASIC_SKILL;
    } else {
        if (skillset_id != unit->primary_skillset && skillset_id != unit->base_job_skillset)
            return 1;
        skillset_id = 0;
    }
    return (unit->career.learned_abilities[skillset_id][bit / 8] & (0x80 >> (bit % 8))) != 0;
}
