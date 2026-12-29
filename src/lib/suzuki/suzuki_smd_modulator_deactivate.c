#include "psx/suzuki.h"

/* Deactivates a modulator and returns its remaining flags, whose high half, all that
 * suzuki_smd_update_modulators adds to the channel, is 0. */
s32 suzuki_smd_modulator_deactivate(suzuki_modulator_t* modulator) {
    return (u16)(modulator->flags &= ~SUZUKI_MODULATOR_ACTIVE);
}
