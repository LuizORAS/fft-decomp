package main

import "testing"

func TestPortTwinCode(t *testing.T) {
	battle := &moduleSpec{ID: "battle"}
	twins := []portTwin{
		{battle, &functionSpec{Name: "battle_first", Addr: 0x80067000, Size: 8}, "battle_first", "rows/battle/battle_first.o"},
		{battle, &functionSpec{Name: "sound_queue", Addr: 0x80067010, Size: 4}, "battle.sound_queue", "rows/battle/sound_queue.o"},
	}
	got := string(portTwinCode("_", twins, [][]byte{{8, 0, 0xe0, 3, 0, 0, 0, 0}, {1, 2, 3, 4}}))
	want := `/* Written by make build EDITION=port from the routines in assembly: each one's
 * words at its PS1 address and its C twin, which src/port/test/twin_test.c
 * compares. */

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
