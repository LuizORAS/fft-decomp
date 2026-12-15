#include "psx/gte.h"
#include "psx/libgte.h"

/* Transform `input` by the GTE's rotation and translation into the 32-bit `output` (translation plus
 * rotation x input / 4096, MVMVA) and return the GTE's error flags, also stored in `flag`. About 100 functions
 * (the camera, effects, units, the map) transform their points this way. */
void RotTrans(SVECTOR* input, VECTOR* output, long* flag) {
/* The port runs the same GTE command on PSY-Z's GTE. */
#ifdef PORT
    gte_RotTrans(input, output, flag);
#else
    long result;
    PSYQ_GTE_ROTTRANS(input, output, result);
    *flag = result;
#endif
}
