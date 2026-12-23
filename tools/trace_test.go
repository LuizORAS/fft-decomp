package main

import (
	"bytes"
	"encoding/binary"
	"errors"
	"io"
	"os"
	"path/filepath"
	"regexp"
	"slices"
	"strings"
	"testing"
)

const testTraceEvents = `# fft-trace 2 orbonne
B bfc0441c 445833461
W 1 0 8001f6ec 1 446446500
S 8001dd10 446450000
B 8001dd10 446500000
w 7 446600000
R 8005b2c4
B 8005b2c8 447000000
R 8005b2c4
O 133 8019d680
N 2 80143c18
P 00000800
A suzuki_sound_play_sfx 80045364
r 0
C CdControl e 80057700 80045678 200000
B 8005b2c8 447050000
r 1
C CdRead 1 80060000 8004569c
r 1
c 1 447100000
y CdReadSync 0 800456a4
T 80024e3c 447200000
G 1
K 447300000
Q 447400000
Z 00000001 80042670
W 2 2 801394d8 3 447500000
w 9 447600000
E 4 2
`

func TestTraceEventsAreChecked(t *testing.T) {
	dir := t.TempDir()
	path := filepath.Join(dir, traceEventsName)
	writeTestFile(t, path, []byte(testTraceEvents))
	stats, err := checkTraceEvents(path)
	if err != nil {
		t.Fatal(err)
	}
	if stats.session != "orbonne" || stats.waits != 2 || stats.frames != 4 || stats.ticks != 1 || stats.budgets != 1 ||
		stats.rolls != 2 || stats.sectors != 1 || stats.stream != 1 {
		t.Fatalf("stats %+v", stats)
	}
	for name, broken := range map[string]string{
		"no header":            strings.Replace(testTraceEvents, "# fft-trace 2 orbonne\n", "", 1),
		"another version":      strings.Replace(testTraceEvents, "fft-trace 2", "fft-trace 1", 1),
		"no end":               strings.Replace(testTraceEvents, "E 4 2\n", "", 1),
		"wrong end":            strings.Replace(testTraceEvents, "E 4 2", "E 4 3", 1),
		"a wait skipped":       strings.Replace(testTraceEvents, "W 2 2", "W 3 2", 1),
		"no return":            strings.Replace(testTraceEvents, "w 7 446600000\n", "", 1),
		"a return of no wait":  strings.Replace(testTraceEvents, "R 8005b2c4\nB", "w 1 1\nB", 1),
		"VSync(1) as a wait":   strings.Replace(testTraceEvents, "W 2 2", "W 2 1", 1),
		"an unknown kind":      strings.Replace(testTraceEvents, "G 1", "X 1", 1),
		"a misshapen line":     strings.Replace(testTraceEvents, "P 00000800", "P 800", 1),
		"a line after the end": testTraceEvents + "B 00000000 1\n",
		"a call not returned":  strings.Replace(testTraceEvents, "r 0\n", "", 1),
		"a return of no call":  strings.Replace(testTraceEvents, "P 00000800\n", "P 00000800\nr 0\n", 1),
		"a wait in a call":     strings.Replace(testTraceEvents, "r 1\nc 1", "W 2 0 801394d8 3 447080000\nw 1 447090000\nr 1\nc 1", 1),
		"the end in a call":    strings.Replace(testTraceEvents, "w 9 447600000\n", "w 9 447600000\nA suzuki_sound_quit 80045364\n", 1),
	} {
		writeTestFile(t, path, []byte(broken))
		if _, err := checkTraceEvents(path); err == nil {
			t.Errorf("%s: no error", name)
		}
	}
}

// testTraceRecord is one record of ram.bin.
func testTraceRecord(magic, wait uint32, runs ...[]uint32) []byte {
	var payload []uint32
	for _, run := range runs {
		payload = append(payload, run...)
	}
	var b bytes.Buffer
	binary.Write(&b, binary.LittleEndian, []uint32{magic, wait, uint32(len(payload))})
	binary.Write(&b, binary.LittleEndian, payload)
	return b.Bytes()
}

func TestTraceRAMRecordsRebuildTheMemory(t *testing.T) {
	data := append(testTraceRecord(traceRecordMagic, 1, []uint32{0x80010000, 2, 7, 8}, []uint32{0x1f800000, 1, 9}),
		testTraceRecord(traceRecordMagic, 2, []uint32{0x80010004, 1, 5}, []uint32{0x801ffffc, 1, 6})...)
	reader := newTraceRAMReader(bytes.NewReader(data))
	var memory traceMemory
	for want := uint32(1); want <= 2; want++ {
		wait, runs, err := reader.read()
		if err != nil || wait != want {
			t.Fatalf("record %d: wait %d, %v", want, wait, err)
		}
		memory.apply(runs)
	}
	if _, _, err := reader.read(); !errors.Is(err, io.EOF) {
		t.Fatalf("after the last record: %v", err)
	}
	if memory.ram[0x10000/4] != 7 || memory.ram[0x10004/4] != 5 || memory.ram[len(memory.ram)-1] != 6 || memory.scratch[0] != 9 {
		t.Fatal("the records did not rebuild the memory")
	}
	for name, broken := range map[string][]byte{
		"no mark":           testTraceRecord(0, 1, []uint32{0x80010000, 1, 7}),
		"out of order":      testTraceRecord(traceRecordMagic, 2, []uint32{0x80010000, 1, 7}),
		"past the RAM":      testTraceRecord(traceRecordMagic, 1, []uint32{0x801ffffc, 2, 7, 8}),
		"outside memory":    testTraceRecord(traceRecordMagic, 1, []uint32{0x00010000, 1, 7}),
		"unaligned":         testTraceRecord(traceRecordMagic, 1, []uint32{0x80010002, 1, 7}),
		"an empty run":      testTraceRecord(traceRecordMagic, 1, []uint32{0x80010000, 0}),
		"past the record":   testTraceRecord(traceRecordMagic, 1, []uint32{0x80010000, 3, 7}),
		"a truncated count": testTraceRecord(traceRecordMagic, 1, []uint32{0x80010000}),
		"a truncated file":  testTraceRecord(traceRecordMagic, 1, []uint32{0x80010000, 1, 7})[:14],
	} {
		if _, _, err := newTraceRAMReader(bytes.NewReader(broken)).read(); err == nil || errors.Is(err, io.EOF) {
			t.Errorf("%s: %v", name, err)
		}
	}
}

func TestTraceSummariesCompareOnlyLikeRuns(t *testing.T) {
	a := "session orbonne\nversion 2\ndisc d.cue 1\nemulator e\nframes 2\n"
	if !sameTraceInputs(a, strings.Replace(a, "frames 2", "frames 3", 1)) {
		t.Fatal("two runs of one disc and emulator are not alike")
	}
	if sameTraceInputs(a, strings.Replace(a, "emulator e", "emulator f", 1)) {
		t.Fatal("runs of two emulators are alike")
	}
	if sameTraceInputs(a, strings.Replace(a, "version 2", "version 3", 1)) {
		t.Fatal("traces of two versions are alike")
	}
	if sameTraceInputs("session orbonne\ndisc d.cue 1\n", "session orbonne\ndisc d.cue 1\n") {
		t.Fatal("runs of an unknown emulator are alike")
	}
}

// The sound driver entries tools/trace.lua records are those the game's code
// calls.
func TestTraceDriverEntriesAreTheGamesCalls(t *testing.T) {
	script, err := os.ReadFile("trace.lua")
	if err != nil {
		t.Fatal(err)
	}
	list := regexp.MustCompile(`(?s)local DRIVER_ENTRIES = \{(.*?)\n\}`).FindSubmatch(script)
	if list == nil {
		t.Fatal("no DRIVER_ENTRIES in trace.lua")
	}
	var recorded []string
	for _, m := range regexp.MustCompile(`'(\w+)'`).FindAllSubmatch(list[1], -1) {
		recorded = append(recorded, string(m[1]))
	}
	call := regexp.MustCompile(`\b(suzuki_\w+)\(`)
	called := map[string]bool{}
	root := filepath.Join("..", "src")
	err = filepath.WalkDir(root, func(path string, entry os.DirEntry, err error) error {
		if err != nil {
			return err
		}
		if entry.IsDir() {
			if path == filepath.Join(root, "lib") || path == filepath.Join(root, "port") {
				return filepath.SkipDir
			}
			return nil
		}
		if filepath.Ext(path) != ".c" {
			return nil
		}
		source, err := os.ReadFile(path)
		if err != nil {
			return err
		}
		for _, m := range call.FindAllSubmatch(source, -1) {
			called[string(m[1])] = true
		}
		return nil
	})
	if err != nil {
		t.Fatal(err)
	}
	var want []string
	for name := range called {
		want = append(want, name)
	}
	slices.Sort(want)
	slices.Sort(recorded)
	if !slices.Equal(recorded, want) {
		t.Fatalf("trace.lua records %v; the game calls %v", recorded, want)
	}
}
