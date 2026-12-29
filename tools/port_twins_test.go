package main

import "testing"

func TestPortTwinCode(t *testing.T) {
	routines := []portRoutine{
		{name: "battle_first", addr: 0x80067000, text: []byte{8, 0, 0xe0, 3, 0, 0, 0, 0}, calls: []portRoutineCall{
			{0x80067010, 1, "battle.sound_queue"}, {0x80023bb4, -1, "AddPrim"}, {0x80023c00, -1, "memset"}},
			rodataAddr: 0x80010570, rodata: []byte{0x10, 0x70, 0x06, 0x80, 0x18}},
		{name: "battle.sound_queue", addr: 0x80067010, text: []byte{1, 2, 3, 4}},
		// lui $at, 0x8003; sw $ra, -0x4428($at)
		{name: "main.worker", addr: 0x80067020, text: []byte{3, 0x80, 1, 0x3c, 0xd8, 0xbb, 0x3f, 0xac}, wordsOnly: true},
	}
	got := string(portTwinCode("_", routines))
	want := `/* Written by make build EDITION=port: the words of each routine as the PS1
 * runs it, at its address, the port's C for it, which
 * src/port/test/twin_test.c compares, what each calls and its constant
 * data. */

PORT_GAME_CALL uint32_t outside_0() __asm__("_AddPrim");
PORT_GAME_CALL uint32_t outside_1() __asm__("_memset");

PORT_GAME_CALL uint32_t twin_0(uint32_t, uint32_t, uint32_t, uint32_t) __asm__("_battle_first");
static const uint32_t words_0[] = {
    0x03e00008, 0x00000000,
};
static uint32_t hits_0[2];
static const uint8_t rodata_0[] = {
    0x10, 0x70, 0x06, 0x80, 0x18,
};
static const callee_t calls_0[] = {
    {0x80067010, 1, NULL, "battle.sound_queue"},
    {0x80023bb4, -1, (native_t)outside_0, "AddPrim"},
    {0x80023c00, -1, (native_t)outside_1, "memset"},
};

PORT_GAME_CALL uint32_t twin_1(uint32_t, uint32_t, uint32_t, uint32_t) __asm__("_battle.sound_queue");
static const uint32_t words_1[] = {
    0x04030201,
};
static uint32_t hits_1[1];

static const uint32_t words_2[] = {
    0x3c018003, 0xac3fbbd8,
};
static uint32_t hits_2[2];

/* The words the routines keep their return address in, and 0. */
static const uint32_t return_words[] = { 0x8002bbd8, 0 };

static routine_t routines[3] = {
    {"battle_first", twin_0, 0x80067000, 2, words_0, hits_0, calls_0, 3, 0x80010570, rodata_0, 5},
    {"battle.sound_queue", twin_1, 0x80067010, 1, words_1, hits_1, NULL, 0, 0, NULL, 0},
    {"main.worker", NULL, 0x80067020, 2, words_2, hits_2, NULL, 0, 0, NULL, 0},
};
`
	if got != want {
		t.Fatalf("twin_code.h:\n%s", got)
	}
}

func TestPortCalls(t *testing.T) {
	words := func(list ...uint32) []byte {
		var text []byte
		for _, word := range list {
			text = append(text, byte(word), byte(word>>8), byte(word>>16), byte(word>>24))
		}
		return text
	}
	const (
		jal      = 0x0c000000 | 0x8001c0c4>>2&0x3ffffff // jal 0x8001c0c4
		jrRA     = 0x03e00008
		jrT2     = 0x01400008
		jalrT9   = 0x0320f809
		jInside  = 0x08000000 | 0x80067004>>2&0x3ffffff
		jOutside = 0x08000000 | 0x80067100>>2&0x3ffffff
	)
	for _, test := range []struct {
		text    []byte
		targets int
		leaves  bool
	}{
		{words(jal, 0, jrRA, 0), 1, false},
		{words(jInside, 0, jrRA, 0), 0, false},
		{words(jOutside, 0), 0, true},
		{words(jrT2, 0), 0, true},
		{words(jalrT9, 0, jrRA, 0), 0, true},
	} {
		targets, leaves := portCalls(0x80067000, test.text)
		if len(targets) != test.targets || leaves != test.leaves {
			t.Errorf("portCalls(% x) = %x, %v", test.text, targets, leaves)
		}
		if len(targets) == 1 && targets[0] != 0x8001c0c4 {
			t.Errorf("portCalls(% x) calls %#x", test.text, targets[0])
		}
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
