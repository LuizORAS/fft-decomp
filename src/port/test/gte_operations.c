/* Each GTE operation of the game's code (psx/gte.h), as a function. The PS1's
 * compiler builds these, whose words twin_test.c runs, and so does the
 * port's, against which it compares them. */
#include "psx/gte.h"
#include "psx/libgte.h"

void test_gte_SetRotMatrix(MATRIX* matrix) {
    gte_SetRotMatrix(matrix);
}

void test_gte_SetTransMatrix(MATRIX* matrix) {
    gte_SetTransMatrix(matrix);
}

void test_gte_ldv0(SVECTOR* v0) {
    gte_ldv0(v0);
}

void test_gte_ldv0_split(SVECTOR* v0) {
    gte_ldv0_split(v0);
}

void test_gte_ldv3(SVECTOR* v0, SVECTOR* v1, SVECTOR* v2) {
    gte_ldv3(v0, v1, v2);
}

void test_gte_ldv3_split(SVECTOR* v0, SVECTOR* v1, SVECTOR* v2) {
    gte_ldv3_split(v0, v1, v2);
}

void test_gte_rtv0tr(void) {
    gte_rtv0tr();
}

void test_gte_rtps(void) {
    gte_rtps();
}

void test_gte_rtps_split(void) {
    gte_rtps_split();
}

void test_gte_rtpt(void) {
    gte_rtpt();
}

void test_gte_rtpt_split(void) {
    gte_rtpt_split();
}

void test_gte_stlvnl(VECTOR* out) {
    gte_stlvnl(out);
}

void test_gte_stflg(s32* flag) {
    gte_stflg(flag);
}

void test_gte_stsxy(s32* xy) {
    gte_stsxy(xy);
}

void test_gte_stsxy_split(s32* xy) {
    gte_stsxy_split(xy);
}

void test_gte_stsxy3(s32* xy0, s32* xy1, s32* xy2) {
    gte_stsxy3(xy0, xy1, xy2);
}

void test_gte_stsxy3_split(s32* xy0, s32* xy1, s32* xy2) {
    gte_stsxy3_split(xy0, xy1, xy2);
}

void test_gte_RotTrans(SVECTOR* v0, VECTOR* out, s32* flag) {
    gte_RotTrans(v0, out, flag);
}

void test_gte_RotTrans_split(SVECTOR* v0, VECTOR* out, s32* flag) {
    gte_RotTrans_split(v0, out, flag);
}
