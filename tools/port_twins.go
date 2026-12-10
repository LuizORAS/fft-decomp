// port_twins.go tests the C twin of each routine in assembly, which only the
// port compiles, against the routine: make build EDITION=port assembles each
// routine at its PS1 address, as make check does, and writes its words to
// build/<edition>/<target>/test/twin_code.h, links the test program
// (src/port/test/twin_test.c), which runs them through an interpreter of the
// R3000 beside the twins' copies, and runs it where the host runs the
// target's programs.
package main

import (
	"bytes"
	"encoding/binary"
	"fmt"
	"os"
	"os/exec"
	"path/filepath"
	"strings"
)

// portTwin is a routine in assembly whose C twin the port compiles: its row,
// the twin's name in the port and its copy's object.
type portTwin struct {
	module *moduleSpec
	f      *functionSpec
	native string
	object string
}

// portTwinCode is twin_code.h: for each twin, its routine's words, text's
// parts, and one entry of the table routines, under its name in the port.
func portTwinCode(prefix string, twins []portTwin, text [][]byte) []byte {
	var out bytes.Buffer
	out.WriteString("/* Written by make build EDITION=port from the routines in assembly: each one's\n" +
		" * words at its PS1 address and its C twin, which src/port/test/twin_test.c\n" +
		" * compares. */\n")
	for index, twin := range twins {
		fmt.Fprintf(&out, "\nuint32_t twin_%d(uint32_t, uint32_t, uint32_t, uint32_t) __asm__(%s);\n", index, cStringLiteral(prefix+twin.native))
		fmt.Fprintf(&out, "static const uint32_t words_%d[] = {", index)
		for offset := 0; offset+4 <= len(text[index]); offset += 4 {
			separator := " "
			if offset%32 == 0 {
				separator = "\n    "
			}
			fmt.Fprintf(&out, "%s0x%08x,", separator, binary.LittleEndian.Uint32(text[index][offset:]))
		}
		fmt.Fprintf(&out, "\n};\nstatic uint32_t hits_%d[%d];\n", index, len(text[index])/4)
	}
	fmt.Fprintf(&out, "\nstatic routine_t routines[%d] = {\n", len(twins))
	for index, twin := range twins {
		fmt.Fprintf(&out, "    {%s, twin_%d, 0x%08x, %d, words_%d, hits_%d},\n",
			cStringLiteral(twin.native), index, twin.f.Addr, len(text[index])/4, index, index)
	}
	out.WriteString("};\n")
	return out.Bytes()
}

// testPortTwins assembles the routine of each twin link has, builds the test
// that runs both in dir and runs it where the host runs target's programs.
func (p project) testPortTwins(config *projectConfig, dir, target string, link *portLink, jobs int) error {
	resolver := newSymbolResolver(config)
	text := make([][]byte, len(link.twins))
	for index, twin := range link.twins {
		sections, err := p.compileFunction(resolver, twin.module, twin.f, filepath.Join(p.workDir("twins"), twin.module.ID))
		if err != nil {
			return fmt.Errorf("%s %s: %w", twin.module.ID, twin.f.Name, err)
		}
		text[index] = sections[".text"]
		if len(text[index]) != twin.f.Size || shortHash(text[index]) != twin.f.Hash {
			return fmt.Errorf("%s %s does not assemble to the original routine: make check MODULE=%s", twin.module.ID, twin.f.Name, twin.module.ID)
		}
	}
	if err := writeFileIfChanged(filepath.Join(dir, "test", "twin_code.h"), portTwinCode(link.prefix, link.twins, text)); err != nil {
		return err
	}
	if failed, err := p.runPortBuild(dir, "twin_test.log", jobs, "fft_twin_test"); err != nil || len(failed) > 0 {
		return fmt.Errorf("port %s: the twin test does not build (%s): %v", target, p.relative(filepath.Join(dir, "twin_test.log")), err)
	}
	program := filepath.Join(dir, "fft_twin_test")
	if !portRunsHere(target) {
		fmt.Printf("port %s: twin test built over %d routines in assembly (%s.exe), to run on its system\n", target, len(link.twins), p.relative(program))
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
