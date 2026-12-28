// port_memory.go reads the disassembly of the game's code: it tests the
// port's fault handler (src/port/memory.c) over it and checks that no
// division in it is the CPU's own (src/port/divide.h). The handler does a faulting instruction again on the PS1's
// RAM, so its test runs one instruction of each form of memory access the
// game's objects hold: make build EDITION=port writes them to
// build/<edition>/<target>/test/memory_forms.h, builds the test program
// (src/port/test/memory_test.c) and runs it where the host runs the
// target's programs.
package main

import (
	"bytes"
	"errors"
	"fmt"
	"os"
	"os/exec"
	"path/filepath"
	"regexp"
	"runtime"
	"sort"
	"strconv"
	"strings"
	"sync"
)

// portMemoryForm is one form of memory access in the game's code: the first
// instruction of its mnemonic and operand shape whose memory operand has a
// register. base is -1 for an index alone.
type portMemoryForm struct {
	bytes              []byte
	base, index, scale int
	disp               int32
	text               string
}

var (
	// An instruction of objdump -d --insn-width=16: its bytes, mnemonic and
	// operands.
	portInstructionLine = regexp.MustCompile(`^\s+[0-9a-f]+:\t((?:[0-9a-f]{2} )+)\s*\t(\S+)\s*(.*)$`)
	portFunctionLine    = regexp.MustCompile(`^[0-9a-f]+ <(.+)>:$`)
	portDivisionName    = regexp.MustCompile(`^i?div[bwlq]?$`)
	portMemoryOperand   = regexp.MustCompile(`(-?0x[0-9a-f]+)?\((?:%(\w+))?(?:,%(\w+)(?:,(\d))?)?\)`)
	portSymbolNote      = regexp.MustCompile(`\s*<[^>]*>`)
	portRegisterName    = regexp.MustCompile(`%[a-z]+[0-9]*[a-z]*`)
	portWideRegister    = regexp.MustCompile(`^%r([0-9]*)([a-z]*)$`)
	portNumber          = regexp.MustCompile(`-?0x[0-9a-f]+|\b\d+\b`)
	portRegisters       = portRegisterNumbers()
)

// portRegisterNumbers numbers the registers an address takes as x86 encodes
// them: eax to edi, and on x86-64 rax to rdi and r8 to r15 with their low
// halves r8d to r15d.
func portRegisterNumbers() map[string]int {
	numbers := map[string]int{}
	for number, name := range []string{"ax", "cx", "dx", "bx", "sp", "bp", "si", "di"} {
		numbers["e"+name], numbers["r"+name] = number, number
	}
	for number := 8; number < 16; number++ {
		numbers[fmt.Sprintf("r%d", number)], numbers[fmt.Sprintf("r%dd", number)] = number, number
	}
	return numbers
}

// portRegisterClass is what a form's shape says of a register: R for one of
// 32-bit x86's, and on x86-64 Q for a whole one, whose address needs no
// prefix, with X for r8 to r15, which take the REX prefix's bits.
func portRegisterClass(name string) string {
	match := portWideRegister.FindStringSubmatch(name)
	switch {
	case match == nil:
		return "R"
	case match[1] == "":
		return "Q"
	case match[2] == "":
		return "QX"
	}
	return "RX"
}

// portMemoryForms returns the forms of memory access in a disassembly, in
// the order it shows them. A displacement a relocation completes (a global's
// address, past which an index can reach a mirror) keeps the object's
// addend. It leaves out what the handler never meets or meets otherwise: an
// address through the stack pointer, through no register or relative to the
// instruction (a global), lea and the nops (no access), control transfers (a
// call through memory is the test's own case) and the string instructions
// (also its own).
func portMemoryForms(disassembly []byte) ([]portMemoryForm, error) {
	seen := map[string]bool{}
	var forms []portMemoryForm
	for _, line := range strings.Split(string(disassembly), "\n") {
		match := portInstructionLine.FindStringSubmatch(line)
		if match == nil {
			continue
		}
		mnemonic := match[2]
		operands := strings.TrimSpace(portSymbolNote.ReplaceAllString(match[3], ""))
		if mnemonic == "lea" || !strings.Contains(operands, "(") ||
			strings.HasPrefix(mnemonic, "nop") || strings.Contains(operands, "nop") || strings.HasPrefix(mnemonic, "j") ||
			strings.HasPrefix(mnemonic, "call") || strings.HasPrefix(mnemonic, "rep") || mnemonic == "lock" ||
			strings.Contains(operands, "%ds:(") || strings.Contains(operands, "%es:(") {
			continue
		}
		operand := portMemoryOperand.FindStringSubmatch(operands)
		if operand == nil || operand[2] == "esp" || operand[2] == "rsp" || operand[2] == "rip" || operand[2] == "" && operand[3] == "" {
			continue
		}
		for _, name := range operand[2:4] {
			if _, ok := portRegisters[name]; name != "" && !ok {
				return nil, fmt.Errorf("%q: an address through %%%s", line, name)
			}
		}
		shape := mnemonic + " " + portNumber.ReplaceAllString(portRegisterName.ReplaceAllStringFunc(operands, portRegisterClass), "N")
		if seen[shape] {
			continue
		}
		seen[shape] = true
		form := portMemoryForm{base: -1, index: -1, scale: 1, text: mnemonic + " " + operands}
		if operand[2] != "" {
			form.base = portRegisters[operand[2]]
		}
		for _, field := range strings.Fields(match[1]) {
			value, err := strconv.ParseUint(field, 16, 8)
			if err != nil {
				return nil, fmt.Errorf("%q: %w", line, err)
			}
			form.bytes = append(form.bytes, byte(value))
		}
		if operand[1] != "" {
			disp, err := strconv.ParseInt(operand[1], 0, 32)
			if err != nil {
				return nil, fmt.Errorf("%q: %w", line, err)
			}
			form.disp = int32(disp)
		}
		if operand[3] != "" {
			form.index = portRegisters[operand[3]]
		}
		if operand[4] != "" {
			form.scale, _ = strconv.Atoi(operand[4])
		}
		forms = append(forms, form)
	}
	return forms, nil
}

// portCPUDivisions returns the divisions a disassembly leaves to the CPU,
// each with its function. The game's objects hold none: src/port/divide.h
// makes each a call that gives the R3000's result.
func portCPUDivisions(disassembly []byte) []string {
	var divisions []string
	function := ""
	for _, line := range strings.Split(string(disassembly), "\n") {
		if match := portFunctionLine.FindStringSubmatch(line); match != nil {
			function = match[1]
			continue
		}
		match := portInstructionLine.FindStringSubmatch(line)
		if match != nil && portDivisionName.MatchString(match[2]) {
			divisions = append(divisions, fmt.Sprintf("%s: %s", function, strings.TrimSpace(match[2]+" "+match[3])))
		}
	}
	return divisions
}

// portMemoryFormsHeader is memory_forms.h: one initializer per form.
func portMemoryFormsHeader(target string, forms []portMemoryForm) []byte {
	var out bytes.Buffer
	fmt.Fprintf(&out, "/* Written by make build EDITION=port from the game's objects for %s: the\n", target)
	out.WriteString(" * forms of memory access src/port/test/memory_test.c runs. */\n")
	for _, form := range forms {
		values := make([]string, len(form.bytes))
		for index, value := range form.bytes {
			values[index] = fmt.Sprintf("0x%02x", value)
		}
		fmt.Fprintf(&out, "{%d, {%s}, %d, %d, %d, %d, %s},\n", len(form.bytes), strings.Join(values, ", "),
			form.base, form.index, form.scale, form.disp, strconv.Quote(form.text))
	}
	return out.Bytes()
}

// disassemblePortObjects returns objdump's disassembly of objects in their
// order, running jobs at a time.
func disassemblePortObjects(objdump string, objects []string, jobs int) ([]byte, error) {
	const batch = 200
	parts := make([][]byte, (len(objects)+batch-1)/batch)
	errs := make([]error, len(parts))
	work := make(chan int)
	var wait sync.WaitGroup
	for worker := 0; worker < max(jobs, 1); worker++ {
		wait.Add(1)
		go func() {
			defer wait.Done()
			for index := range work {
				end := min((index+1)*batch, len(objects))
				arguments := append([]string{"-d", "--insn-width=16"}, objects[index*batch:end]...)
				var stderr bytes.Buffer
				command := exec.Command(objdump, arguments...)
				command.Stderr = &stderr
				parts[index], errs[index] = command.Output()
				if errs[index] != nil {
					errs[index] = fmt.Errorf("%s: %w: %s", objdump, errs[index], strings.TrimSpace(stderr.String()))
				}
			}
		}()
	}
	for index := range parts {
		work <- index
	}
	close(work)
	wait.Wait()
	if err := errors.Join(errs...); err != nil {
		return nil, err
	}
	return bytes.Join(parts, nil), nil
}

// portRunsHere reports whether the host runs target's programs: the image
// runs Linux on x86 (its 32-bit libraries included); a Windows program
// runs on Windows.
func portRunsHere(target string) bool {
	if runtime.GOOS != "linux" {
		return false
	}
	return target == "linux32" && (runtime.GOARCH == "amd64" || runtime.GOARCH == "386") ||
		target == "linux64" && runtime.GOARCH == "amd64"
}

// portGameObjects is where CMake writes the objects of the game's code, the
// target fft's, and portOriginalObjects those of the sources an option
// changes as the original game has them, the target fft_original's.
const (
	portGameObjects     = "CMakeFiles/fft.dir/"
	portOriginalObjects = "CMakeFiles/fft_original.dir/"
)

// testPortMemory writes the forms of memory access in the game's objects of
// dir, in which no division may be the CPU's own (portCPUDivisions), builds
// the test of the fault handler and runs it where the host runs target's
// programs: once over every form, which must all agree with the
// CPU, once with a fault outside the game's code, once with a jump into the
// PS1's RAM and once with a thread past the end of its stack, each of which
// must stop the program with status 3.
func (p project) testPortMemory(dir, target string, jobs int) error {
	objectSources, err := p.portObjectSources(dir)
	if err != nil {
		return err
	}
	var objects []string
	for object := range objectSources {
		if strings.HasPrefix(object, portGameObjects) || strings.HasPrefix(object, portOriginalObjects) {
			objects = append(objects, filepath.Join(dir, object))
		}
	}
	sort.Strings(objects)
	objdump, err := cmakeCacheValue(dir, "CMAKE_OBJDUMP")
	if err != nil {
		return err
	}
	disassembly, err := disassemblePortObjects(objdump, objects, jobs)
	if err != nil {
		return err
	}
	if divisions := portCPUDivisions(disassembly); len(divisions) > 0 {
		return fmt.Errorf("port %s: divisions of the game's code that src/port/divide.h does not take, so the CPU would trap by zero:\n  %s",
			target, strings.Join(divisions, "\n  "))
	}
	forms, err := portMemoryForms(disassembly)
	if err != nil {
		return err
	}
	if len(forms) == 0 {
		return fmt.Errorf("port %s: no form of memory access in the %d objects of the game's code", target, len(objects))
	}
	if err := writeFileIfChanged(filepath.Join(dir, "test", "memory_forms.h"), portMemoryFormsHeader(target, forms)); err != nil {
		return err
	}
	if failed, err := p.runPortBuild(dir, "memory_test.log", jobs, "fft_memory_test"); err != nil || len(failed) > 0 {
		return fmt.Errorf("port %s: the memory test does not build (%s): %v", target, p.relative(filepath.Join(dir, "memory_test.log")), err)
	}
	program := filepath.Join(dir, "fft_memory_test")
	if !portRunsHere(target) {
		fmt.Printf("port %s: memory test built over %d forms of memory access in the game's code (%s.exe), to run on its system\n",
			target, len(forms), p.relative(program))
		return nil
	}
	output, err := exec.Command(program).CombinedOutput()
	if writeErr := os.WriteFile(program+".out", output, 0o644); writeErr != nil {
		return writeErr
	}
	summary := ""
	for _, line := range strings.Split(string(output), "\n") {
		if strings.HasPrefix(line, "memory test: ") {
			summary = strings.TrimPrefix(line, "memory test: ")
		}
	}
	if err != nil || summary == "" {
		return fmt.Errorf("port %s: the memory test failed (%s): %v", target, p.relative(program+".out"), err)
	}
	for _, stop := range []struct{ argument, says, what string }{
		{"outside", "port: a memory fault at ", "a fault outside the game's code"},
		{"ram", "port: a jump into the PS1's RAM", "a jump into the PS1's RAM"},
		{"stack", "port: an access past the end of a stack of the game's code", "a thread past the end of its stack"},
	} {
		output, err = exec.Command(program, stop.argument).CombinedOutput()
		var exit *exec.ExitError
		if !errors.As(err, &exit) || exit.ExitCode() != 3 || !bytes.Contains(output, []byte(stop.says)) {
			return fmt.Errorf("port %s: %s did not stop the memory test with status 3: %v\n%s", target, stop.what, err, output)
		}
	}
	fmt.Printf("port %s: memory test: %s; a fault outside the game's code, a jump into the PS1's RAM and a thread past the end of its stack stop it\n", target, summary)
	return nil
}
