/* What the GTE operations of the twin test (gte_operations.c) call on 64-bit
 * Windows: the bridges to PSY-Z's GTE (bridge.h), which make build
 * EDITION=port names in the copies of the game's functions. */
unsigned Psyz_GteDataRead(unsigned reg) __asm__("bridge.Psyz_GteDataRead");
void Psyz_GteDataWrite(unsigned reg, unsigned value) __asm__("bridge.Psyz_GteDataWrite");
unsigned Psyz_GteCtrlRead(unsigned reg) __asm__("bridge.Psyz_GteCtrlRead");
void Psyz_GteCtrlWrite(unsigned reg, unsigned value) __asm__("bridge.Psyz_GteCtrlWrite");
void Psyz_GteCommand(unsigned command) __asm__("bridge.Psyz_GteCommand");
