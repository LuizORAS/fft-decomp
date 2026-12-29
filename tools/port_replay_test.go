package main

import (
	"path/filepath"
	"testing"
)

func TestReplayLibraryNames(t *testing.T) {
	for name, library := range map[string]bool{
		"g_psyq_gpu_printf": true,
		"psyq_cd_state":     true,
		"_stacksize":        true,
		"SetPolyF3":         true,
		"D_80032890":        false,
		"g_main_frame":      false,
		"main_system_x":     false,
		"":                  false,
	} {
		if replayLibraryName(name) != library {
			t.Errorf("%q: library %v", name, !library)
		}
	}
}

func TestReplayFunctionWordsCompareByName(t *testing.T) {
	m := &replayModule{spec: &moduleSpec{ID: "main"}, entries: map[uint32]string{0x800235ac: "FntPrint"}}
	if !sameFunction([]string{"main.FntPrint"}, m, 0x800235ac) {
		t.Error("the module's copy of the row is not the row")
	}
	if !sameFunction([]string{"SetPolyF3", "FntPrint"}, m, 0x800235ac) {
		t.Error("the row's own name is not the row")
	}
	if sameFunction([]string{"main.SetPolyF3"}, m, 0x800235ac) {
		t.Error("another function is the row")
	}
	if sameFunction([]string{"main.FntPrint"}, m, 0x800235b0) {
		t.Error("a word inside the row is the row")
	}
	if sameFunction(nil, m, 0x800235ac) {
		t.Error("a word of no function is the row")
	}
	effect := &replayModule{spec: &moduleSpec{ID: "effect-e004"}, entries: map[uint32]string{0x801c2500: "effect_update_ring_stack_mesh"}}
	if !sameFunction([]string{"effect_e004.effect_update_ring_stack_mesh"}, effect, 0x801c2500) {
		t.Error("the program's copy of an effect's row is not the row")
	}
}

func TestReplayAddressesGoBackToTheOriginal(t *testing.T) {
	// The trace's disc moved what follows 0x80020000 by 0x10 and what
	// follows 0x80030000 by 0x20.
	m := &replayModule{back: []replayPiece{{0x80020010, 0x10}, {0x80030020, 0x20}}}
	for at, want := range map[uint32]uint32{
		0x8001fffc: 0x8001fffc,
		0x80020010: 0x80020000,
		0x80030018: 0x80030008,
		0x80030020: 0x80030000,
	} {
		if got := m.toOriginal(at); got != want {
			t.Errorf("0x%08x: 0x%08x, want 0x%08x", at, got, want)
		}
	}
}

func TestReplayReadsAreRead(t *testing.T) {
	path := filepath.Join(t.TempDir(), "reads.txt")
	writeTestFile(t, path, []byte("80067000 1540096 1976 2277\n801df000 20480 60 65\n"))
	reads, err := readReplayReads(path)
	if err != nil {
		t.Fatal(err)
	}
	if len(reads) != 2 || reads[0] != (replayRead{0x80067000, 1540096, 1976, 2277}) || reads[1].first != 60 {
		t.Fatalf("reads %+v", reads)
	}
	for name, text := range map[string]string{
		"a short line":             "80067000 1540096 1976\n",
		"its end before its start": "80067000 1540096 2277 1976\n",
		"no address":               "x 1 2 3\n",
	} {
		writeTestFile(t, path, []byte(text))
		if _, err := readReplayReads(path); err == nil {
			t.Errorf("%s: no error", name)
		}
	}
}

func TestReplayInitRecordsLeaveTheirUnsetBytesOut(t *testing.T) {
	const record, secondary = 0x80100000, 0x80100100
	m := &replayModule{inits: []replayInit{
		{whole: true, count: 1, stride: 200, at: record},
		{count: 2, stride: 0x54, at: secondary},
	}}
	ram := new(traceMemory)
	set := func(addr, value uint32) { ram.ram[(addr-traceRAMBase)/4] = value }
	// One target, a unit, and two spectators; the second record's target
	// is a tile.
	set(record, 1|2<<16)
	set(secondary+0x54+0x18, 1<<16)
	for _, want := range []struct {
		addr, mask uint32
		why        string
	}{
		{record, 0, "the counts"},
		{record + 4, 0, "the unit's type and id"},
		{record + 8, 0xffffffff, "the unit's record past its result"},
		{record + 12, 0xffffffff, "the unit's end and the next target past target_count"},
		{record + 0xa4, 0xff000000, "the caster's type and id, then its result"},
		{record + 0xac, 0x0000ffff, "the caster's end, then the two spectators"},
		{record + 0xb0, 0xffffffff, "the spectators past spectator_count"},
		{record + 0xbc, 0x0000ffff, "the tile's type"},
		{record + 0xc4, 0x0000ffff, "the tile's padding, then the used weapon"},
		{secondary + 0x10, 0xff000000, "the caster's type and id, then its result"},
		{secondary + 0x1c, 0xffffff00, "a unit target's id, then its result on"},
		{secondary + 0x54 + 0x1c, 0, "a tile target's coordinates"},
		{secondary + 0x54 + 0x20, 0xffff0000, "a tile target's padding"},
		{secondary + 0x24, 0x0000ffff, "the used weapon"},
		{secondary + 0x54*2, 0, "past the records"},
	} {
		if mask := m.initUnset(ram, want.addr); mask != want.mask {
			t.Errorf("%08x (%s): mask %08x, want %08x", want.addr, want.why, mask, want.mask)
		}
	}
}

func TestReplayPacketsLeaveThePolyFT4PadsOut(t *testing.T) {
	const area, next = 0x80100000, 0x80100100
	m := &replayModule{packets: []replaySpan{{area, next, "a packet area"}, {next, next + 0x100, "the next frame's"}}}
	ram := new(traceMemory)
	set := func(addr, value uint32) { ram.ram[(addr-traceRAMBase)/4] = value }
	// A POLY_FT4, a POLY_F4 (5 words after its tag), then a POLY_FT4 whose
	// code sets the semi-transparency and raw-texture bits.
	set(area, 9<<24|0x0d491c)
	set(area+4, 0x2c808080)
	set(area+0x28, 5<<24|0x0d4950)
	set(area+0x2c, 0x28808080)
	set(area+0x40, 9<<24)
	set(area+0x44, 0x2f808080)
	// The next frame's area starts with its own POLY_FT4, past the first's
	// end, where its tags end.
	set(next, 9<<24)
	set(next+4, 0x2c808080)
	masks := m.packetUnset(ram)
	for _, want := range []struct {
		addr, mask uint32
		why        string
	}{
		{area + 0x18, 0, "the first's third vertex"},
		{area + 0x1c, 0xffff0000, "the first's pad1"},
		{area + 0x24, 0xffff0000, "the first's pad2"},
		{area + 0x28 + 0x10, 0, "the POLY_F4's last word"},
		{area + 0x40 + 0x1c, 0xffff0000, "the second's pad1"},
		{area + 0x40 + 0x24, 0xffff0000, "the second's pad2"},
		{area + 0x68 + 0x1c, 0, "past the primitives, where the tags end"},
		{next + 0x1c, 0xffff0000, "the next area's pad1"},
		{next + 0x24, 0xffff0000, "the next area's pad2"},
	} {
		if mask := masks[want.addr]; mask != want.mask {
			t.Errorf("%08x (%s): mask %08x, want %08x", want.addr, want.why, mask, want.mask)
		}
	}
}
