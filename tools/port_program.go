// port_program.go checks and runs the port's program, which make build
// EDITION=port links from the copies of the game's functions, the traps and
// the stops, PSY-Z, SDL3 and src/port/ (main.c, which maps the PS1's memory,
// starts the loader and calls the game's main).
package main

import (
	"context"
	"debug/elf"
	"debug/pe"
	"errors"
	"fmt"
	"image"
	_ "image/png"
	"math"
	"os"
	"os/exec"
	"path/filepath"
	"slices"
	"sort"
	"strconv"
	"strings"
	"time"
)

// portProgramName is the program's CMake target and its file in a target's
// directory (.exe on Windows).
const portProgramName = "fft_port"

// portGameStarts is the line the program writes before it calls the game's
// main.
const portGameStarts = "port: the game's main starts"

// portSettingsReset and portSettingsAllOn, first among a run's options, put
// every change of the Developer's Cut on, whatever a settings.txt beside the
// program says.
const (
	portSettingsReset = "--set"
	portSettingsAllOn = portSwitchAll + "=on"
)

// portStopsAtMain is the line the program stops with in place of
// portGameStarts when it is given --stop-at-main.
const portStopsAtMain = "port: the game reaches its main, where --stop-at-main stops it"

// portTitleFunction is where the program over the player's disc must stop
// within portTitleFrames frames, once without input, when the opening movie
// plays whole, and once tapping Start from the first frame (--tap start),
// which skips it: the title screen's menu, which the emulator's runs reach
// with the same taps within the same budget (tools/emulator.lua's title
// step).
const (
	portTitleFunction = "open_title_update_menu"
	portTitleFrames   = 9000
)

// portTitleShot is the emulator's picture of the title screen's menu in the
// smoke's first session (tools/emulator.lua's title step, its first
// checkpoint), taken 90 frames after the menu's first call with the pad
// released; the program's is taken at that call, which must show the same
// screen.
const portTitleShot = "new-game/01-title.png"

// portSmokeDir is where make smoke EDITION=<that edition> writes the
// emulator's pictures of the disc of the PS1 edition the port edition builds
// with PORT added (the one whose options are the port's but PORT); "" when
// no PS1 edition has those options.
func (p project) portSmokeDir(config *projectConfig, port *buildEdition) string {
	for _, edition := range config.Editions.Editions {
		if !slices.Contains(edition.Options, portOption) &&
			len(edition.Options) == len(port.Options)-1 &&
			!slices.ContainsFunc(edition.Options, func(option string) bool { return !slices.Contains(port.Options, option) }) {
			return filepath.Join(p.root, "build", edition.Name, "smoke")
		}
	}
	return ""
}

// portOriginalTitleReference is the emulator's picture of the title screen's
// menu on the original disc, in the directory of make smoke without an
// edition.
func (p project) portOriginalTitleReference() string {
	return filepath.Join(p.root, "build", "smoke", filepath.FromSlash(portTitleShot))
}

// portTitleReference is the emulator's picture of the title screen's menu
// (portSmokeDir's); "" when there is none.
func (p project) portTitleReference(config *projectConfig, port *buildEdition) string {
	if dir := p.portSmokeDir(config, port); dir != "" {
		return filepath.Join(dir, filepath.FromSlash(portTitleShot))
	}
	return ""
}

// portShotDifference counts the pixels where two pictures of the TV differ
// in the PS1's 15-bit color: the emulator writes each 5-bit level shifted up
// three bits, PSY-Z scales it to 255 ((level * 255 + 15) / 31), and either
// gives the level back shifted down three bits.
func portShotDifference(file, reference string) (int, error) {
	pictures := make([]image.Image, 2)
	for i, name := range []string{file, reference} {
		in, err := os.Open(name)
		if err != nil {
			return 0, err
		}
		pictures[i], _, err = image.Decode(in)
		in.Close()
		if err != nil {
			return 0, fmt.Errorf("%s: %w", name, err)
		}
	}
	bounds, other := pictures[0].Bounds(), pictures[1].Bounds()
	if bounds.Dx() != other.Dx() || bounds.Dy() != other.Dy() {
		return 0, fmt.Errorf("the pictures are %dx%d and %dx%d", bounds.Dx(), bounds.Dy(), other.Dx(), other.Dy())
	}
	differ := 0
	for y := 0; y < bounds.Dy(); y++ {
		for x := 0; x < bounds.Dx(); x++ {
			r0, g0, b0, _ := pictures[0].At(bounds.Min.X+x, bounds.Min.Y+y).RGBA()
			r1, g1, b1, _ := pictures[1].At(other.Min.X+x, other.Min.Y+y).RGBA()
			// RGBA gives 16 bits a channel: the 8-bit level is the high byte.
			if r0>>11 != r1>>11 || g0>>11 != g1>>11 || b0>>11 != b1>>11 {
				differ++
			}
		}
	}
	return differ, nil
}

// portLastColumn counts the pixels of a picture's last column that are not
// black, and all of them.
func portLastColumn(file string) (drawn, height int, err error) {
	in, err := os.Open(file)
	if err != nil {
		return 0, 0, err
	}
	defer in.Close()
	picture, _, err := image.Decode(in)
	if err != nil {
		return 0, 0, fmt.Errorf("%s: %w", file, err)
	}
	bounds := picture.Bounds()
	for y := bounds.Min.Y; y < bounds.Max.Y; y++ {
		if r, g, b, _ := picture.At(bounds.Max.X-1, y).RGBA(); r|g|b != 0 {
			drawn++
		}
	}
	return drawn, bounds.Dy(), nil
}

// checkPortProgram checks the program of dir. The PS1's RAM must not be
// executable, which it is in a 32-bit Linux program that does not mark its
// stack (the kernel then lets it run all its readable memory, as older
// kernels did for one whose stack is executable) and in a Windows program
// without NX_COMPAT (whose memory DEP leaves executable where it is opt-in);
// its base must be fixed, as the globals at their PS1 addresses need; and
// the game's code must lie between its marks, every copy's function there
// and no other global, since the fault handler takes that range as the
// game's.
func (p project) checkPortProgram(dir, target string, link *portLink) error {
	path := filepath.Join(dir, portProgramName)
	if _, err := os.Stat(path + ".exe"); err == nil {
		path += ".exe"
	}
	symbols, guards, err := readPortProgram(path)
	if err != nil {
		return fmt.Errorf("port %s: %s: %w", target, p.relative(path), err)
	}
	start, hasStart := symbols["port_game_code_start"]
	end, hasEnd := symbols["port_game_code_end"]
	if !hasStart || !hasEnd || start >= end {
		return fmt.Errorf("port %s: %s has no marks around the game's code", target, p.relative(path))
	}
	var problems []string
	for _, name := range link.functions {
		if address, ok := symbols[name]; !ok || address < start || address >= end {
			problems = append(problems, fmt.Sprintf("the game's %s is not between the marks", name))
		}
	}
	for name, address := range symbols {
		if address >= start && address < end && !link.game[name] && name != "port_game_code_start" {
			problems = append(problems, fmt.Sprintf("%s lies among the game's code", name))
		}
	}
	if len(problems) > 0 {
		sort.Strings(problems)
		return fmt.Errorf("port %s: %s: the game's code is not apart:\n  %s", target, p.relative(path), strings.Join(problems, "\n  "))
	}
	fmt.Printf("port %s: the program %s: the game's %d function copies and %d jumps between its marks (0x%08x-0x%08x); %s\n",
		target, p.relative(path), link.copies, len(link.changes), start, end, guards)
	return nil
}

// readPortProgram reads an ELF (Linux) or PE (Windows) program's global
// symbols by C name with their addresses, after checking that its data
// cannot run and that its base is fixed, which it says.
func readPortProgram(path string) (map[string]uint32, string, error) {
	file, err := os.Open(path)
	if err != nil {
		return nil, "", err
	}
	var magic [4]byte
	_, err = file.ReadAt(magic[:], 0)
	file.Close()
	if err != nil {
		return nil, "", err
	}
	if string(magic[:]) == elf.ELFMAG {
		return readELFPortProgram(path)
	}
	return readPEPortProgram(path)
}

func readELFPortProgram(path string) (map[string]uint32, string, error) {
	file, err := elf.Open(path)
	if err != nil {
		return nil, "", err
	}
	defer file.Close()
	if file.Type != elf.ET_EXEC {
		return nil, "", errors.New("it is position-independent, and its base must be fixed")
	}
	stack := false
	for _, prog := range file.Progs {
		if prog.Type == elf.PT_GNU_STACK {
			stack = true
			if prog.Flags&elf.PF_X != 0 {
				return nil, "", errors.New("its stack is executable, and older kernels make its data executable too")
			}
		}
	}
	if !stack {
		return nil, "", errors.New("it does not mark its stack (PT_GNU_STACK), so Linux lets it run its data")
	}
	all, err := file.Symbols()
	if err != nil {
		return nil, "", err
	}
	symbols := map[string]uint32{}
	for _, symbol := range all {
		bind := elf.ST_BIND(symbol.Info)
		if symbol.Section != elf.SHN_UNDEF && symbol.Section != elf.SHN_ABS && (bind == elf.STB_GLOBAL || bind == elf.STB_WEAK) {
			if symbol.Value > math.MaxUint32 {
				return nil, "", fmt.Errorf("%s lies at 0x%x, past the 4 GiB a pointer of the game's code reaches", symbol.Name, symbol.Value)
			}
			symbols[symbol.Name] = uint32(symbol.Value)
		}
	}
	return symbols, "its stack and data not executable (PT_GNU_STACK without X), its base fixed", nil
}

func readPEPortProgram(path string) (map[string]uint32, string, error) {
	const classExternal = 2 // IMAGE_SYM_CLASS_EXTERNAL
	file, err := pe.Open(path)
	if err != nil {
		return nil, "", err
	}
	defer file.Close()
	var characteristics uint16
	var base uint64
	prefix := ""
	switch header := file.OptionalHeader.(type) {
	case *pe.OptionalHeader32:
		characteristics, base, prefix = header.DllCharacteristics, uint64(header.ImageBase), "_"
	case *pe.OptionalHeader64:
		characteristics, base = header.DllCharacteristics, header.ImageBase
	default:
		return nil, "", errors.New("it is no program")
	}
	if characteristics&pe.IMAGE_DLLCHARACTERISTICS_NX_COMPAT == 0 {
		return nil, "", errors.New("it lacks NX_COMPAT, so its data is executable where DEP is opt-in")
	}
	if characteristics&pe.IMAGE_DLLCHARACTERISTICS_DYNAMIC_BASE != 0 {
		return nil, "", errors.New("its base is dynamic, and it must be fixed")
	}
	if file.FileHeader.Characteristics&pe.IMAGE_FILE_LARGE_ADDRESS_AWARE == 0 {
		return nil, "", errors.New("it is not large address aware, and the PS1's RAM lies past 2 GiB")
	}
	symbols := map[string]uint32{}
	for index := 0; index < len(file.COFFSymbols); index++ {
		symbol := &file.COFFSymbols[index]
		section := int(symbol.SectionNumber)
		if symbol.StorageClass == classExternal && section > 0 && section <= len(file.Sections) {
			name, err := symbol.FullName(file.StringTable)
			if err != nil {
				return nil, "", err
			}
			if cname, ok := strings.CutPrefix(name, prefix); ok {
				address := base + uint64(file.Sections[section-1].VirtualAddress) + uint64(symbol.Value)
				if address > math.MaxUint32 {
					return nil, "", fmt.Errorf("%s lies at 0x%x, past the 4 GiB a pointer of the game's code reaches", cname, address)
				}
				symbols[cname] = uint32(address)
			}
		}
		index += int(symbol.NumberOfAuxSymbols)
	}
	if len(symbols) == 0 {
		return nil, "", errors.New("it has no symbols")
	}
	return symbols, "NX_COMPAT, its base fixed, large address aware", nil
}

// testPortProgram runs the program of dir where the host runs target's
// programs: over the synthetic disc the loader's test wrote, whose data are
// not the game's, where it must stop at the game's main (--stop-at-main), and
// over the player's disc (scus-94221.bin at the repository's root) when it is
// there, where it must reach the game's main and then the title screen's
// menu (portTitleFunction), where it stops, once through the opening movie,
// once tapping Start and once as the original game (--original), tapping
// Start. Each stop is status 4, and is the last of the
// port's lines. At each stop on the title's menu the program writes the
// picture the TV shows (--shot, title.png, title-start.png and
// title-original.png in dir), which must equal the emulator's, reference or
// for the original game's original, pixel for pixel when it is there. Its
// settings come first (testPortSettings).
func (p project) testPortProgram(config *projectConfig, dir, target, reference, original string) error {
	program := filepath.Join(dir, portProgramName)
	if !portRunsHere(target) {
		fmt.Printf("port %s: the program built (%s.exe), to run on its system\n", target, p.relative(program))
		return nil
	}
	if err := p.testPortSettings(config, dir, target, program); err != nil {
		return err
	}
	// A run's stop is the line that starts with stop and ends with stopEnd.
	type programRun struct {
		name, out, reach, stop, stopEnd, shot, reference string
		args                                             []string
	}
	runs := []programRun{{"the synthetic disc", program + ".synthetic.out", portStopsAtMain, portStopsAtMain, "", "", "",
		[]string{"--stop-at-main", filepath.Join(dir, "test", "loader_synthetic.bin")}}}
	bin := filepath.Join(p.root, targetInput)
	_, binErr := os.Stat(bin)
	if binErr == nil {
		title := func(shot string, args ...string) []string {
			return append(append([]string{portSettingsReset, portSettingsAllOn, "--stop-at", portTitleFunction, "--frames", strconv.Itoa(portTitleFrames),
				"--shot", shot}, args...), bin)
		}
		stop, stopEnd := "port: the game reaches "+portTitleFunction+" at frame ", ", where --stop-at stops it"
		shot, startShot := filepath.Join(dir, "title.png"), filepath.Join(dir, "title-start.png")
		originalShot := filepath.Join(dir, "title-original.png")
		runs = append(runs,
			programRun{targetInput, program + ".out", portGameStarts, stop, stopEnd, shot, reference, title(shot)},
			programRun{targetInput + ", tapping Start", program + ".start.out", portGameStarts, stop, stopEnd,
				startShot, reference, title(startShot, "--tap", "start")},
			programRun{targetInput + " as the original game, tapping Start", program + ".original.out", portGameStarts, stop, stopEnd,
				originalShot, original, title(originalShot, "--original", "--tap", "start")})
	}
	_, referenceErr := os.Stat(reference)
	for _, run := range runs {
		if run.shot != "" {
			if err := os.Remove(run.shot); err != nil && !errors.Is(err, os.ErrNotExist) {
				return err
			}
		}
		ctx, cancel := context.WithTimeout(context.Background(), 5*time.Minute)
		output, err := exec.CommandContext(ctx, program, run.args...).CombinedOutput()
		cancel()
		if writeErr := os.WriteFile(run.out, output, 0o644); writeErr != nil {
			return writeErr
		}
		lines := strings.Split(strings.TrimRight(string(output), "\n"), "\n")
		reached := slices.Index(lines, run.reach)
		// port_trap's line, the last of the port's: what the game printed
		// itself comes out of its buffer at the exit, after it.
		stop := -1
		for i := len(lines) - 1; i >= reached && reached >= 0; i-- {
			if strings.HasPrefix(lines[i], "port: ") {
				stop = i
				break
			}
		}
		var exit *exec.ExitError
		if !errors.As(err, &exit) || exit.ExitCode() != 4 || stop < 0 || !strings.HasPrefix(lines[stop], run.stop) ||
			!strings.HasSuffix(lines[stop], run.stopEnd) {
			return fmt.Errorf("port %s: the program over %s did not reach \"%s\" and stop with status 4 at \"%s...%s\" (%s): %v",
				target, run.name, strings.TrimPrefix(run.reach, "port: "), strings.TrimPrefix(run.stop, "port: "),
				run.stopEnd, p.relative(run.out), err)
		}
		words := ""
		for _, line := range lines[:reached] {
			if strings.Contains(line, " function words: ") {
				words = strings.TrimPrefix(line, "port: ") + "; "
			}
		}
		then := strings.TrimPrefix(lines[stop], "port: ")
		if stop > reached {
			then = strings.TrimPrefix(run.reach, "port: ") + ", then " + then
		}
		if run.shot != "" {
			if _, err := os.Stat(run.shot); err != nil {
				return fmt.Errorf("port %s: the program over %s wrote no picture (%s): %v", target, run.name,
					p.relative(run.out), err)
			}
			then += "; its picture " + p.relative(run.shot)
			if _, err := os.Stat(run.reference); err == nil {
				differ, err := portShotDifference(run.shot, run.reference)
				if err != nil || differ > 0 {
					if err == nil {
						err = fmt.Errorf("%d pixels differ", differ)
					}
					return fmt.Errorf("port %s: the program's picture %s is not the emulator's %s: %v", target,
						p.relative(run.shot), p.relative(run.reference), err)
				}
				then += ", the emulator's pixel for pixel"
			}
		}
		fmt.Printf("port %s: the program over %s: %s%s\n", target, run.name, words, then)
	}
	if binErr != nil {
		fmt.Printf("port %s: the program: no %s at the repository's root, so the synthetic disc alone\n", target, targetInput)
	} else if reference == "" {
		fmt.Printf("port %s: the program: no PS1 edition has the port's options but %s, so its pictures are not compared\n",
			target, portOption)
	} else if referenceErr != nil {
		fmt.Printf("port %s: the program: no picture of the emulator's title (%s, from make smoke), so its pictures are not compared\n",
			target, p.relative(reference))
	}
	return nil
}
