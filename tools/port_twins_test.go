package main

import "testing"

func TestPortTwinCode(t *testing.T) {
	routines := []portRoutine{
		{"battle_first", 0x80067000, []byte{8, 0, 0xe0, 3, 0, 0, 0, 0}},
		{"battle.sound_queue", 0x80067010, []byte{1, 2, 3, 4}},
	}
	got := string(portTwinCode("_", routines))
	want := `/* Written by make build EDITION=port: the words of each routine as the PS1
 * runs it, at its address, and the port's C for it, which
 * src/port/test/twin_test.c compares. */

uint32_t twin_0(uint32_t, uint32_t, uint32_t, uint32_t) __asm__("_battle_first");
static const uint32_t words_0[] = {
    0x03e00008, 0x00000000,
};
static uint32_t hits_0[2];

uint32_t twin_1(uint32_t, uint32_t, uint32_t, uint32_t) __asm__("_battle.sound_queue");
static const uint32_t words_1[] = {
    0x04030201,
};
static uint32_t hits_1[1];

static routine_t routines[2] = {
    {"battle_first", twin_0, 0x80067000, 2, words_0, hits_0},
    {"battle.sound_queue", twin_1, 0x80067010, 1, words_1, hits_1},
};
`
	if got != want {
		t.Fatalf("twin_code.h:\n%s", got)
	}
}

func TestPortReplacesAssembly(t *testing.T) {
	for source, want := range map[string]bool{
		"#ifdef PORT\n    return 0;\n#else\n    __asm__(\"nop\");\n#endif\n": true,
		"#ifdef PORT\n    return 0;\n#endif\n":                               false,
		"    __asm__(\"nop\");\n":                                            false,
		"#ifdef FIX_BUGS\n    __asm__(\"nop\");\n#endif\n":                   false,
	} {
		if got := portReplacesAssembly([]byte(source)); got != want {
			t.Errorf("portReplacesAssembly(%q) = %v", source, got)
		}
	}
}
