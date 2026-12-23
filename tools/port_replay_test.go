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
