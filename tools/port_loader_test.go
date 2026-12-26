package main

import (
	"strings"
	"testing"
)

// portLoaderTestConfig has a MAIN with the start-up's rows, a Psy-Q table
// that holds one of its functions and a game table that holds a function of
// MAIN, and a BATTLE whose table holds one of its own functions, one of an
// effect's (In) and the address of a data row; an edit of each option; and
// the disc with a mixed file.
func portLoaderTestConfig() *projectConfig {
	hash := strings.Repeat("ab", 8)
	sum := strings.Repeat("cd", 32)
	mainModule := &moduleSpec{ID: "main", File: "SCUS_942.21", Load: 0x8000f800, Size: 0x1000, SHA256: sum, SourceDir: "src/main",
		Functions: []functionSpec{
			{Addr: 0x80010000, Size: 8, Name: "main_a", Hash: hash},
			{Addr: 0x80010008, Size: 8, Name: "VSync", Hash: hash, Source: "src/lib/psyq/libetc/VSync.c",
				Rodata: []rodataSpec{{Addr: 0x80010100, Size: 4, Hash: hash}}},
		},
		Data: []symbolSpec{
			{Addr: 0x80010200, Name: "g_psyq_etc_table"},
			{Addr: 0x80010210, Name: "g_main_table"},
			{Addr: 0x80010300, Name: "g_psyq_crt_saved_ra"}, {Addr: 0x80010400, Name: "g_psyq_crt_bss_end"},
			{Addr: 0x80010404, Name: "_ramsize"}, {Addr: 0x80010408, Name: "_stacksize"},
			{Addr: 0x80010410, Name: "g_psyq_crt_heap_base"}, {Addr: 0x80010414, Name: "g_psyq_crt_heap_size"},
		},
		Relocations: []relocationSpec{
			{Addr: 0x80010204, To: "VSync"},
			{Addr: 0x80010214, To: "VSync"},
			{Addr: 0x80010218, To: "main_a"},
		},
	}
	battle := &moduleSpec{ID: "battle", File: "BATTLE.BIN", Load: 0x80067000, Size: 0x800, SHA256: sum, SourceDir: "src/battle",
		Functions: []functionSpec{{Addr: 0x80067000, Size: 16, Name: "battle_a", Hash: hash}},
		Data:      []symbolSpec{{Addr: 0x80067100, Name: "g_battle_table"}},
		Relocations: []relocationSpec{
			{Addr: 0x80067108, To: "g_battle_table"},
			{Addr: 0x80067100, To: "battle_a"},
			{Addr: 0x80067104, To: "effect_a", In: "effect-e001"},
		},
	}
	effect := &moduleSpec{ID: "effect-e001", File: "EFFECT/E001.BIN", Load: 0x801c2500, Size: 0x100, SHA256: sum, SourceDir: "src/effect",
		Functions: []functionSpec{{Addr: 0x801c2500, Size: 8, Name: "effect_a", Hash: hash}}}
	size := func(value int) *int { return &value }
	return &projectConfig{
		Modules: []*moduleSpec{mainModule, battle, effect},
		byID:    map[string]*moduleSpec{"main": mainModule, "battle": battle, "effect-e001": effect},
		Disc: &discLayout{Entries: []discEntry{
			{LBA: 23, File: "SYSTEM.CNF", Size: size(68)},
			{LBA: 24, File: "SCUS_942.21"},
			{LBA: 26, File: "BATTLE.BIN"},
			{LBA: 27, Dir: "EFFECT"},
			{LBA: 28, File: "EFFECT/E001.BIN"},
			{LBA: 29, File: "OPEN/FFTST.STR", Size: size(2336*3 + 1), Type: "mixed"},
		}},
		Edits: &editsFile{Edits: []dataEdit{
			{Module: "battle", Addr: 0x80067200, Bytes: []byte{1, 2}, Option: "FIX_BUGS", Switch: "names", Hash: hash},
			{File: "EVENT/TEST.BIN", Offset: 0x10, Bytes: []byte{3}, Option: "IMPROVEMENTS", Switch: "names", Hash: hash},
		}},
		Switches: &switchesFile{Groups: []switchGroup{{"screens", "Screens"}},
			Switches: []changeSwitch{{Name: "other", Group: "screens", When: "now"}, {Name: "names", Group: "screens", When: "load"}}},
	}
}

func TestPortLoaderTable(t *testing.T) {
	config := portLoaderTestConfig()
	table, counts, err := portLoaderTable(config, &buildEdition{Name: "port", Options: []string{"FIX_BUGS", "PORT"}})
	if err != nil {
		t.Fatal(err)
	}
	if counts != (portLoaderCounts{modules: 3, rows: 4, words: 4, edits: 1, files: 5, psyq: 1}) {
		t.Fatalf("counts: %+v", counts)
	}
	text := string(table)
	hash := "{0xab, 0xab, 0xab, 0xab, 0xab, 0xab, 0xab, 0xab}"
	for _, want := range []string{
		`const char port_loader_options[] = "FIX_BUGS PORT";`,
		// A module: its file, load, size, sha256, rows and words.
		`{"main", "SCUS_942.21", 0x8000f800, 4096, {0xcd, 0xcd,`,
		`, 0, 2, 0, 2},`,
		`{"battle", "BATTLE.BIN", 0x80067000, 2048, {`,
		`, 2, 1, 2, 2},`,
		`, 3, 1, 4, 0},`,
		"const int port_loader_module_count = 3;\nconst int port_loader_main = 0;",
		// The rows, numbered across the modules, with their .rodata.
		`{"main_a", 0, 0x80010000, 8, ` + hash + `, 0, 0},`,
		`{"VSync", 0, 0x80010008, 8, ` + hash + `, 0, 1},`,
		`{"effect_a", 2, 0x801c2500, 8, ` + hash + `, 1, 0},`,
		`{0x80010100, 4, ` + hash + `},`,
		// MAIN's game table keeps its words, its Psy-Q table's word goes;
		// BATTLE's own function and the effect's, by address; its data
		// row's address is no function word.
		"    {0x80010214, 1},\n    {0x80010218, 0},\n    {0x80067100, 2},\n    {0x80067104, 3},\n};\nconst int port_loader_word_count = 4;",
		// The FIX_BUGS edit, in BATTLE's file at its offset; the
		// IMPROVEMENTS edit is not the edition's.
		"static const uint8_t edit_0[] = {0x01, 0x02};",
		`{"BATTLE.BIN", 0x200, 2, edit_0, ` + hash + `, "FIX_BUGS", "battle 0x80067200", 1},`,
		"const int port_loader_edit_count = 1;",
		// The files: a module's size from its module, a mixed file's in
		// 2048-byte sectors.
		`{"SYSTEM.CNF", 23, 68},`, `{"SCUS_942.21", 24, 4096},`, `{"OPEN/FFTST.STR", 29, 8192},`,
		"const port_loader_crt_t port_loader_crt = {0x80010300, 0x80010400, 0x80010404, 0x80010408, 0x80010410, 0x80010414};",
	} {
		if !strings.Contains(text, want) {
			t.Fatalf("the table lacks %q:\n%s", want, text)
		}
	}
	if strings.Contains(text, "0x80010204") || strings.Contains(text, "0x80067108") {
		t.Fatalf("a word that is no function word:\n%s", text)
	}

	config.Edits.Edits[0].Switch = "none"
	if _, _, err := portLoaderTable(config, &buildEdition{Name: "port", Options: []string{"FIX_BUGS"}}); err == nil || !strings.Contains(err.Error(), "the edit at battle 0x80067200 names no switch") {
		t.Fatalf("an edit without a switch: %v", err)
	}
	config = portLoaderTestConfig()
	config.Modules[1].Functions[0].Hash = ""
	if _, _, err := portLoaderTable(config, &buildEdition{Name: "port"}); err == nil || !strings.Contains(err.Error(), "battle battle_a has no hash") {
		t.Fatalf("a row without a hash: %v", err)
	}
	config = portLoaderTestConfig()
	config.Modules[0].Data = config.Modules[0].Data[:3]
	if _, _, err := portLoaderTable(config, &buildEdition{Name: "port"}); err == nil || !strings.Contains(err.Error(), "data row g_psyq_crt_bss_end") {
		t.Fatalf("without the start-up's rows: %v", err)
	}
}

func TestCStringLiteral(t *testing.T) {
	if got := cStringLiteral("a\"b\\c\n"); got != `"a\"b\\c\012"` {
		t.Fatalf("literal: %s", got)
	}
	if got := cByteList([]byte{0, 0xff}); got != "{0x00, 0xff}" {
		t.Fatalf("bytes: %s", got)
	}
}
