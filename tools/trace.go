// trace.go prepares and reports `make trace`, the run of tools/trace.lua in
// PCSX-Redux: one of tools/smoke.lua's sessions on the original disc or on an
// edition's, recorded for the native port's comparison with the emulator.
// tools/trace.lua describes the two files a run writes; the report checks
// them, compresses them and writes trace.txt, which says what the trace is
// of and how to tell it from another run's.
package main

import (
	"bufio"
	"bytes"
	"compress/gzip"
	"crypto/sha256"
	"encoding/binary"
	"errors"
	"flag"
	"fmt"
	"io"
	"os"
	"path/filepath"
	"regexp"
	"slices"
	"strconv"
	"strings"
)

// traceSessions are the smoke's sessions a trace records: orbonne, a new game
// to the first battle's main loop (about a minute), new-game, through the
// battle to the save (about 18 minutes), and world-map, Continue from that
// save through Gariland to the world map's formation screen (about 17
// minutes).
var traceSessions = []string{"orbonne", "new-game", "world-map"}

// traceCards are the sessions that start from the card another session's
// trace saved, as make smoke's world-map session starts from new-game's.
var traceCards = map[string]string{"world-map": "new-game"}

const (
	traceVersion     = 2
	traceRecordMagic = 0x4d415246 // 'FRAM'
	traceRAMBase     = 0x80000000
	traceRAMBytes    = 0x200000
	traceScratchBase = 0x1f800000
	traceScratchSize = 0x400
	traceEventsName  = "events.txt"
	traceRAMName     = "ram.bin"
	traceSummaryName = "trace.txt"
)

func (p project) traceCommand(args []string) error {
	const usage = "usage: tools trace prepare|report [--edition=E] [--session=S] [--emulator=SHA256]"
	if len(args) == 0 {
		return errors.New(usage)
	}
	flags := flag.NewFlagSet("trace "+args[0], flag.ContinueOnError)
	edition := flags.String("edition", "", "edition of target/editions.yaml whose disc the session boots (default: the original disc)")
	session := flags.String("session", traceSessions[0], "the session: "+strings.Join(traceSessions, ", "))
	emulator := flags.String("emulator", "", "the sha256 of the emulator's executable, which trace.txt records")
	if err := flags.Parse(args[1:]); err != nil {
		return err
	}
	if flags.NArg() != 0 {
		return errors.New(usage)
	}
	if !slices.Contains(traceSessions, *session) {
		return fmt.Errorf("no session %q; make trace records %s", *session, strings.Join(traceSessions, ", "))
	}
	config, err := p.loadProjectConfig()
	if err != nil {
		return err
	}
	if p, err = p.withEdition(config, *edition); err != nil {
		return err
	}
	switch args[0] {
	case "prepare":
		return p.tracePrepare(config, *session)
	case "report":
		return p.traceReport(*session, *emulator)
	}
	return errors.New(usage)
}

// traceRoot is build/trace, or build/<edition>/trace.
func (p project) traceRoot() string { return p.outputDir("trace") }

// tracePrepare writes the disc's names.tsv into the trace root, gives the
// session a fresh directory with the emulator's settings, keeps the last
// trace.txt of the session as <session>.previous.txt for the report to
// compare with, and lists the run in the root's runs.txt.
func (p project) tracePrepare(config *projectConfig, session string) error {
	disc := smokeDiscs[0]
	if p.edition != "" {
		disc = p.editionDisc()
		if _, err := os.Stat(filepath.Join(p.root, disc.cue)); err != nil {
			return fmt.Errorf("no %s disc: run %s first", disc.name, disc.hint)
		}
	} else if info, err := os.Stat(filepath.Join(p.root, targetInput)); err != nil || info.Size() != targetInputBytes {
		return fmt.Errorf("make trace needs %s at the repo root", targetInput)
	}
	root := p.traceRoot()
	cue, count, err := p.prepareRunDisc(config, disc, root)
	if err != nil {
		return err
	}
	dir := filepath.Join(root, session)
	previous := filepath.Join(root, session+".previous.txt")
	if summary, err := os.ReadFile(filepath.Join(dir, traceSummaryName)); err == nil {
		if err := os.WriteFile(previous, summary, 0o644); err != nil {
			return err
		}
	}
	if err := freshRunDir(dir); err != nil {
		return err
	}
	rel, err := filepath.Rel(p.root, dir)
	if err != nil {
		return err
	}
	card := "-"
	if from, ok := traceCards[session]; ok {
		card = filepath.Join(filepath.Dir(rel), from, "memcard1.mcd")
		if data, err := os.ReadFile(filepath.Join(p.root, card)); err != nil || !bytes.Contains(data, []byte(portRouteSave)) {
			return fmt.Errorf("session %s starts from the save %s holds: make trace SESSION=%s records it", session, card, from)
		}
	}
	fmt.Fprintf(p.stdout(), "trace: %s disc %s, %d names from build/%s, session %s\n", disc.name, cue, count, disc.link, session)
	run := fmt.Sprintf("smoke+trace %s %s %s %s\n", rel, cue, card, session)
	return os.WriteFile(filepath.Join(root, "runs.txt"), []byte(run), 0o644)
}

// traceStats is what a trace's check counts.
type traceStats struct {
	session                     string
	lines, waits, frames, ticks int
	budgets, rolls, sectors     int
	stream                      int
	ramRecords, ramWords        int
}

// traceReport checks the session's run and its trace, compresses the trace
// and writes trace.txt.
func (p project) traceReport(session, emulator string) error {
	runs, err := readEmulatorRuns(filepath.Join(p.traceRoot(), "runs.txt"))
	if err != nil || len(runs) != 1 || runs[0].argument != session {
		return fmt.Errorf("no run of session %s in %s: run make trace", session, p.relative(p.traceRoot()))
	}
	run := runs[0]
	result, shots, err := p.runResult(run.dir)
	if err != nil {
		return err
	}
	fmt.Fprintf(p.stdout(), "%s %s (%d screenshots)\n", run.dir, result, shots)
	if result != "pass" {
		return fmt.Errorf("trace: the session did not pass (log.txt in %s)", run.dir)
	}
	dir := filepath.Join(p.root, run.dir)
	events := filepath.Join(dir, traceEventsName)
	ram := filepath.Join(dir, traceRAMName)
	stats, err := checkTraceEvents(events)
	if err != nil {
		return err
	}
	if stats.session != session {
		return fmt.Errorf("%s: a trace of session %s, not %s", p.relative(events), stats.session, session)
	}
	if err := checkTraceRAM(ram, &stats); err != nil {
		return err
	}
	if stats.ramRecords != stats.waits {
		return fmt.Errorf("%s: %d records for %d waits", p.relative(ram), stats.ramRecords, stats.waits)
	}
	disc, err := cueImageSHA256(filepath.Join(p.root, run.cue))
	if err != nil {
		return err
	}
	var summary strings.Builder
	fmt.Fprintf(&summary, "session %s\nversion %d\n", session, traceVersion)
	fmt.Fprintf(&summary, "disc %s %s\n", run.cue, disc)
	if emulator != "" {
		fmt.Fprintf(&summary, "emulator %s\n", emulator)
	}
	fmt.Fprintf(&summary, "frames %d\nwaits %d\nticks %d\nbudgets %d\nrolls %d\nsectors %d\nstream %d\nram words %d\n",
		stats.frames, stats.waits, stats.ticks, stats.budgets, stats.rolls, stats.sectors, stats.stream, stats.ramWords)
	for _, path := range []string{events, ram} {
		sum, size, err := gzipFile(path)
		if err != nil {
			return err
		}
		fmt.Fprintf(&summary, "%s %s %d\n", filepath.Base(path), sum, size)
	}
	if err := os.WriteFile(filepath.Join(dir, traceSummaryName), []byte(summary.String()), 0o644); err != nil {
		return err
	}
	fmt.Fprint(p.stdout(), indentLines(summary.String(), "    "))
	previous, err := os.ReadFile(filepath.Join(p.traceRoot(), session+".previous.txt"))
	switch {
	case err != nil:
	case string(previous) == summary.String():
		fmt.Fprintln(p.stdout(), "    the same as the previous trace of the session, byte for byte")
	case sameTraceInputs(string(previous), summary.String()):
		return fmt.Errorf("trace: the session's trace differs from the previous one, of the same disc and emulator (%s)",
			p.relative(filepath.Join(p.traceRoot(), session+".previous.txt")))
	default:
		fmt.Fprintln(p.stdout(), "    the previous trace was of another version, disc or emulator")
	}
	return nil
}

func indentLines(text, prefix string) string {
	lines := strings.Split(strings.TrimRight(text, "\n"), "\n")
	return prefix + strings.Join(lines, "\n"+prefix) + "\n"
}

// sameTraceInputs reports whether two trace.txt are of one version, disc and
// emulator.
func sameTraceInputs(a, b string) bool {
	inputs := func(summary string) string {
		var keep []string
		for _, line := range strings.Split(summary, "\n") {
			if strings.HasPrefix(line, "disc ") || strings.HasPrefix(line, "emulator ") || strings.HasPrefix(line, "session ") ||
				strings.HasPrefix(line, "version ") {
				keep = append(keep, line)
			}
		}
		return strings.Join(keep, "\n")
	}
	return strings.Contains(a, "\nemulator ") && inputs(a) == inputs(b)
}

// traceLine is the shape of each kind of events.txt's lines.
var traceLine = map[byte]*regexp.Regexp{
	'W': regexp.MustCompile(`^W (\d+) (\d+) [0-9a-f]{8} \d+ -?\d+$`),
	'w': regexp.MustCompile(`^w -?\d+ -?\d+$`),
	'O': regexp.MustCompile(`^O -?\d+ [0-9a-f]{8}$`),
	'N': regexp.MustCompile(`^N -?\d+ [0-9a-f]{8}$`),
	'B': regexp.MustCompile(`^B [0-9a-f]{8} -?\d+$`),
	'S': regexp.MustCompile(`^S [0-9a-f]{8} -?\d+$`),
	'Q': regexp.MustCompile(`^Q -?\d+$`),
	'R': regexp.MustCompile(`^R [0-9a-f]{8}$`),
	'Z': regexp.MustCompile(`^Z [0-9a-f]{8} [0-9a-f]{8}$`),
	'P': regexp.MustCompile(`^P [0-9a-f]{8}$`),
	'A': regexp.MustCompile(`^A suzuki_\w+ [0-9a-f]{8}$`),
	'C': regexp.MustCompile(`^C (Cd\w+|StUnSetRing) [0-9a-f]+ [0-9a-f]{8} [0-9a-f]{8}( [0-9a-f]{6})?$`),
	'c': regexp.MustCompile(`^c \d+ -?\d+$`),
	'T': regexp.MustCompile(`^T [0-9a-f]{8} -?\d+$`),
	'r': regexp.MustCompile(`^r -?\d+$`),
	'y': regexp.MustCompile(`^y Cd(Sync|Ready|ReadSync) -?\d+ [0-9a-f]{8}$`),
	'G': regexp.MustCompile(`^G -?\d+$`),
	'K': regexp.MustCompile(`^K -?\d+$`),
	'E': regexp.MustCompile(`^E (\d+) (\d+)$`),
}

var traceHeader = regexp.MustCompile(`^# fft-trace (\d+) (\S+)$`)

// checkTraceEvents reads events.txt: its header, every line's shape, the
// waits numbered in order, each with its return before the next begins, each
// call (A, C) with its return before the next call or wait begins, and the
// last line's counts.
func checkTraceEvents(path string) (traceStats, error) {
	var stats traceStats
	file, err := os.Open(path)
	if err != nil {
		return stats, err
	}
	defer file.Close()
	scanner := bufio.NewScanner(file)
	scanner.Buffer(make([]byte, 0, 4096), 1<<20)
	open, ended, calling := false, false, false
	for scanner.Scan() {
		line := scanner.Text()
		stats.lines++
		fail := func(why string) (traceStats, error) {
			return stats, fmt.Errorf("%s:%d: %s: %q", path, stats.lines, why, line)
		}
		if stats.lines == 1 {
			m := traceHeader.FindStringSubmatch(line)
			if m == nil || m[1] != strconv.Itoa(traceVersion) {
				return fail(fmt.Sprintf("no header of a version %d trace", traceVersion))
			}
			stats.session = m[2]
			continue
		}
		if ended {
			return fail("a line after the end")
		}
		if line == "" {
			return fail("an empty line")
		}
		shape := traceLine[line[0]]
		if shape == nil {
			return fail("no event of this kind")
		}
		m := shape.FindStringSubmatch(line)
		if m == nil {
			return fail("not the shape of its kind")
		}
		switch line[0] {
		case 'W':
			if open {
				return fail("a wait begins before the last returned")
			}
			if calling {
				return fail("a wait begins inside a call")
			}
			if n, _ := strconv.Atoi(m[1]); n != stats.waits+1 {
				return fail(fmt.Sprintf("wait %d after wait %d", n, stats.waits))
			}
			if mode, _ := strconv.Atoi(m[2]); mode == 1 {
				return fail("VSync(1) is no wait")
			}
			stats.waits++
			open = true
		case 'w':
			if !open {
				return fail("a return of no wait")
			}
			open = false
		case 'A', 'C':
			if calling {
				return fail("a call begins before the last returned")
			}
			calling = true
		case 'r':
			if !calling {
				return fail("a return of no call")
			}
			calling = false
		case 'B':
			stats.frames++
		case 'S':
			stats.ticks++
		case 'O':
			stats.budgets++
		case 'R':
			stats.rolls++
		case 'c':
			stats.sectors++
		case 'T':
			stats.stream++
		case 'E':
			frames, _ := strconv.Atoi(m[1])
			waits, _ := strconv.Atoi(m[2])
			if calling {
				return fail("the end inside a call")
			}
			if frames != stats.frames || waits != stats.waits {
				return fail(fmt.Sprintf("the end counts %d frames and %d waits, the lines %d and %d", frames, waits, stats.frames, stats.waits))
			}
			ended = true
		}
	}
	if err := scanner.Err(); err != nil {
		return stats, fmt.Errorf("%s: %w", path, err)
	}
	if stats.lines == 0 {
		return stats, fmt.Errorf("%s: empty", path)
	}
	if !ended {
		return stats, fmt.Errorf("%s: no end line: the run stopped before it closed the trace", path)
	}
	return stats, nil
}

// traceRun is one run of a RAM record: count words from address on.
type traceRun struct {
	address uint32
	words   []uint32
}

// traceRAMReader reads ram.bin's records in order.
type traceRAMReader struct {
	r    *bufio.Reader
	next uint32
}

func newTraceRAMReader(r io.Reader) *traceRAMReader {
	return &traceRAMReader{r: bufio.NewReaderSize(r, 1<<20), next: 1}
}

// read returns the next record's wait and runs, io.EOF after the last.
func (t *traceRAMReader) read() (uint32, []traceRun, error) {
	var header [3]uint32
	if err := binary.Read(t.r, binary.LittleEndian, &header); err != nil {
		if errors.Is(err, io.EOF) {
			return 0, nil, io.EOF
		}
		return 0, nil, fmt.Errorf("record %d: %w", t.next, err)
	}
	if header[0] != traceRecordMagic {
		return 0, nil, fmt.Errorf("record %d: no record mark", t.next)
	}
	if header[1] != t.next {
		return 0, nil, fmt.Errorf("record %d where record %d belongs", header[1], t.next)
	}
	payload := make([]uint32, header[2])
	if err := binary.Read(t.r, binary.LittleEndian, payload); err != nil {
		return 0, nil, fmt.Errorf("record %d: %w", t.next, err)
	}
	var runs []traceRun
	for i := 0; i < len(payload); {
		if len(payload)-i < 2 {
			return 0, nil, fmt.Errorf("record %d: a run without its count", t.next)
		}
		address, count := payload[i], int(payload[i+1])
		i += 2
		if count == 0 || count > len(payload)-i {
			return 0, nil, fmt.Errorf("record %d: a run of %d words at 0x%08x past the record's end", t.next, count, address)
		}
		if !traceInMemory(address, count) {
			return 0, nil, fmt.Errorf("record %d: %d words at 0x%08x outside the RAM and the scratchpad", t.next, count, address)
		}
		runs = append(runs, traceRun{address: address, words: payload[i : i+count]})
		i += count
	}
	t.next++
	return header[1], runs, nil
}

// traceInMemory reports whether count words at address lie in the RAM or in
// the scratchpad, word-aligned.
func traceInMemory(address uint32, count int) bool {
	end := uint64(address) + 4*uint64(count)
	switch {
	case address%4 != 0:
		return false
	case address >= traceRAMBase && end <= traceRAMBase+traceRAMBytes:
		return true
	case address >= traceScratchBase && end <= traceScratchBase+traceScratchSize:
		return true
	}
	return false
}

// traceMemory is the RAM and the scratchpad a trace's records rebuild.
type traceMemory struct {
	ram     [traceRAMBytes / 4]uint32
	scratch [traceScratchSize / 4]uint32
}

// word reads the word at a RAM or scratchpad address, 0 elsewhere.
func (m *traceMemory) word(addr uint32) uint32 {
	if addr >= traceRAMBase && addr < traceRAMBase+traceRAMBytes {
		return m.ram[(addr-traceRAMBase)/4]
	}
	if addr >= traceScratchBase && addr < traceScratchBase+traceScratchSize {
		return m.scratch[(addr-traceScratchBase)/4]
	}
	return 0
}

// apply writes a record's runs.
func (m *traceMemory) apply(runs []traceRun) {
	for _, run := range runs {
		if run.address >= traceRAMBase {
			copy(m.ram[(run.address-traceRAMBase)/4:], run.words)
		} else {
			copy(m.scratch[(run.address-traceScratchBase)/4:], run.words)
		}
	}
}

// checkTraceRAM reads every record of ram.bin.
func checkTraceRAM(path string, stats *traceStats) error {
	file, err := os.Open(path)
	if err != nil {
		return err
	}
	defer file.Close()
	reader := newTraceRAMReader(file)
	for {
		_, runs, err := reader.read()
		if errors.Is(err, io.EOF) {
			return nil
		}
		if err != nil {
			return fmt.Errorf("%s: %w", path, err)
		}
		stats.ramRecords++
		for _, run := range runs {
			stats.ramWords += len(run.words)
		}
	}
}

// gzipFile writes path.gz, removes path and returns path's sha256 and size.
func gzipFile(path string) (string, int64, error) {
	in, err := os.Open(path)
	if err != nil {
		return "", 0, err
	}
	defer in.Close()
	out, err := os.Create(path + ".gz")
	if err != nil {
		return "", 0, err
	}
	hash := sha256.New()
	writer, _ := gzip.NewWriterLevel(out, gzip.DefaultCompression)
	size, err := io.Copy(io.MultiWriter(writer, hash), in)
	if err == nil {
		err = writer.Close()
	}
	if closeErr := out.Close(); err == nil {
		err = closeErr
	}
	if err != nil {
		return "", 0, err
	}
	if err := os.Remove(path); err != nil {
		return "", 0, err
	}
	return fmt.Sprintf("%x", hash.Sum(nil)), size, nil
}

var cueFile = regexp.MustCompile(`(?m)^FILE "([^"]+)"`)

// cueImageSHA256 is the sha256 of the image a cue sheet's FILE line names.
func cueImageSHA256(cue string) (string, error) {
	sheet, err := os.ReadFile(cue)
	if err != nil {
		return "", err
	}
	m := cueFile.FindSubmatch(sheet)
	if m == nil {
		return "", fmt.Errorf("%s: no FILE line", cue)
	}
	image, err := os.Open(filepath.Join(filepath.Dir(cue), string(m[1])))
	if err != nil {
		return "", err
	}
	defer image.Close()
	hash := sha256.New()
	if _, err := io.Copy(hash, image); err != nil {
		return "", err
	}
	return fmt.Sprintf("%x", hash.Sum(nil)), nil
}
