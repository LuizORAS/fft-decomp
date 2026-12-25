#include "psx/gte.h"
#include "psx/libgte.h"

/* Same as RotTrans with 16-bit (saturated) components in `output`; the third is stored as a full 32-bit value, over
 * the vector's padding. wldcore_map_draw_path_animation and wldcore_map_draw_visible_routes use it. */
void RotTransSV(SVECTOR* input, SVECTOR* output, s32* flag) {
/* The port runs the same GTE command on PSY-Z's GTE. The PS1's code stores IR3 whole, over vz and the padding
 * after it. */
#ifdef PORT
    gte_ldv0(input);
    gte_rtv0tr();
    ((u32*)output)[1] = Psyz_GteDataRead(PSYQ_GTE_DATA_IR3);
    output->vx = Psyz_GteDataRead(PSYQ_GTE_DATA_IR1);
    output->vy = Psyz_GteDataRead(PSYQ_GTE_DATA_IR2);
    *flag = Psyz_GteCtrlRead(PSYQ_GTE_CTRL_FLAG);
#else
    s32 result;
    PSYQ_GTE_ROTTRANSSV(input, output, result);
    *flag = result;
#endif
}
