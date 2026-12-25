#include "fft/battle_action.h"
#include "fft/battle_status.h"
#include "psx/types.h"

/* Run battle_status_resolve_unit_changes as a preview (action state PREVIEW during the call, EXECUTE
 * after). Nothing on the disc references it. */
void battle_status_resolve_unit_changes_in_preview(s32 unit_id, s32 removal_only) {
    g_battle_action_state = BATTLE_ACTION_STATE_PREVIEW;
    battle_status_resolve_unit_changes(unit_id, removal_only);
    g_battle_action_state = BATTLE_ACTION_STATE_EXECUTE;
}
