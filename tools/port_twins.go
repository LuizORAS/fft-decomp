// port_twins.go tests the port's C of what the game has in assembly, which
// only the port compiles, against the assembly: the C twin of each routine,
// the C under PORT of each C function that holds assembly, and the GTE
// operations (psx/gte.h); and the port's divisions (src/port/divide.h). make
// build EDITION=port builds each routine and function at its PS1 address, as
// make check does, and the GTE operations and the divisions with the PS1's
// compiler, and writes their words to
// build/<edition>/<target>/test/twin_code.h; links the test program
// (src/port/test/twin_test.c), which runs them through an interpreter of the
// R3000 beside the port's code; and runs it where the host runs the target's
// programs.
package main

import (
	"bytes"
	"debug/elf"
	"encoding/binary"
	"fmt"
	"os"
	"os/exec"
	"path/filepath"
	"slices"
	"strings"
)

// portTwin is a function row that is assembly on the PS1, or C that holds
// some, or a Psy-Q library's C that the port compiles, and that the port runs
// in C: a routine with a C twin, a C source with the port's code beside its
// assembly (portReplacesAssembly), or one of portPsyqSources. native is its
// name in the port, object its copy's object and calls the functions its copy
// binds.
type portTwin struct {
	module *moduleSpec
	f      *functionSpec
	native string
	object string
	calls  []portCall
}

// portCall is a function a twin's copy binds: the row of module and name, at
// addr on the PS1, and target, the symbol the copy calls it by.
type portCall struct {
	module, name string
	addr         uint32
	target       string
}

// portReplacesAssembly tells whether a C source holds assembly and the
// port's code for it.
func portReplacesAssembly(source []byte) bool {
	return bytes.Contains(source, []byte("__asm__")) && bytes.Contains(source, []byte("#ifdef "+portOption))
}

// portRoutine is what the twin test compares: the words of a routine at addr
// on the PS1 and the port's function of that name, what the routine calls,
// and its constant data (a switch's table), rodata at rodataAddr. A routine
// of words alone has no function of the port: another's words call it
// (portCalledWords).
type portRoutine struct {
	name       string
	addr       uint32
	text       []byte
	calls      []portRoutineCall
	rodataAddr uint32
	rodata     []byte
	wordsOnly  bool
}

// portRoutineCall is a function a routine calls, at addr on the PS1 and
// named name in the port: another routine of the test (its index), or, when
// routine is -1, the port's function, which both sides of the test call.
type portRoutineCall struct {
	addr    uint32
	routine int
	name    string
}

// portTwinCode is twin_code.h: for each routine its words, the port's
// function, what it calls and one entry of the table routines.
func portTwinCode(prefix string, routines []portRoutine) []byte {
	var out bytes.Buffer
	out.WriteString("/* Written by make build EDITION=port: the words of each routine as the PS1\n" +
		" * runs it, at its address, the port's C for it, which\n" +
		" * src/port/test/twin_test.c compares, what each calls and its constant\n" +
		" * data. */\n")
	outside := map[string]int{}
	for _, routine := range routines {
		for _, call := range routine.calls {
			if _, ok := outside[call.name]; call.routine < 0 && !ok {
				outside[call.name] = len(outside)
				fmt.Fprintf(&out, "\nPORT_GAME_CALL uint32_t outside_%d() __asm__(%s);", outside[call.name], cStringLiteral(prefix+call.name))
			}
		}
	}
	if len(outside) > 0 {
		out.WriteString("\n")
	}
	for index, routine := range routines {
		out.WriteString("\n")
		if !routine.wordsOnly {
			fmt.Fprintf(&out, "PORT_GAME_CALL uint32_t twin_%d(uint32_t, uint32_t, uint32_t, uint32_t) __asm__(%s);\n", index, cStringLiteral(prefix+routine.name))
		}
		fmt.Fprintf(&out, "static const uint32_t words_%d[] = {", index)
		for offset := 0; offset+4 <= len(routine.text); offset += 4 {
			separator := " "
			if offset%32 == 0 {
				separator = "\n    "
			}
			fmt.Fprintf(&out, "%s0x%08x,", separator, binary.LittleEndian.Uint32(routine.text[offset:]))
		}
		fmt.Fprintf(&out, "\n};\nstatic uint32_t hits_%d[%d];\n", index, len(routine.text)/4)
		if len(routine.rodata) > 0 {
			fmt.Fprintf(&out, "static const uint8_t rodata_%d[] = {", index)
			for offset, b := range routine.rodata {
				separator := " "
				if offset%16 == 0 {
					separator = "\n    "
				}
				fmt.Fprintf(&out, "%s0x%02x,", separator, b)
			}
			out.WriteString("\n};\n")
		}
		if len(routine.calls) > 0 {
			fmt.Fprintf(&out, "static const callee_t calls_%d[] = {\n", index)
			for _, call := range routine.calls {
				native := "NULL"
				if call.routine < 0 {
					native = fmt.Sprintf("(native_t)outside_%d", outside[call.name])
				}
				fmt.Fprintf(&out, "    {0x%08x, %d, %s, %s},\n", call.addr, call.routine, native, cStringLiteral(call.name))
			}
			out.WriteString("};\n")
		}
	}
	out.WriteString("\n/* The words the routines keep their return address in, and 0. */\nstatic const uint32_t return_words[] = {")
	for _, addr := range portReturnWords(routines) {
		fmt.Fprintf(&out, " 0x%08x,", addr)
	}
	out.WriteString(" 0 };\n")
	fmt.Fprintf(&out, "\nstatic routine_t routines[%d] = {\n", len(routines))
	for index, routine := range routines {
		calls, rodata := "NULL, 0", "0, NULL, 0"
		if len(routine.calls) > 0 {
			calls = fmt.Sprintf("calls_%d, %d", index, len(routine.calls))
		}
		if len(routine.rodata) > 0 {
			rodata = fmt.Sprintf("0x%08x, rodata_%d, %d", routine.rodataAddr, index, len(routine.rodata))
		}
		twin := fmt.Sprintf("twin_%d", index)
		if routine.wordsOnly {
			twin = "NULL"
		}
		fmt.Fprintf(&out, "    {%s, %s, 0x%08x, %d, words_%d, hits_%d, %s, %s},\n",
			cStringLiteral(routine.name), twin, routine.addr, len(routine.text)/4, index, index, calls, rodata)
	}
	out.WriteString("};\n")
	return out.Bytes()
}

// portReturnWords returns the words of the RAM the routines keep their return
// address in around a call (InitGeom's to _patch_gte, the matrix stack's to
// printf): a store of $ra through a register an earlier lui of the routine
// set, sorted.
func portReturnWords(routines []portRoutine) []uint32 {
	seen := map[uint32]bool{}
	var words []uint32
	for _, routine := range routines {
		for offset := 0; offset+4 <= len(routine.text); offset += 4 {
			word := binary.LittleEndian.Uint32(routine.text[offset:])
			base := word >> 21 & 31
			if word>>26 != 43 || word>>16&31 != 31 || base == 29 {
				continue
			}
			for back := offset - 4; back >= 0; back -= 4 {
				earlier := binary.LittleEndian.Uint32(routine.text[back:])
				if earlier>>26 == 15 && earlier>>16&31 == base {
					addr := earlier<<16 + uint32(int32(int16(word)))
					if !seen[addr] {
						seen[addr] = true
						words = append(words, addr)
					}
					break
				}
			}
		}
	}
	slices.Sort(words)
	return words
}

// portCalls returns the addresses text, at addr, calls with jal, and whether
// it leaves otherwise than by those calls and its return: through a register
// (jalr, or jr of another register than $ra) or by a jump out of it.
func portCalls(addr uint32, text []byte) ([]uint32, bool) {
	var targets []uint32
	leaves := false
	end := addr + uint32(len(text))
	for offset := 0; offset+4 <= len(text); offset += 4 {
		word := binary.LittleEndian.Uint32(text[offset:])
		target := (addr+uint32(offset)+4)&0xf0000000 | (word&0x3ffffff)<<2
		switch {
		case word>>26 == 3:
			targets = append(targets, target)
		case word>>26 == 2:
			leaves = leaves || target < addr || target >= end
		case word>>26 == 0 && (word&63 == 9 || word&63 == 8 && word>>21&31 != 31):
			leaves = true
		}
	}
	return targets, leaves
}

// portCalledWords adds to routines, the first twins of them those of twins,
// the routines of their modules that a twin's words call and its copy does
// not, as VectorNormal's worker, whose work the port's C does itself: each
// runs as its words where the twin's words call it, and the test covers it
// there. It adds only one that calls nothing and returns by itself: a hook
// of the test takes the call to one that calls (InitGeom's _patch_gte, which
// works the BIOS), and one that leaves otherwise is not added (printf, a jump
// into the BIOS: dma_execute's words call it, and the test does not run
// them).
func (p project) portCalledWords(resolver symbolResolver, twins []portTwin, routines []portRoutine) ([]portRoutine, error) {
	added := map[*functionSpec]int{}
	for i, twin := range twins {
		bound := map[uint32]bool{}
		for _, call := range routines[i].calls {
			bound[call.addr] = true
		}
		targets, _ := portCalls(routines[i].addr, routines[i].text)
		for _, target := range targets {
			callee := twin.module.functionAt(target)
			if bound[target] || callee == nil {
				continue
			}
			bound[target] = true
			index, ok := added[callee]
			if !ok {
				sections, err := p.compileFunction(resolver, twin.module, callee, filepath.Join(p.workDir("twins"), twin.module.ID))
				if err != nil {
					return nil, fmt.Errorf("%s %s: %w", twin.module.ID, callee.Name, err)
				}
				text := sections[".text"]
				if len(text) != callee.Size || shortHash(text) != callee.Hash {
					return nil, fmt.Errorf("%s %s does not build to the original routine: make check MODULE=%s", twin.module.ID, callee.Name, twin.module.ID)
				}
				index = -1
				if calls, leaves := portCalls(callee.Addr, text); len(calls) == 0 && !leaves {
					index = len(routines)
					routine := portRoutine{name: qualifiedName(twin.module.ID, callee.Name), addr: callee.Addr, text: text, wordsOnly: true}
					if len(callee.Rodata) == 1 {
						routine.rodataAddr, routine.rodata = callee.Rodata[0].Addr, sections[".rodata"]
					}
					routines = append(routines, routine)
				}
				added[callee] = index
			}
			if index >= 0 {
				routines[i].calls = append(routines[i].calls, portRoutineCall{target, index, callee.Name})
			}
		}
	}
	return routines, nil
}

// gteOperations and portDivisions are the sources of the GTE operations'
// functions and of the divisions', which the PS1's compiler and the port's
// both build. The test places the PS1's at these addresses: they hold no
// address, so any does.
const (
	gteOperations     = "src/port/test/gte_operations.c"
	gteOperationsAddr = 0x80100000
	portDivisions     = "src/port/test/divisions.c"
	portDivisionsAddr = 0x80110000
)

// portTestFunctions compiles source with the PS1's compiler and returns its
// functions, placed from addr on.
func (p project) portTestFunctions(source string, addr uint32) ([]portRoutine, error) {
	profile, _ := compilerProfileNamed(defaultProfile)
	object := strings.TrimSuffix(filepath.Base(source), ".c")
	path, err := p.compileHistoricalObject(filepath.Join(p.root, source), filepath.Join(p.workDir("twins"), object), profile)
	if err != nil {
		return nil, err
	}
	file, err := elf.Open(path)
	if err != nil {
		return nil, err
	}
	defer file.Close()
	if file.Section(".rel.text") != nil {
		return nil, fmt.Errorf("%s: a function uses an address", source)
	}
	symbols, err := file.Symbols()
	if err != nil {
		return nil, err
	}
	text, err := file.Section(".text").Data()
	if err != nil {
		return nil, err
	}
	var functions []portRoutine
	for _, symbol := range symbols {
		if elf.ST_TYPE(symbol.Info) == elf.STT_FUNC {
			functions = append(functions, portRoutine{name: symbol.Name, addr: addr + uint32(symbol.Value), text: text[symbol.Value : symbol.Value+symbol.Size]})
		}
	}
	if len(functions) == 0 {
		return nil, fmt.Errorf("%s: no function", source)
	}
	return functions, nil
}

// testPortTwins builds the PS1's routine of each twin link has, of each GTE
// operation and of each division, builds the test that runs each beside the port's code in
// dir and runs it where the host runs target's programs.
func (p project) testPortTwins(config *projectConfig, dir, target string, link *portLink, jobs int) error {
	resolver := newSymbolResolver(config)
	routines := make([]portRoutine, 0, len(link.twins))
	index := map[string]int{}
	for i, twin := range link.twins {
		index[qualifiedName(twin.module.ID, twin.f.Name)] = i
	}
	for _, twin := range link.twins {
		sections, err := p.compileFunction(resolver, twin.module, twin.f, filepath.Join(p.workDir("twins"), twin.module.ID))
		if err != nil {
			return fmt.Errorf("%s %s: %w", twin.module.ID, twin.f.Name, err)
		}
		text := sections[".text"]
		if len(text) != twin.f.Size || shortHash(text) != twin.f.Hash {
			return fmt.Errorf("%s %s does not build to the original routine: make check MODULE=%s", twin.module.ID, twin.f.Name, twin.module.ID)
		}
		var calls []portRoutineCall
		for _, call := range twin.calls {
			routine, ok := index[qualifiedName(call.module, call.name)]
			if !ok {
				routine = -1
			}
			calls = append(calls, portRoutineCall{call.addr, routine, call.target})
		}
		routine := portRoutine{name: twin.native, addr: twin.f.Addr, text: text, calls: calls}
		if len(twin.f.Rodata) == 1 {
			routine.rodataAddr, routine.rodata = twin.f.Rodata[0].Addr, sections[".rodata"]
		}
		routines = append(routines, routine)
	}
	routines, err := p.portCalledWords(resolver, link.twins, routines)
	if err != nil {
		return fmt.Errorf("port %s: %w", target, err)
	}
	operations, err := p.portTestFunctions(gteOperations, gteOperationsAddr)
	if err != nil {
		return fmt.Errorf("port %s: the GTE operations: %w", target, err)
	}
	divisions, err := p.portTestFunctions(portDivisions, portDivisionsAddr)
	if err != nil {
		return fmt.Errorf("port %s: the divisions: %w", target, err)
	}
	routines = append(append(routines, operations...), divisions...)
	if err := writeFileIfChanged(filepath.Join(dir, "test", "twin_code.h"), portTwinCode(link.prefix, routines)); err != nil {
		return err
	}
	if failed, err := p.runPortBuild(dir, "twin_test.log", jobs, "fft_twin_test"); err != nil || len(failed) > 0 {
		return fmt.Errorf("port %s: the twin test does not build (%s): %v", target, p.relative(filepath.Join(dir, "twin_test.log")), err)
	}
	program := filepath.Join(dir, "fft_twin_test")
	if !portRunsHere(target) {
		fmt.Printf("port %s: twin test built over %d routines, %d GTE operations and %d divisions (%s.exe), to run on its system\n", target, len(link.twins), len(operations), len(divisions), p.relative(program))
		return nil
	}
	output, err := exec.Command(program).CombinedOutput()
	if writeErr := os.WriteFile(program+".out", output, 0o644); writeErr != nil {
		return writeErr
	}
	summary := ""
	for _, line := range strings.Split(string(output), "\n") {
		if rest, ok := strings.CutPrefix(line, "twin test: passed: "); ok {
			summary = rest
		}
	}
	if err != nil || summary == "" {
		return fmt.Errorf("port %s: the twin test failed (%s): %v", target, p.relative(program+".out"), err)
	}
	fmt.Printf("port %s: twin test: %s\n", target, summary)
	return nil
}
