// port_twins.go tests the port's C of what the game has in assembly, which
// only the port compiles, against the assembly: the C twin of each routine,
// the C under PORT of each C function that holds assembly, and the GTE
// operations (psx/gte.h). make build EDITION=port builds each routine and
// function at its PS1 address, as make check does, and the GTE operations
// with the PS1's compiler, and writes their words to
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
	"strings"
)

// portTwin is a function row that is assembly on the PS1, or C that holds
// some, and that the port runs in C: a routine with a C twin, or a C source
// with the port's code beside its assembly (portReplacesAssembly). native is
// its name in the port and object its copy's object.
type portTwin struct {
	module *moduleSpec
	f      *functionSpec
	native string
	object string
}

// portReplacesAssembly tells whether a C source holds assembly and the
// port's code for it.
func portReplacesAssembly(source []byte) bool {
	return bytes.Contains(source, []byte("__asm__")) && bytes.Contains(source, []byte("#ifdef "+portOption))
}

// portRoutine is what the twin test compares: the words of a routine at addr
// on the PS1 and the port's function of that name.
type portRoutine struct {
	name string
	addr uint32
	text []byte
}

// portTwinCode is twin_code.h: for each routine its words, the port's
// function and one entry of the table routines.
func portTwinCode(prefix string, routines []portRoutine) []byte {
	var out bytes.Buffer
	out.WriteString("/* Written by make build EDITION=port: the words of each routine as the PS1\n" +
		" * runs it, at its address, and the port's C for it, which\n" +
		" * src/port/test/twin_test.c compares. */\n")
	for index, routine := range routines {
		fmt.Fprintf(&out, "\nuint32_t twin_%d(uint32_t, uint32_t, uint32_t, uint32_t) __asm__(%s);\n", index, cStringLiteral(prefix+routine.name))
		fmt.Fprintf(&out, "static const uint32_t words_%d[] = {", index)
		for offset := 0; offset+4 <= len(routine.text); offset += 4 {
			separator := " "
			if offset%32 == 0 {
				separator = "\n    "
			}
			fmt.Fprintf(&out, "%s0x%08x,", separator, binary.LittleEndian.Uint32(routine.text[offset:]))
		}
		fmt.Fprintf(&out, "\n};\nstatic uint32_t hits_%d[%d];\n", index, len(routine.text)/4)
	}
	fmt.Fprintf(&out, "\nstatic routine_t routines[%d] = {\n", len(routines))
	for index, routine := range routines {
		fmt.Fprintf(&out, "    {%s, twin_%d, 0x%08x, %d, words_%d, hits_%d},\n",
			cStringLiteral(routine.name), index, routine.addr, len(routine.text)/4, index, index)
	}
	out.WriteString("};\n")
	return out.Bytes()
}

// gteOperations is the source of the GTE operations' functions, which the
// PS1's compiler and the port's both build. The test places the PS1's at
// gteOperationsAddr: they hold no address, so any does.
const (
	gteOperations     = "src/port/test/gte_operations.c"
	gteOperationsAddr = 0x80100000
)

// portGTEOperations compiles gteOperations with the PS1's compiler and
// returns its functions.
func (p project) portGTEOperations() ([]portRoutine, error) {
	profile, _ := compilerProfileNamed(defaultProfile)
	path, err := p.compileHistoricalObject(filepath.Join(p.root, gteOperations), filepath.Join(p.workDir("twins"), "gte_operations"), profile)
	if err != nil {
		return nil, err
	}
	file, err := elf.Open(path)
	if err != nil {
		return nil, err
	}
	defer file.Close()
	if file.Section(".rel.text") != nil {
		return nil, fmt.Errorf("%s: a function uses an address", gteOperations)
	}
	symbols, err := file.Symbols()
	if err != nil {
		return nil, err
	}
	text, err := file.Section(".text").Data()
	if err != nil {
		return nil, err
	}
	var operations []portRoutine
	for _, symbol := range symbols {
		if elf.ST_TYPE(symbol.Info) == elf.STT_FUNC {
			operations = append(operations, portRoutine{symbol.Name, gteOperationsAddr + uint32(symbol.Value), text[symbol.Value : symbol.Value+symbol.Size]})
		}
	}
	if len(operations) == 0 {
		return nil, fmt.Errorf("%s: no function", gteOperations)
	}
	return operations, nil
}

// testPortTwins builds the PS1's routine of each twin link has and of each
// GTE operation, builds the test that runs each beside the port's code in
// dir and runs it where the host runs target's programs.
func (p project) testPortTwins(config *projectConfig, dir, target string, link *portLink, jobs int) error {
	resolver := newSymbolResolver(config)
	routines := make([]portRoutine, 0, len(link.twins))
	for _, twin := range link.twins {
		sections, err := p.compileFunction(resolver, twin.module, twin.f, filepath.Join(p.workDir("twins"), twin.module.ID))
		if err != nil {
			return fmt.Errorf("%s %s: %w", twin.module.ID, twin.f.Name, err)
		}
		text := sections[".text"]
		if len(text) != twin.f.Size || shortHash(text) != twin.f.Hash {
			return fmt.Errorf("%s %s does not build to the original routine: make check MODULE=%s", twin.module.ID, twin.f.Name, twin.module.ID)
		}
		routines = append(routines, portRoutine{twin.native, twin.f.Addr, text})
	}
	operations, err := p.portGTEOperations()
	if err != nil {
		return fmt.Errorf("port %s: the GTE operations: %w", target, err)
	}
	routines = append(routines, operations...)
	if err := writeFileIfChanged(filepath.Join(dir, "test", "twin_code.h"), portTwinCode(link.prefix, routines)); err != nil {
		return err
	}
	if failed, err := p.runPortBuild(dir, "twin_test.log", jobs, "fft_twin_test"); err != nil || len(failed) > 0 {
		return fmt.Errorf("port %s: the twin test does not build (%s): %v", target, p.relative(filepath.Join(dir, "twin_test.log")), err)
	}
	program := filepath.Join(dir, "fft_twin_test")
	if !portRunsHere(target) {
		fmt.Printf("port %s: twin test built over %d routines and %d GTE operations (%s.exe), to run on its system\n", target, len(link.twins), len(operations), p.relative(program))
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
