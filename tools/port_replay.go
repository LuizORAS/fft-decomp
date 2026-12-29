// port_replay.go is make port-replay: the port's program over scus-94221.bin
// follows a trace of make trace EDITION=dc (the Developer's Cut's disc, which
// the port's game is) on PSY-Z's replay clock (src/port/replay.c), then its
// RAM at each wait is compared with the emulator's, through the two discs'
// links. With ORIGINAL=1 the program runs as the original game (--original)
// and follows a trace of the original disc's, whose link is target/'s.
package main

import (
	"compress/gzip"
	"context"
	"crypto/sha256"
	"debug/elf"
	"encoding/binary"
	"encoding/hex"
	"errors"
	"flag"
	"fmt"
	"io"
	"os"
	"os/exec"
	"path"
	"path/filepath"
	"slices"
	"sort"
	"strings"
	"time"
)

// portReplayShown is how many of a wait's words the comparison lists, and
// portReplayWaits how many waits whose words change it lists.
const (
	portReplayShown = 40
	portReplayWaits = 200
)

// portBase is the PS1 edition the port edition builds natively: the one with
// its options but PORT.
func (config *projectConfig) portBase(port *buildEdition) *buildEdition {
	for index := range config.Editions.Editions {
		edition := &config.Editions.Editions[index]
		if !slices.Contains(edition.Options, portOption) &&
			len(edition.Options) == len(port.Options)-1 &&
			!slices.ContainsFunc(edition.Options, func(option string) bool { return !slices.Contains(port.Options, option) }) {
			return edition
		}
	}
	return nil
}

// portReplaySession is what the program does in a session beside the trace,
// as the emulator's script did it there: the ability the first effect
// request plays (--battle-effect, none when empty) and the card in the first
// port: none, a new one (replayCardNew), as slot 1's is in the emulator's
// run that starts without one, or the one the trace's run started with
// (replayCardTrace), which its directory keeps.
type portReplaySession struct {
	effect string
	card   int
}

const (
	replayCardNone = iota
	replayCardNew
	replayCardTrace
)

// The sessions of tools/trace.lua: the new game's battle plays Cure 4's
// effect at its first effect request (tools/smoke.lua's INJECTED_ABILITY)
// and saves to the card; the world map session continues from that save,
// which it only reads.
var portReplaySessions = map[string]portReplaySession{
	"orbonne":   {},
	"new-game":  {effect: "0x004", card: replayCardNew},
	"world-map": {card: replayCardTrace},
}

// portReplayCommand is make port-replay: after make trace EDITION=dc
// SESSION=S (without the edition for the original game) and make build
// EDITION=port, the replay of a port target's program, linux32's unless
// named, in build/port/TARGET/replay/S (replay/original/S): the events and names it follows, the
// program's output (replay.out), its RAM (ram.bin), the comparison
// (compare.txt) and the session's card (memcard1.mcd).
func (p project) portReplayCommand(args []string) error {
	flags := flag.NewFlagSet("port-replay", flag.ContinueOnError)
	name := flags.String("edition", "port", "the edition that builds PORT whose program follows the trace")
	session := flags.String("session", "orbonne", "the trace's session: "+strings.Join(traceSessions, ", "))
	target := flags.String("port-target", portDefaultTarget, "the port target whose program runs")
	original := flags.Bool("original", false, "run the program as the original game, over the original disc's trace")
	if err := flags.Parse(args); err != nil {
		return err
	}
	if flags.NArg() != 0 || !slices.Contains(traceSessions, *session) {
		return errors.New("usage: tools port-replay [--edition=E] [--session=" + strings.Join(traceSessions, "|") + "] [--port-target=T] [--original]")
	}
	config, err := p.loadProjectConfig()
	if err != nil {
		return err
	}
	port := config.portEdition(*name)
	if port == nil {
		return fmt.Errorf("edition %s does not build PORT", *name)
	}
	base := config.portBase(port)
	if base == nil {
		return fmt.Errorf("no PS1 edition builds edition %s's options without PORT", port.Name)
	}
	if !portRunsHere(*target) {
		return fmt.Errorf("the replay runs the %s program, which this system does not run: make port-replay runs it in the port's image", *target)
	}
	dir := filepath.Join(p.root, "build", port.Name, *target)
	program := filepath.Join(dir, portProgramName)
	if _, err := os.Stat(program); err != nil {
		return fmt.Errorf("no program %s: make build EDITION=%s PORT_TARGET=%s builds it", p.relative(program), port.Name, *target)
	}
	bin := filepath.Join(p.root, targetInput)
	if _, err := os.Stat(bin); err != nil {
		return fmt.Errorf("the replay runs over %s at the repository's root: %v", targetInput, err)
	}
	traces, record := filepath.Join(p.root, "build", base.Name, "trace"), "make trace EDITION="+base.Name
	replay, options := filepath.Join(dir, "replay", *session), []string{portSettingsReset, portSettingsAllOn}
	if *original {
		traces, record = filepath.Join(p.root, "build", "trace"), "make trace"
		replay, options = filepath.Join(dir, "replay", "original", *session), append(options, "--original")
	}
	trace := filepath.Join(traces, *session)
	for _, file := range []string{filepath.Join(trace, traceEventsName+".gz"), filepath.Join(trace, traceRAMName+".gz"), filepath.Join(traces, "names.tsv")} {
		if _, err := os.Stat(file); err != nil {
			return fmt.Errorf("no %s: %s SESSION=%s records it", p.relative(file), record, *session)
		}
	}
	if err := os.RemoveAll(replay); err != nil {
		return err
	}
	if err := os.MkdirAll(replay, 0o755); err != nil {
		return err
	}
	if err := gunzipFile(filepath.Join(trace, traceEventsName+".gz"), filepath.Join(replay, traceEventsName)); err != nil {
		return err
	}
	names, err := os.ReadFile(filepath.Join(traces, "names.tsv"))
	if err != nil {
		return err
	}
	if err := os.WriteFile(filepath.Join(replay, "names.tsv"), names, 0o644); err != nil {
		return err
	}

	run := portReplaySessions[*session]
	if run.card == replayCardTrace {
		data, err := os.ReadFile(filepath.Join(trace, "memcard1.mcd"))
		if err != nil {
			return fmt.Errorf("the session starts from the card its trace's run started with: %w", err)
		}
		if err := os.WriteFile(filepath.Join(replay, "memcard1.mcd"), data, 0o644); err != nil {
			return err
		}
	}

	ctx, cancel := context.WithTimeout(context.Background(), 40*time.Minute)
	started := time.Now()
	options = append(options, "--replay", replay, "--shot", filepath.Join(replay, "end.png"))
	if run.effect != "" {
		options = append(options, "--battle-effect", run.effect)
	}
	if run.card != replayCardNone {
		options = append(options, "--card1", filepath.Join(replay, "memcard1.mcd"))
	}
	output, runErr := exec.CommandContext(ctx, program, append(options, bin)...).CombinedOutput()
	cancel()
	if err := os.WriteFile(filepath.Join(replay, "replay.out"), output, 0o644); err != nil {
		return err
	}
	status := 0
	var exit *exec.ExitError
	if errors.As(runErr, &exit) {
		status = exit.ExitCode()
	} else if runErr != nil {
		return fmt.Errorf("%s: %w", p.relative(program), runErr)
	}
	last := ""
	for _, line := range strings.Split(string(output), "\n") {
		if strings.HasPrefix(line, "port: ") {
			last = line
		}
	}
	fmt.Printf("port-replay %s: status %d in %s; %s\n", *session, status, time.Since(started).Round(time.Second), last)

	// The original disc is target/'s own link, which needs no edition.
	p.out = io.Discard
	if !*original {
		if p, err = p.withEdition(config, base.Name); err != nil {
			return err
		}
		if p, _, err = p.editionLayouts(config, newSymbolResolver(config)); err != nil {
			return err
		}
	}
	used, err := portUsedGlobals(filepath.Join(dir, "link", "globals.ld"))
	if err != nil {
		return err
	}
	natives, err := portFunctionNames(program)
	if err != nil {
		return err
	}
	reads, err := readReplayReads(filepath.Join(replay, "reads.txt"))
	if err != nil {
		return err
	}
	summary, err := p.compareReplay(config, filepath.Join(trace, traceRAMName+".gz"), filepath.Join(replay, traceRAMName), filepath.Join(replay, "compare.txt"), used, natives, reads)
	if err != nil {
		return err
	}
	fmt.Print(summary)
	fmt.Printf("in %s\n", p.relative(replay))
	if status != 0 {
		return fmt.Errorf("the replay ends with status %d: %s", status, last)
	}
	return nil
}

// replayRead is a CdRead of the port's that spans waits: its buffer
// [addr, addr+bytes) at the port's addresses, partly read in the records
// first to last.
type replayRead struct {
	addr, bytes, first, last uint32
}

// readReplayReads reads the replay's reads.txt.
func readReplayReads(path string) ([]replayRead, error) {
	text, err := os.ReadFile(path)
	if err != nil {
		return nil, err
	}
	var reads []replayRead
	for number, line := range strings.Split(strings.TrimSpace(string(text)), "\n") {
		if line == "" {
			continue
		}
		var r replayRead
		if n, err := fmt.Sscanf(line, "%x %d %d %d", &r.addr, &r.bytes, &r.first, &r.last); n != 4 || err != nil || r.first > r.last {
			return nil, fmt.Errorf("%s:%d: no read: %q", path, number+1, line)
		}
		reads = append(reads, r)
	}
	return reads, nil
}

// portFunctionNames reads the program's functions, by address: a word that
// holds one is the port's function where the trace's holds the disc's.
func portFunctionNames(program string) (map[uint32][]string, error) {
	file, err := elf.Open(program)
	if err != nil {
		return nil, err
	}
	defer file.Close()
	symbols, err := file.Symbols()
	if err != nil {
		return nil, fmt.Errorf("%s: %w", program, err)
	}
	names := map[uint32][]string{}
	for _, symbol := range symbols {
		if elf.ST_TYPE(symbol.Info) == elf.STT_FUNC && symbol.Value != 0 {
			names[uint32(symbol.Value)] = append(names[uint32(symbol.Value)], symbol.Name)
		}
	}
	return names, nil
}

// portUsedGlobals reads the names of the port link's globals.ld: each global
// the code the port compiles uses.
func portUsedGlobals(path string) (map[string]bool, error) {
	data, err := os.ReadFile(path)
	if err != nil {
		return nil, err
	}
	used := map[string]bool{}
	for _, line := range strings.Split(string(data), "\n") {
		if strings.HasPrefix(line, "\"") {
			if end := strings.Index(line[1:], "\""); end > 0 {
				used[line[1:1+end]] = true
			}
		}
	}
	return used, nil
}

// gunzipFile writes the bytes of the gzip file from to to.
func gunzipFile(from, to string) error {
	in, err := os.Open(from)
	if err != nil {
		return err
	}
	defer in.Close()
	reader, err := gzip.NewReader(in)
	if err != nil {
		return fmt.Errorf("%s: %w", from, err)
	}
	out, err := os.Create(to)
	if err != nil {
		return err
	}
	if _, err := io.Copy(out, reader); err != nil {
		out.Close()
		return fmt.Errorf("%s: %w", from, err)
	}
	return out.Close()
}

// A range the comparison leaves out, [start, end) at the port's (the
// original disc's) addresses.
type replaySpan struct {
	start, end uint32
	why        string
}

// replayModule is what the comparison takes from a module while it is in
// RAM: where its image lies on the trace's disc, the spans it leaves out,
// and how to name a place.
type replayModule struct {
	spec    *moduleSpec
	moved   addressMap
	back    []replayPiece // the trace disc's pieces, to take an address back
	skipped []replaySpan
	names   []replayName
	entries map[uint32]string // each function row's name at its address
	// While the module is in RAM: spans left out, inside its image or not,
	// the buffers DecDCTvlc fills (replayDecoders) and its threads' stacks
	// on the trace's disc.
	left        []replaySpan
	vlc         []uint32
	traceStacks []replaySpan
	// The bytes of each word that hold a copy of what a local the game
	// leaves unset held (replayUnset, replayScratchCopies), and the copies of
	// the effects' init records, whose unset bytes follow what they hold
	// (replayInits).
	unset   map[uint32]uint32
	inits   []replayInit
	packets []replaySpan
}

// replayDecoders are what the opening movie's decoders write otherwise in
// the port: PSY-Z's MDEC rounds its picture otherwise than the emulator's
// (by 1 or 2 in a color), and PSY-Z's DecDCTvlc writes a frame's codes up to
// the size its MDEC command gives, where the PS1's goes on with the rest of
// its 65 end-of-block codes, up to 33 words past it.
var replayDecoders = map[string]struct {
	pictures []struct {
		name  string
		bytes uint32
	}
	vlc []string
}{
	"opening": {
		pictures: []struct {
			name  string
			bytes uint32
		}{{"g_open_movie_mdec_output_buffer_0", 0x2d00}, {"g_open_movie_mdec_output_buffer_1", 0x2d00}},
		vlc: []string{"g_open_work_buffer_0", "g_open_work_buffer_1"},
	},
}

// replayKept are the words a routine in assembly keeps that its port's C
// twin leaves to the platform: the stack pointer main saves for a reset
// (src/port/reset.c keeps its own) and the return address
// thread_call_on_main_stack keeps across its call (a plain call in the port).
var replayKept = map[string][]string{
	mainModuleID: {"g_main_system_game_loop_stack_pointer"},
	"battle":     {"g_thread_call_saved_ra"},
	"world":      {"g_thread_call_saved_ra"},
}

// replayUnset are bytes that hold what a local the game leaves unset held:
// stack garbage, other on each side (QUIRKS.md).
// battle_map_dispatch_gns_resource passes battle_map_set_light_matrices a
// matrix whose translation it never sets, so the light matrix's translation,
// the copies of it and the lightning state's third matrix's hold it; the
// background gradient's fades set only the red, green and blue of the colors
// they pass MAP_LIGHT_COMMAND_SET_BACKGROUND_GRADIENT, so the gradient's cd
// bytes and the copies of them hold it; the effect camera's zoom and
// position vectors take the padding of a local whose three coordinates alone
// are set, and the linear projectile's delta that of its own.
var replayUnset = map[string][]struct {
	name          string
	offset, bytes uint32
}{
	"battle": {
		{"g_battle_map_light_matrix", 0x14, 12},
		{"g_battle_map_saved_light_matrix", 0x14, 12},
		{"g_battle_map_light_transition_start_light_matrix", 0x14, 12},
		{"g_battle_map_light_transition_target_light_matrix", 0x14, 12},
		{"g_battle_script_light_base_direction_matrix", 0x14, 12},
		{"g_battle_map_lightning_state", 0x58, 12},
		{"g_battle_map_background_gradient_colors", 3, 1},
		{"g_battle_map_background_gradient_colors", 7, 1},
		{"g_battle_map_saved_background_gradient_first", 3, 1},
		{"g_battle_map_saved_background_gradient_second", 3, 1},
		{"g_battle_map_lightning_state", 0x87, 1},
		{"g_battle_map_lightning_state", 0x8b, 1},
		{"g_battle_map_background_gradient_transition", 0x3b, 1},
		{"g_battle_map_background_gradient_transition", 0x3f, 1},
		{"g_battle_effect_camera_zoom_target", 0xc, 4},
		{"g_battle_effect_camera_zoom_start", 0xc, 4},
		{"g_battle_effect_camera_position_target", 0xc, 4},
		{"g_battle_effect_camera_position_start", 0xc, 4},
		{"g_battle_effect_projectile_delta", 0xc, 4},
	},
}

// replayPackets are LIBGS's packet areas, a buffer of areas of bytes each,
// one a frame (GsSetWorkBase), where GsSortPoly copies whole a POLY_FT4
// whose pad1 and pad2 a local leaves unset
// (wldcore_gfx_draw_projected_map_tiles): those bytes hold what the local
// held.
var replayPackets = map[string][]struct {
	name         string
	areas, bytes uint32
}{
	"wldcore": {{"g_wldcore_gfx_world_primitive_buffers", 2, 0xe000}},
}

// replayScratchStacks are the scratchpad's words where a module's routine in
// assembly runs calls on a stack of the scratchpad's that the C twin leaves
// on the stack it is on: WLDCORE's drawing (wldcore_system_switch_to_stack)
// keeps the stack pointer it left in the last word and its frames below it,
// as deep as 0x298 in the world map session (a deeper frame shows in the
// report).
var replayScratchStacks = map[string][]replaySpan{
	"wldcore": {{traceScratchBase + 0x298, traceScratchBase + 0x400, "a frame on the scratchpad's stack"}},
}

// replayScratchUnset are the scratchpad's bytes, by offset, that hold a copy
// of what a local the game leaves unset held while the module is in RAM:
// battle_effect_list_valid_unit_targeting_data copies whole into its
// obstacle list (0x1a, eight bytes each) the positions whose padding
// battle_unit_get_tile_center_and_height_by_battle_id leaves unset.
var replayScratchUnset = map[string][]replaySpan{
	"battle": func() []replaySpan {
		var pads []replaySpan
		for slot := uint32(0); slot < 21; slot++ {
			pads = append(pads, replaySpan{0x20 + 8*slot, 0x22 + 8*slot, "a unit's position's padding"})
		}
		return pads
	}(),
}

// replayScratchCopies are where the game copies the whole scratchpad, with
// what the routines in assembly keep there (replayScratchSaves) and the
// copies of unset locals (replayScratchUnset): the AI's pathfinding keeps it
// while it waits for the next frame's budget.
var replayScratchCopies = map[string][]string{
	"battle": {"g_battle_ai_unit_snapshot_storage"},
}

// replayInit is a copy of the effects' init record
// (battle_effect_secondary_init_t), which battle_effect_request_action_effect
// builds on the stack and fills only as far as what it holds: a target's
// record past the bytes its type uses, the records past target_count, the
// caster's result, the spectators past spectator_count and the tile's type
// and padding are unset (QUIRKS.md). whole is the copy of the record;
// otherwise a secondary effect's record, which copies its caster to 0x10, a
// target to 0x1a and the used weapon to 0x24.
type replayInit struct {
	name   string
	whole  bool
	count  uint32
	stride uint32
	at     uint32 // in a module's view, the copy's port address
}

// replayInits are the copies of the effects' init records:
// battle_effect_request_ability_effect copies it whole for the ability's
// effect, and battle_effect_init_secondary a caster and a target into each
// of the secondary effects' records.
var replayInits = map[string][]replayInit{
	"battle": {
		{name: "g_battle_effect_coord_data", whole: true, count: 1, stride: 200},
		{name: "g_battle_effect_secondary_data", count: 17, stride: 0x54},
	},
}

// replayScratchSaves are where BATTLE's and WORLD's routines in assembly that
// keep their registers and locals in the scratchpad instead of a stack frame
// put them: s0-s7 from its start, then two locals, v0, v1 and s8 from 0x50,
// and the glyph blitters' other locals at 0x30-0x3c and 0x48-0x4c. Their C
// twins keep them in a frame.
var replayScratchSaves = []replaySpan{
	{traceScratchBase, traceScratchBase + 0x28, "what a routine in assembly keeps in the scratchpad"},
	{traceScratchBase + 0x30, traceScratchBase + 0x40, "what a routine in assembly keeps in the scratchpad"},
	{traceScratchBase + 0x48, traceScratchBase + 0x5c, "what a routine in assembly keeps in the scratchpad"},
}

// threadSlots is the slots of a thread table: sixteen, and WORLD's tutorial
// text in a seventeenth the scheduler scans (thread.h).
const threadSlots = 17

// The port's stacks of the game's code (src/port/memory.h).
const (
	portStacksStart = 0x80800000
	portStacksEnd   = 0x81000000
)

// replayEndBlocks is how far past its MDEC command's size the PS1's
// DecDCTvlc writes end-of-block codes: 65 halfwords.
const replayEndBlocks = 0x84

type replayPiece struct{ start, delta uint32 }

type replayName struct {
	addr uint32
	name string
}

func (m *replayModule) traceEnd() uint32 { return m.moved.at(uint32(m.spec.end())) }

// toOriginal takes an address of the module's image on the trace's disc to
// the original's.
func (m *replayModule) toOriginal(addr uint32) uint32 {
	index := sort.Search(len(m.back), func(i int) bool { return m.back[i].start > addr }) - 1
	if index < 0 {
		return addr
	}
	return addr - m.back[index].delta
}

func (m *replayModule) nameOf(addr uint32) string {
	index := sort.Search(len(m.names), func(i int) bool { return m.names[i].addr > addr }) - 1
	if index < 0 {
		return fmt.Sprintf("%s+0x%x", m.spec.ID, addr-m.spec.Load)
	}
	if addr == m.names[index].addr {
		return m.spec.ID + "." + m.names[index].name
	}
	return fmt.Sprintf("%s.%s+0x%x", m.spec.ID, m.names[index].name, addr-m.names[index].addr)
}

func (m *replayModule) skips(addr uint32) string {
	index := sort.Search(len(m.skipped), func(i int) bool { return m.skipped[i].start > addr }) - 1
	if index >= 0 && addr < m.skipped[index].end {
		return m.skipped[index].why
	}
	return ""
}

// initUnset reports the bytes of the word at addr, a port address, that a
// copy of an effect init record leaves unset, as the port's copy's
// target_count, spectator_count and target types give them.
func (m *replayModule) initUnset(ram *traceMemory, addr uint32) uint32 {
	at := func(a uint32) uint32 { return ram.word(a&^3) >> (8 * (a & 3)) & 0xff }
	half := func(a uint32) uint32 { return at(a) | at(a+1)<<8 }
	mask := uint32(0)
	unset := func(start, end uint32) {
		for a := max(start, addr); a < min(end, addr+4); a++ {
			mask |= 0xff << (8 * (a & 3))
		}
	}
	// target leaves unset what a target record (battle_effect_target_t) of
	// the type it holds does not use: a unit's past its id and result, a
	// tile's padding.
	target := func(record uint32) {
		switch half(record) {
		case 0:
			unset(record+4, record+10)
		case 1:
			unset(record+8, record+10)
		}
	}
	for _, init := range m.inits {
		if addr+4 <= init.at || addr >= init.at+init.count*init.stride {
			continue
		}
		record := init.at + (addr-init.at)/init.stride*init.stride
		if !init.whole {
			// battle_effect_set_secondary's init record leaves the target's
			// result and the used weapon unset as well.
			unset(record+0x13, record+0x1a) // the caster's result on
			switch half(record + 0x1a) {
			case 0:
				unset(record+0x1d, record+0x24)
			case 1:
				unset(record+0x22, record+0x24)
			}
			unset(record+0x24, record+0x26)
			continue
		}
		count, spectators := half(record), at(record+2)
		for i := uint32(0); i < 16; i++ {
			if i < count {
				target(record + 4 + 10*i)
			} else {
				unset(record+4+10*i, record+14+10*i)
			}
		}
		unset(record+0xa4+3, record+0xae) // the caster's result on
		unset(record+0xae+spectators, record+0xbc)
		unset(record+0xbc, record+0xbe) // the tile's type
		unset(record+0xc4, record+0xc6) // and padding
	}
	return mask
}

// packetUnset gives, for each word of the module's packet areas that holds
// part of a POLY_FT4 (a tag of 9 words, a code of 0x2c to 0x2f), the bytes
// of its pad1 and pad2, walking each area's primitives from its start in the
// port's RAM as LIBGS packs them.
func (m *replayModule) packetUnset(ram *traceMemory) map[uint32]uint32 {
	masks := map[uint32]uint32{}
	for _, area := range m.packets {
		for at := area.start; at+4 <= area.end; {
			tag := ram.word(at)
			words := tag >> 24
			if tag == 0 || at+4*(words+1) > area.end {
				break
			}
			if words == 9 && ram.word(at+4)>>26 == 0x2c>>2 {
				masks[at+0x1c] |= 0xffff0000
				masks[at+0x24] |= 0xffff0000
			}
			at += 4 * (words + 1)
		}
	}
	return masks
}

// sameFunction reports whether one of the port's names for a function is the
// module's function row at addr, by its name or the module's copy of it
// (MODULE.NAME, the module's id with _ for - in the program's symbols).
func sameFunction(names []string, m *replayModule, addr uint32) bool {
	entry, ok := m.entries[addr]
	if !ok {
		return false
	}
	copied := strings.ReplaceAll(m.spec.ID, "-", "_") + "." + entry
	for _, name := range names {
		if name == entry || name == m.spec.ID+"."+entry || name == copied {
			return true
		}
	}
	return false
}

// replayLibraryName reports whether a data row's name is a Psy-Q library's:
// g_psyq_ or psyq_, or an SDK name, which starts with _ or a capital (a D_
// row is the game's, unnamed yet).
func replayLibraryName(name string) bool {
	switch {
	case strings.HasPrefix(name, "g_psyq_"), strings.HasPrefix(name, "psyq_"), strings.HasPrefix(name, "_"):
		return true
	case strings.HasPrefix(name, "D_"):
		return false
	}
	return name != "" && name[0] >= 'A' && name[0] <= 'Z'
}

// replayModules builds each module's view: its function rows' code and
// .rodata (the port runs its own code; the RAM holds the disc's bytes), its
// function words (the port's functions, B3) and the variables of the Psy-Q
// libraries PSY-Z replaces left out. Such a variable is a data row with a
// library's name that no code the port compiles names (used, the names of
// the port's globals.ld): PSY-Z keeps that state of its own, and the row
// runs to the next name.
func (p project) replayModules(config *projectConfig, used map[string]bool) map[string]*replayModule {
	resolver := newSymbolResolver(config)
	rows := map[string]map[uint32]int{}
	for _, m := range config.Modules {
		rows[m.ID] = map[uint32]int{}
		for index, f := range m.Functions {
			rows[m.ID][f.Addr] = index
		}
	}
	modules := map[string]*replayModule{}
	for _, m := range config.Modules {
		view := &replayModule{spec: m, moved: p.editionMaps[m.ID], entries: map[uint32]string{}}
		for index, start := range view.moved.starts {
			view.back = append(view.back, replayPiece{start + view.moved.deltas[index], view.moved.deltas[index]})
		}
		for _, f := range m.Functions {
			view.skipped = append(view.skipped, replaySpan{f.Addr, f.Addr + uint32(f.Size), "code"})
			view.names = append(view.names, replayName{f.Addr, f.Name})
			view.entries[f.Addr] = f.Name
			for _, r := range f.Rodata {
				view.skipped = append(view.skipped, replaySpan{r.Addr, r.Addr + uint32(r.Size), "code"})
			}
		}
		words, _ := portLoaderWords(config, resolver, rows, m)
		for _, word := range words {
			view.skipped = append(view.skipped, replaySpan{word.addr, word.addr + 4, "function word"})
		}
		for _, data := range m.Data {
			if m.contains(data.Addr, 1) {
				view.names = append(view.names, replayName{data.Addr, data.Name})
			}
		}
		sort.Slice(view.names, func(i, j int) bool { return view.names[i].addr < view.names[j].addr })
		for index, name := range view.names {
			if replayLibraryName(name.name) && !used[name.name] && m.function(name.name) == nil {
				end := uint32(m.end())
				if index+1 < len(view.names) {
					end = view.names[index+1].addr
				}
				view.skipped = append(view.skipped, replaySpan{name.addr, end, "a variable of a library PSY-Z replaces"})
			}
		}
		for _, name := range replayKept[m.ID] {
			if at, ok := resolver.exported[m.ID][name]; ok {
				view.skipped = append(view.skipped, replaySpan{at, at + 4, "a word a routine in assembly keeps"})
			}
		}
		sort.Slice(view.skipped, func(i, j int) bool { return view.skipped[i].start < view.skipped[j].start })
		if m.ID == "battle" || m.ID == "world" {
			view.left = append(view.left, replayScratchSaves...)
		}
		view.left = append(view.left, replayScratchStacks[m.ID]...)
		view.unset = map[uint32]uint32{}
		unsetBytes := func(start, end uint32) {
			for at := start; at < end; at++ {
				view.unset[at&^3] |= 0xff << (8 * (at & 3))
			}
		}
		for _, unset := range replayUnset[m.ID] {
			if at, ok := resolver.exported[m.ID][unset.name]; ok {
				unsetBytes(at+unset.offset, at+unset.offset+unset.bytes)
			}
		}
		for _, span := range replayScratchUnset[m.ID] {
			unsetBytes(traceScratchBase+span.start, traceScratchBase+span.end)
		}
		for _, name := range replayScratchCopies[m.ID] {
			if at, ok := resolver.exported[m.ID][name]; ok {
				for _, span := range replayScratchSaves {
					unsetBytes(at+span.start-traceScratchBase, at+span.end-traceScratchBase)
				}
				for _, span := range replayScratchUnset[m.ID] {
					unsetBytes(at+span.start, at+span.end)
				}
			}
		}
		for _, init := range replayInits[m.ID] {
			if at, ok := resolver.exported[m.ID][init.name]; ok {
				init.at = at
				view.inits = append(view.inits, init)
			}
		}
		for _, packet := range replayPackets[m.ID] {
			if at, ok := resolver.exported[m.ID][packet.name]; ok {
				for area := uint32(0); area < packet.areas; area++ {
					start := at + area*packet.bytes
					view.packets = append(view.packets, replaySpan{start, start + packet.bytes, packet.name})
				}
			}
		}
		if threads, ok := resolver.exported[m.ID]["g_thread_contexts"]; ok {
			// A thread's slot: the port's threads keep their registers and
			// stacks of their own (src/port/threads.c). Slot 0 is the main
			// loop's, which runs on the main stack: WORLD keeps panels'
			// data in its stack's room (world.h).
			for slot := uint32(0); slot < threadSlots; slot++ {
				at := threads + slot*0x400
				view.left = append(view.left, replaySpan{at + 0x10, at + 0x48, "a thread's saved registers"})
				if slot != 0 {
					view.left = append(view.left, replaySpan{at + 0x6c, at + 0x400, "a thread's stack"})
					traceAt := view.moved.at(at)
					view.traceStacks = append(view.traceStacks, replaySpan{traceAt + 0x6c, traceAt + 0x400, "a thread's stack"})
				}
			}
		}
		if decoders, ok := replayDecoders[m.ID]; ok {
			for _, picture := range decoders.pictures {
				if at, ok := resolver.exported[m.ID][picture.name]; ok {
					view.left = append(view.left, replaySpan{at, at + picture.bytes, "the MDEC's picture"})
				}
			}
			for _, name := range decoders.vlc {
				if at, ok := resolver.exported[m.ID][name]; ok {
					view.vlc = append(view.vlc, at)
				}
			}
		}
		modules[m.ID] = view
	}
	return modules
}

// residentCheck is a module's first function, whose bytes in the port's RAM
// say the module is there.
type residentCheck struct {
	module     *replayModule
	start, end uint32
	hash       string
}

// replayDifference is a word that differs at a wait.
type replayDifference struct {
	addr, port, trace uint32
}

// compareReplay compares the port's RAM at each wait with the trace's, and
// writes the report to out: the waits with words that differ, each word by its
// name (MODULE.GLOBAL+OFFSET) with both values, and each name from the first
// wait it differs at. A module is in RAM when the port's RAM holds its first
// function's bytes; its addresses, and the words that point into it, are taken
// through the two discs' links; a word that holds one of the port's functions
// equals one that holds the function row of that name on the trace's disc,
// also of a module no longer in RAM (an effect's callbacks), and a primitive's
// tag one whose link goes the same way. Left out: the kernel's area (the
// BIOS's; the port has none), the stack the PS1's start-up gives the game and
// the stack pointer a reset goes back to (the port runs on stacks of its own),
// the threads' saved registers and stacks (g_thread_contexts), each resident
// module's code and .rodata and its function words, and a read's buffer in the
// records that hold it partly read (reads, from the replay's reads.txt), which
// is compared whole at the next, the bytes a read gives past the file of the
// module it loads until the game writes them, the game heap's cells free on
// both sides and each word of a cell the game takes until it writes it, what
// the movie's decoders write otherwise (replayDecoders), what the routines in
// assembly keep that their C twins leave to the platform or to a frame
// (replayKept, replayScratchSaves, replayScratchStacks), the bytes that hold
// a copy of what a local the game leaves unset held (replayUnset,
// replayScratchUnset, replayScratchCopies, replayInits, replayPackets), and
// what a module no longer in RAM left in the room the game has not written
// over, as each disc's file holds it. What else such a module left the game
// has not written over, it compares through that module's links, with the
// module's own rules.
func (p project) compareReplay(config *projectConfig, tracePath, portPath, out string, used map[string]bool, natives map[uint32][]string, reads []replayRead) (string, error) {
	modules := p.replayModules(config, used)
	var checks []residentCheck
	for _, m := range config.Modules {
		if len(m.Functions) == 0 {
			continue
		}
		f := m.Functions[0]
		checks = append(checks, residentCheck{modules[m.ID], f.Addr, f.Addr + uint32(f.Size), f.Hash})
	}
	traceFile, err := os.Open(tracePath)
	if err != nil {
		return "", err
	}
	defer traceFile.Close()
	unzipped, err := gzip.NewReader(traceFile)
	if err != nil {
		return "", err
	}
	portFile, err := os.Open(portPath)
	if err != nil {
		return "", err
	}
	defer portFile.Close()
	traceReader, portReader := newTraceRAMReader(unzipped), newTraceRAMReader(portFile)
	var traceRAM, portRAM traceMemory
	resolver := newSymbolResolver(config)
	global := []replaySpan{{traceRAMBase, traceRAMBase + 0x10000, "the kernel's area"}}
	// The game heap: a cell free on both sides holds nothing of the game's,
	// and the main loop's stack reaches into its top cells (QUIRKS.md,
	// world_card_run_menu_screen and world_name_run_entry_screen).
	heapStart, _ := resolver.exported[mainModuleID]["g_main_high_overlay_window"]
	heapTable, heapKnown := resolver.exported[mainModuleID]["g_main_heap_game_allocator_table"]
	heapEnd := heapStart + 64*2048
	traceHeapTable := modules[mainModuleID].moved.at(heapTable)
	// The PS1's main stack, from the heap's end to the RAM's end and in the
	// heap's free cells: a pointer into it, or into a resident module's
	// thread stack, is the port's pointer into its own stacks.
	mainStack := replaySpan{heapEnd, traceRAMBase + traceRAMBytes, "the main loop's stack"}
	var freeCells [64]bool
	// The bytes a read gives past the file of the module it loads (MAIN
	// reads a whole window from the module's sector): the disc's next
	// sectors, on each side its own disc's, until the game writes them.
	surplus := map[uint32]bool{}
	// The modules that left RAM, the latest first, and each word of what one
	// left that the game has not written since, with its module: in the room
	// no module loaded over, and in the scratchpad where its rules hold.
	var gone []*replayModule
	stale := map[uint32]*replayModule{}
	// The words of a heap cell the game took that it has not written since:
	// each side's cell holds what it held while free (on the PS1, what a
	// screen's stack frame that reaches into the heap left there: the card
	// screen's, QUIRKS.md).
	fresh := map[uint32]bool{}
	// The bytes of the packet areas' primitives that hold a local's unset
	// bytes (replayPackets), at this wait.
	packetMasks := map[uint32]uint32{}
	terminator := uint32(0) // LIBGPU's ordering-table terminator on the trace's disc
	if at, ok := resolver.exported[mainModuleID]["g_psyq_gpu_ot_terminator"]; ok {
		terminator = modules[mainModuleID].moved.at(at)
	}
	var resident []*replayModule
	residentKey := ""
	stackStart := uint32(0)
	differing := map[uint32]replayDifference{}
	var report strings.Builder
	firstWait, waits, compared, listed := uint32(0), 0, 0, 0
	worst := map[string]int{}
	first := map[string]string{}
	shown := ""
	ended := ""

	word := (*traceMemory).word
	cellFree := func(cell uint32) bool {
		byteAt := func(m *traceMemory, addr uint32) uint32 { return word(m, addr&^3) >> (8 * (addr & 3)) & 0xff }
		return heapKnown && byteAt(&portRAM, heapTable+cell) == 0 && byteAt(&traceRAM, traceHeapTable+cell) == 0
	}
	moduleAt := func(addr uint32) *replayModule {
		for _, m := range resident {
			if addr >= m.spec.Load && addr < uint32(m.spec.end()) {
				return m
			}
		}
		return nil
	}
	traceModuleAt := func(addr uint32) *replayModule {
		for _, m := range resident {
			if addr >= m.spec.Load && addr < m.traceEnd() {
				return m
			}
		}
		return nil
	}
	wait := uint32(0)
	skipped := func(addr uint32) bool {
		if addr >= heapStart && addr < heapEnd && freeCells[(addr-heapStart)/2048] {
			return true
		}
		if surplus[addr] || fresh[addr] {
			return true
		}
		if g := stale[addr]; g != nil && moduleAt(addr) == nil {
			for _, span := range g.left {
				if addr >= span.start && addr < span.end {
					return true
				}
			}
			if g.skips(addr) != "" {
				return true
			}
		}
		if addr >= stackStart && addr < traceRAMBase+traceRAMBytes {
			return true
		}
		for _, r := range reads {
			if wait >= r.first && wait <= r.last && addr >= r.addr && addr < r.addr+r.bytes {
				return true
			}
		}
		for _, m := range resident {
			for _, span := range m.left {
				if addr >= span.start && addr < span.end {
					return true
				}
			}
			for _, buffer := range m.vlc {
				// A run-level decode command (0x3 in its top bits) and its
				// size in words.
				command := word(&portRAM, buffer)
				if command>>28 != 3 || command != word(&traceRAM, buffer) {
					continue
				}
				end := buffer + 4 + 4*(command&0xffff)
				if addr >= end && addr < end+replayEndBlocks {
					return true
				}
			}
		}
		for _, span := range global {
			if addr >= span.start && addr < span.end {
				return true
			}
		}
		if m := moduleAt(addr); m != nil && m.skips(addr) != "" {
			return true
		}
		return false
	}
	nameOf := func(addr uint32) string {
		if m := moduleAt(addr); m != nil {
			return m.nameOf(addr)
		}
		if addr >= traceScratchBase && addr < traceScratchBase+traceScratchSize {
			return fmt.Sprintf("scratchpad+0x%x", addr-traceScratchBase)
		}
		return fmt.Sprintf("0x%08x", addr)
	}
	// images are each module's file on the two discs, read when a word is
	// first taken for what the module left in RAM.
	images := map[string][2][]byte{}
	imageOf := func(m *replayModule) [2][]byte {
		files, ok := images[m.spec.ID]
		if !ok {
			files[0], _ = os.ReadFile(filepath.Join(p.filesRoot, filepath.FromSlash(m.spec.File)))
			files[1], _ = os.ReadFile(p.outputDir("link", m.spec.ID, path.Base(m.spec.File)))
			images[m.spec.ID] = files
		}
		return files
	}
	residentNow := func(m *replayModule) bool { return slices.Contains(resident, m) }
	// leftover reports whether the words at the port's address addr are
	// what a module no longer in RAM left there, as each disc's file holds
	// it, byte by byte where the game wrote over part of a word, or the
	// port's function where the file holds the function's address: the game
	// reuses part of a module's room and leaves the rest.
	leftover := func(addr, portWord, traceWord uint32) bool {
		for _, m := range modules {
			if addr < m.spec.Load || addr >= uint32(m.spec.end()) || residentNow(m) {
				continue
			}
			files := imageOf(m)
			offset, traceOffset := addr-m.spec.Load, m.moved.at(addr)-m.spec.Load
			if int(offset)+4 > len(files[0]) || int(traceOffset)+4 > len(files[1]) {
				continue
			}
			original, edition := binary.LittleEndian.Uint32(files[0][offset:]), binary.LittleEndian.Uint32(files[1][traceOffset:])
			if edition == traceWord && sameFunction(natives[portWord], m, m.toOriginal(traceWord)) {
				return true
			}
			same := true
			for lane := uint32(0); lane < 32; lane += 8 {
				port, trace := portWord>>lane&0xff, traceWord>>lane&0xff
				if port != trace && (port != original>>lane&0xff || trace != edition>>lane&0xff) {
					same = false
				}
			}
			if same {
				return true
			}
		}
		return false
	}
	// intoStacks reports whether the port's word points into its stacks
	// where the trace's points into the PS1's: the main stack, or a
	// thread's of a module in RAM or of one that left it, whose threads'
	// primitives what it left still link.
	intoStacks := func(portWord, traceWord uint32) bool {
		if portWord < portStacksStart || portWord >= portStacksEnd {
			return false
		}
		if traceWord >= heapStart && traceWord < heapEnd && freeCells[(traceWord-heapStart)/2048] {
			return true
		}
		stacks := []replaySpan{mainStack}
		for _, m := range resident {
			stacks = append(stacks, m.traceStacks...)
		}
		for _, g := range gone {
			stacks = append(stacks, g.traceStacks...)
		}
		for _, span := range stacks {
			if traceWord >= span.start && traceWord < span.end {
				return true
			}
		}
		return false
	}
	// through reports whether match takes the port's address of the trace's
	// address a: through the module in RAM that holds it, else through each
	// module that left RAM, the latest first, that held it (a pointer the
	// game keeps into what it left).
	through := func(a uint32, match func(m *replayModule, original uint32) bool) bool {
		if m := traceModuleAt(a); m != nil && match(m, m.toOriginal(a)) {
			return true
		}
		for _, g := range gone {
			if a >= g.spec.Load && a < g.traceEnd() && match(g, g.toOriginal(a)) {
				return true
			}
		}
		return false
	}
	// check compares the word at the port's address addr with the trace's:
	// in a module in RAM, or in what a module that left it left, the same
	// word through its address map.
	check := func(addr uint32) {
		if skipped(addr) {
			delete(differing, addr)
			return
		}
		at, unset := addr, uint32(0)
		if m := moduleAt(addr); m != nil {
			at, unset = m.moved.at(addr), m.initUnset(&portRAM, addr)
		} else if g := stale[addr]; g != nil {
			if addr >= g.spec.Load && addr < uint32(g.spec.end()) {
				at = g.moved.at(addr)
			}
			unset = g.initUnset(&portRAM, addr) | g.unset[addr]
		}
		for _, m := range resident {
			unset |= m.unset[addr]
		}
		unset |= packetMasks[addr]
		portWord, traceWord := word(&portRAM, addr)&^unset, word(&traceRAM, at)&^unset
		if portWord == traceWord {
			delete(differing, addr)
			return
		}
		if through(traceWord, func(m *replayModule, original uint32) bool {
			return original == portWord || sameFunction(natives[portWord], m, original)
		}) {
			delete(differing, addr)
			return
		}
		// A function of a module no longer in RAM, which the game still
		// names (an effect's callbacks): the port's function of its row.
		if len(natives[portWord]) != 0 {
			for _, m := range modules {
				if traceWord >= m.spec.Load && traceWord < m.traceEnd() && sameFunction(natives[portWord], m, m.toOriginal(traceWord)) {
					delete(differing, addr)
					return
				}
			}
		}
		if leftover(addr, portWord, traceWord) {
			delete(differing, addr)
			return
		}
		if intoStacks(portWord, traceWord) {
			delete(differing, addr)
			return
		}
		// A primitive's or an ordering table's tag: its length in the top
		// byte and the next one's address in the low 24 bits; the port's
		// ClearOTagR (PSY-Z's) ends a table with 0xffffff where the PS1's
		// links LIBGPU's terminator.
		if portWord>>24 == traceWord>>24 {
			portLink, traceLink := portWord&0xffffff, traceWord&0xffffff
			if portLink == 0xffffff && traceLink == terminator&0xffffff {
				delete(differing, addr)
				return
			}
			if through(traceRAMBase|traceLink, func(_ *replayModule, original uint32) bool { return original&0xffffff == portLink }) {
				delete(differing, addr)
				return
			}
			// A primitive on a stack: the port's lie in the 16 MiB a link
			// reaches.
			if intoStacks(traceRAMBase|portLink, traceRAMBase|traceLink) {
				delete(differing, addr)
				return
			}
		}
		differing[addr] = replayDifference{addr, portWord, traceWord}
	}
	for {
		traceWait, traceRuns, traceErr := traceReader.read()
		portWait, portRuns, portErr := portReader.read()
		if errors.Is(portErr, io.EOF) || errors.Is(traceErr, io.EOF) {
			break
		}
		if traceErr != nil {
			return "", fmt.Errorf("%s: %w", tracePath, traceErr)
		}
		if portErr != nil {
			return "", fmt.Errorf("%s: %w", portPath, portErr)
		}
		if traceWait != portWait {
			return "", fmt.Errorf("the port's record %d where the trace's %d", portWait, traceWait)
		}
		traceRAM.apply(traceRuns)
		portRAM.apply(portRuns)
		wait = portWait
		if stackStart == 0 {
			// The start-up's stack: _stacksize bytes below the RAM's end.
			if size, ok := resolver.exported[mainModuleID]["_stacksize"]; ok {
				stackStart = traceRAMBase + traceRAMBytes - word(&portRAM, size)
			}
		}
		var now []*replayModule
		var key strings.Builder
		for _, c := range checks {
			bytes := make([]byte, 0, c.end-c.start)
			for addr := c.start; addr < c.end; addr += 4 {
				w := word(&portRAM, addr)
				bytes = append(bytes, byte(w), byte(w>>8), byte(w>>16), byte(w>>24))
			}
			sum := sha256.Sum256(bytes)
			if hex.EncodeToString(sum[:8]) == c.hash {
				now = append(now, c.module)
				key.WriteString(c.module.spec.ID + " ")
			}
		}
		// What the modules that left RAM since the previous wait left.
		if key.String() != residentKey {
			heldNow := func(addr uint32) bool {
				for _, m := range now {
					if addr >= m.spec.Load && addr < uint32(m.spec.end()) {
						return true
					}
				}
				return false
			}
			for _, m := range resident {
				if slices.Contains(now, m) {
					continue
				}
				gone = append([]*replayModule{m}, slices.DeleteFunc(gone, func(g *replayModule) bool { return g == m })...)
				for addr := m.spec.Load; addr < uint32(m.spec.end()); addr += 4 {
					if !heldNow(addr) {
						stale[addr] = m
					}
				}
				for addr := uint32(traceScratchBase); addr < traceScratchBase+traceScratchSize; addr += 4 {
					held := m.unset[addr] != 0
					for _, span := range m.left {
						held = held || addr >= span.start && addr < span.end
					}
					if held {
						stale[addr] = m
					}
				}
			}
			gone = slices.DeleteFunc(gone, func(g *replayModule) bool { return slices.Contains(now, g) })
			for addr := range stale {
				if heldNow(addr) {
					delete(stale, addr)
				}
			}
		}
		var taken []uint32
		for cell := range freeCells {
			free := cellFree(uint32(cell))
			if freeCells[cell] && !free {
				taken = append(taken, uint32(cell))
				for addr := heapStart + uint32(cell)*2048; addr < heapStart+uint32(cell+1)*2048; addr += 4 {
					fresh[addr] = true
				}
			}
			freeCells[cell] = free
		}
		// A word the game writes is no longer what a module left, what a
		// read gave past its module's file or what a cell held while free.
		for _, run := range portRuns {
			for i := range run.words {
				addr := run.address + 4*uint32(i)
				delete(surplus, addr)
				delete(stale, addr)
				delete(fresh, addr)
			}
		}
		for _, run := range traceRuns {
			for i := range run.words {
				addr := run.address + 4*uint32(i)
				original := addr
				if m := traceModuleAt(addr); m != nil {
					original = m.toOriginal(addr)
				}
				delete(surplus, original)
				delete(stale, original)
				delete(fresh, original)
				for _, g := range gone {
					if addr >= g.spec.Load && addr < g.traceEnd() && stale[g.toOriginal(addr)] == g {
						delete(stale, g.toOriginal(addr))
					}
				}
			}
		}
		clear(packetMasks)
		for _, m := range now {
			for addr, mask := range m.packetUnset(&portRAM) {
				packetMasks[addr] |= mask
			}
		}
		for _, r := range reads {
			if r.last+1 != wait {
				continue
			}
			for _, m := range now {
				if end := uint32(m.spec.end()); m.spec.Load == r.addr && end < r.addr+r.bytes {
					for addr := (end + 3) &^ 3; addr < r.addr+r.bytes; addr += 4 {
						surplus[addr] = true
					}
				}
			}
		}
		compared++
		if key.String() != residentKey {
			resident, residentKey = now, key.String()
			for addr := uint32(traceRAMBase); addr < traceRAMBase+traceRAMBytes; addr += 4 {
				check(addr)
			}
			for addr := uint32(traceScratchBase); addr < traceScratchBase+traceScratchSize; addr += 4 {
				check(addr)
			}
		} else {
			for _, run := range portRuns {
				for i := range run.words {
					check(run.address + 4*uint32(i))
				}
			}
			for _, run := range traceRuns {
				for i := range run.words {
					addr := run.address + 4*uint32(i)
					if m := traceModuleAt(addr); m != nil {
						addr = m.toOriginal(addr)
					}
					check(addr)
				}
			}
			// A cell of the heap the game takes, left out while free.
			for _, cell := range taken {
				for addr := heapStart + cell*2048; addr < heapStart+(cell+1)*2048; addr += 4 {
					check(addr)
				}
			}
			// A read's buffer, left out while partly read, once it is whole.
			for _, r := range reads {
				if r.last+1 == wait {
					for addr := r.addr; addr < r.addr+r.bytes; addr += 4 {
						check(addr)
					}
				}
			}
		}
		if len(differing) == 0 {
			if shown != "" {
				fmt.Fprintf(&report, "wait %d: no word differs\n", portWait)
				shown = ""
			}
			continue
		}
		waits++
		if firstWait == 0 {
			firstWait = portWait
		}
		addrs := make([]uint32, 0, len(differing))
		for addr := range differing {
			addrs = append(addrs, addr)
		}
		slices.Sort(addrs)
		groups := map[string]int{}
		for _, addr := range addrs {
			name := nameOf(addr)
			if cut := strings.IndexByte(name, '+'); cut > 0 {
				name = name[:cut]
			}
			groups[name]++
			if _, seen := first[name]; !seen {
				d := differing[addr]
				first[name] = fmt.Sprintf("from wait %d (%s): %08x port %08x trace %08x", portWait, strings.TrimSpace(residentKey), addr, d.port, d.trace)
			}
		}
		for name := range groups {
			worst[name]++
		}
		// A wait is listed when its words, or their values, differ from the
		// previous wait's.
		var listing strings.Builder
		for i, addr := range addrs {
			if i == portReplayShown {
				fmt.Fprintf(&listing, "  ... %d more\n", len(addrs)-i)
				break
			}
			d := differing[addr]
			fmt.Fprintf(&listing, "  %08x %-48s port %08x trace %08x\n", addr, nameOf(addr), d.port, d.trace)
		}
		ended = fmt.Sprintf("wait %d (%s): %d words differ\n%s", portWait, strings.TrimSpace(residentKey), len(addrs), listing.String())
		if listing.String() != shown && listed < portReplayWaits {
			report.WriteString(ended)
			shown = listing.String()
			listed++
			ended = ""
		}
	}
	if ended != "" {
		report.WriteString("the last wait compared:\n" + ended)
	}
	var summary strings.Builder
	if waits == 0 {
		fmt.Fprintf(&summary, "RAM: the port's equals the trace's at each of %d waits\n", compared)
	} else {
		fmt.Fprintf(&summary, "RAM: %d of %d waits differ, the first at wait %d\n", waits, compared, firstWait)
		names := make([]string, 0, len(worst))
		for name := range worst {
			names = append(names, name)
		}
		sort.Slice(names, func(i, j int) bool {
			if worst[names[i]] != worst[names[j]] {
				return worst[names[i]] > worst[names[j]]
			}
			return names[i] < names[j]
		})
		fmt.Fprintf(&report, "\nnames that differ, by the waits they differ at, each from its first:\n")
		for _, name := range names {
			fmt.Fprintf(&report, "  %6d %s, %s\n", worst[name], name, first[name])
		}
		for i, name := range names {
			if i == 10 {
				break
			}
			fmt.Fprintf(&summary, "  %6d waits: %s\n", worst[name], name)
		}
	}
	if err := os.WriteFile(out, []byte(summary.String()+"\n"+report.String()), 0o644); err != nil {
		return "", err
	}
	return summary.String(), nil
}
