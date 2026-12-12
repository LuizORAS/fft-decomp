#include "psx/suzuki.h"
#include "psx/types.h"

/* Volatile view: the target re-reads the transfer flag on every poll. The
 * port's compiler refuses the second declaration, so its view is a cast. */
#ifdef PORT
#    define g_suzuki_sound_driver_flags (*(volatile s16*)&g_suzuki_sound_driver_flags)
#else
extern volatile s16 g_suzuki_sound_driver_flags;
#endif

/* With MAIN_SUZUKI_SOUND_SPU_TRANSFER_WAIT in flags, spin until the SPU transfer
 * callback clears the transfer-busy flag. Returns the first 16-bit field of the
 * current transfer status record while a transfer is still running, else 0. */
s16 suzuki_sound_wait_for_spu_transfer(s32 flags) {
    if (flags & MAIN_SUZUKI_SOUND_SPU_TRANSFER_WAIT) {
        while (g_suzuki_sound_driver_flags & MAIN_SUZUKI_SOUND_DRIVER_SPU_TRANSFER) { }
    }
    if (g_suzuki_sound_driver_flags & MAIN_SUZUKI_SOUND_DRIVER_SPU_TRANSFER) {
        return g_suzuki_sound_spu_transfer_status_records[g_suzuki_sound_spu_transfer_status_index].status;
    }
    return 0;
}
