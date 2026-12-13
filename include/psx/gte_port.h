#ifndef PSX_GTE_PORT_H
#define PSX_GTE_PORT_H

/* The GTE in the native port: PSY-Z's, by register and by command, under the
 * DMPSX names of the inline GTE operations (psx/gte_inline.h and
 * psx/gte_inline_split.h are the PS1's; psx/gte.h takes each build's). */

#include "psx/gte_regs.h"
#include "psx/types.h"

u32 Psyz_GteDataRead(u32 reg);
void Psyz_GteDataWrite(u32 reg, u32 value);
u32 Psyz_GteCtrlRead(u32 reg);
void Psyz_GteCtrlWrite(u32 reg, u32 value);
void Psyz_GteCommand(u32 command);

/* Load the rotation matrix and the translation vector from a MATRIX. */
#define gte_SetRotMatrix(r0)                                                                                           \
    (Psyz_GteCtrlWrite(PSYQ_GTE_CTRL_R11_R12, ((const u32*)(r0))[0]),                                                  \
        Psyz_GteCtrlWrite(PSYQ_GTE_CTRL_R13_R21, ((const u32*)(r0))[1]),                                               \
        Psyz_GteCtrlWrite(PSYQ_GTE_CTRL_R22_R23, ((const u32*)(r0))[2]),                                               \
        Psyz_GteCtrlWrite(PSYQ_GTE_CTRL_R31_R32, ((const u32*)(r0))[3]),                                               \
        Psyz_GteCtrlWrite(PSYQ_GTE_CTRL_R33, ((const u32*)(r0))[4]))
#define gte_SetTransMatrix(r0)                                                                                         \
    (Psyz_GteCtrlWrite(PSYQ_GTE_CTRL_TRX, ((const u32*)(r0))[5]),                                                      \
        Psyz_GteCtrlWrite(PSYQ_GTE_CTRL_TRY, ((const u32*)(r0))[6]),                                                   \
        Psyz_GteCtrlWrite(PSYQ_GTE_CTRL_TRZ, ((const u32*)(r0))[7]))

/* Load V0, or V0, V1 and V2, from SVECTORs. */
#define gte_ldv0(r0)                                                                                                   \
    (Psyz_GteDataWrite(PSYQ_GTE_DATA_VXY0, ((const u32*)(r0))[0]),                                                     \
        Psyz_GteDataWrite(PSYQ_GTE_DATA_VZ0, ((const u32*)(r0))[1]))
#define gte_ldv3(r0, r1, r2)                                                                                           \
    (gte_ldv0(r0), Psyz_GteDataWrite(PSYQ_GTE_DATA_VXY1, ((const u32*)(r1))[0]),                                       \
        Psyz_GteDataWrite(PSYQ_GTE_DATA_VZ1, ((const u32*)(r1))[1]),                                                   \
        Psyz_GteDataWrite(PSYQ_GTE_DATA_VXY2, ((const u32*)(r2))[0]),                                                  \
        Psyz_GteDataWrite(PSYQ_GTE_DATA_VZ2, ((const u32*)(r2))[1]))

/* Load the screen coordinates and the depths of the last three vertices, and
 * the depths of four. */
#define gte_ldsxy3(r0, r1, r2)                                                                                         \
    (Psyz_GteDataWrite(PSYQ_GTE_DATA_SXY0, r0), Psyz_GteDataWrite(PSYQ_GTE_DATA_SXY1, r1),                             \
        Psyz_GteDataWrite(PSYQ_GTE_DATA_SXY2, r2))
#define gte_ldsz3(r0, r1, r2)                                                                                          \
    (Psyz_GteDataWrite(PSYQ_GTE_DATA_SZ1, r0), Psyz_GteDataWrite(PSYQ_GTE_DATA_SZ2, r1),                               \
        Psyz_GteDataWrite(PSYQ_GTE_DATA_SZ3, r2))
#define gte_ldsz4(r0, r1, r2, r3) (Psyz_GteDataWrite(PSYQ_GTE_DATA_SZ0, r0), gte_ldsz3(r1, r2, r3))

/* MVMVA: rotate V0 by the rotation matrix, and add the translation vector. */
#define gte_rtv0()   Psyz_GteCommand(0x486012)
#define gte_rtv0tr() Psyz_GteCommand(0x480012)
/* RTPS and RTPT: perspective-transform V0, or V0, V1 and V2. */
#define gte_rtps() Psyz_GteCommand(0x180001)
#define gte_rtpt() Psyz_GteCommand(0x280030)
/* NCLIP: the sign of the screen triangle's area, negative facing away. */
#define gte_nclip() Psyz_GteCommand(0x1400006)
/* AVSZ3 and AVSZ4: the ordering table slot of three or four depths. */
#define gte_avsz3() Psyz_GteCommand(0x158002d)
#define gte_avsz4() Psyz_GteCommand(0x168002e)
/* NCS and NCT: the light's color on the normal V0, or on V0, V1 and V2. */
#define gte_ncs() Psyz_GteCommand(0xc8041e)
#define gte_nct() Psyz_GteCommand(0xd80420)

/* Store MAC1-MAC3 to a VECTOR, the FLAG register, the last screen
 * coordinates or the last three, NCLIP's MAC0, AVSZ's OTZ, and the last
 * color or the last three to CVECTORs. */
#define gte_stlvnl(r0)                                                                                                 \
    ((r0)->vx = Psyz_GteDataRead(PSYQ_GTE_DATA_MAC1), (r0)->vy = Psyz_GteDataRead(PSYQ_GTE_DATA_MAC2),                 \
        (r0)->vz = Psyz_GteDataRead(PSYQ_GTE_DATA_MAC3))
#define gte_stflg(r0) (*(u32*)(r0) = Psyz_GteCtrlRead(PSYQ_GTE_CTRL_FLAG))
#define gte_stsxy(r0) (*(u32*)(r0) = Psyz_GteDataRead(PSYQ_GTE_DATA_SXY2))
#define gte_stsxy3(r0, r1, r2)                                                                                         \
    (*(u32*)(r0) = Psyz_GteDataRead(PSYQ_GTE_DATA_SXY0), *(u32*)(r1) = Psyz_GteDataRead(PSYQ_GTE_DATA_SXY1),           \
        *(u32*)(r2) = Psyz_GteDataRead(PSYQ_GTE_DATA_SXY2))
#define gte_stopz(r0) (*(s32*)(r0) = Psyz_GteDataRead(PSYQ_GTE_DATA_MAC0))
#define gte_stotz(r0) (*(s32*)(r0) = Psyz_GteDataRead(PSYQ_GTE_DATA_OTZ))
#define gte_strgb(r0) (*(u32*)(r0) = Psyz_GteDataRead(PSYQ_GTE_DATA_RGB2))
#define gte_strgb3(r0, r1, r2)                                                                                         \
    (*(u32*)(r0) = Psyz_GteDataRead(PSYQ_GTE_DATA_RGB0), *(u32*)(r1) = Psyz_GteDataRead(PSYQ_GTE_DATA_RGB1),           \
        *(u32*)(r2) = Psyz_GteDataRead(PSYQ_GTE_DATA_RGB2))

/* RotTrans: V0 from an SVECTOR, rotated and translated to a VECTOR, and the
 * FLAG. */
#define gte_RotTrans(r1, r2, r3) (gte_ldv0(r1), gte_rtv0tr(), gte_stlvnl(r2), gte_stflg(r3))

/* The PS1's split-statement forms, which differ only in how they compile. */
#define gte_ldv0_split(r0)             gte_ldv0(r0)
#define gte_ldv3_split(r0, r1, r2)     gte_ldv3(r0, r1, r2)
#define gte_rtps_split()               gte_rtps()
#define gte_rtpt_split()               gte_rtpt()
#define gte_stsxy_split(r0)            gte_stsxy(r0)
#define gte_stsxy3_split(r0, r1, r2)   gte_stsxy3(r0, r1, r2)
#define gte_RotTrans_split(r1, r2, r3) gte_RotTrans(r1, r2, r3)

#endif
