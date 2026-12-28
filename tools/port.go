// port.go builds the native port, an edition that builds the option PORT:
// the game's C sources, which target/ lists, compiled with the CMake project
// in src/port for each port target into build/<edition>/<target>, with PSY-Z
// and SDL3 from the submodule external/psyz. target/port.yaml lists the
// sources the port cannot compile yet, each with the reason; the build fails
// on any other source that does not compile and on a listed one that does.
// Then each function row whose C it compiles gets its own copy of its
// source's object, with its names bound (port_link.go), the fault handler of
// the PS1's memory is tested over the game's code (port_memory.go), the
// port's C of what the game has in assembly against the PS1's words
// (port_twins.go), and the loader of the player's disc over a synthetic disc
// and the player's, when it is there (port_loader.go).
package main

import (
	"bufio"
	"bytes"
	"encoding/json"
	"fmt"
	"io/fs"
	"os"
	"os/exec"
	"path/filepath"
	"slices"
	"sort"
	"strconv"
	"strings"

	"gopkg.in/yaml.v3"
)

const (
	portPath = modulesConfigDir + "/port.yaml"
	// portCMakeDir is the port's CMake project, with a toolchain file per
	// target in its cmake/.
	portCMakeDir = "src/port"
	// psyqLibraryDir holds the Psy-Q libraries. PSY-Z gives the port their
	// interface, and the port compiles only those portPsyqSources names.
	psyqLibraryDir = "src/lib/psyq/"
	psyzCMakeFile  = "external/psyz/psyz/CMakeLists.txt"
	sdlCMakeFile   = "external/psyz/external/SDL/CMakeLists.txt"
)

// portPsyqSources are the sources of the Psy-Q libraries (psyqLibraryDir) that
// the port compiles, our byte-exact C, where PSY-Z's would do otherwise: the
// functions that compute or fill memory, whose state lies in the PS1's RAM at
// its addresses, as the game's code expects, and that reach the hardware
// through PSY-Z's functions. PSY-Z gives the rest: what works the hardware,
// the BIOS or the system. A path that ends in / is a whole library.
var portPsyqSources = []string{
	// LIBGS whole: its state, and the primitives it links into the game's
	// lists, lie in the PS1's RAM; it draws through PSY-Z's LIBGPU.
	"libgs/",
	// LIBGPU's primitives, filled as the game's version of the library fills
	// them (PSY-Z's SetDrawMove takes other arguments).
	"libgpu/AddPrim.c", "libgpu/AddPrims.c", "libgpu/GetClut.c", "libgpu/GetTPage.c", "libgpu/SetBlockFill.c", "libgpu/SetDefDispEnv.c",
	"libgpu/SetDrawMove.c", "libgpu/SetLineF2.c", "libgpu/SetLineF3.c", "libgpu/SetLineF4.c", "libgpu/SetLineG2.c",
	"libgpu/SetLineG3.c", "libgpu/SetLineG4.c", "libgpu/SetPolyF3.c", "libgpu/SetPolyF4.c", "libgpu/SetPolyFT3.c",
	"libgpu/SetPolyFT4.c", "libgpu/SetPolyG3.c", "libgpu/SetPolyG4.c", "libgpu/SetPolyGT3.c", "libgpu/SetPolyGT4.c",
	"libgpu/SetSemiTrans.c", "libgpu/SetShadeTex.c", "libgpu/SetSprt.c", "libgpu/SetSprt16.c", "libgpu/SetSprt8.c",
	"libgpu/SetTile.c", "libgpu/SetTile1.c", "libgpu/SetTile16.c", "libgpu/SetTile8.c",
	// The debug font: its state and the sprites FntFlush links into a list
	// lie in the PS1's RAM, and FntLoad reads the CLUT row
	// main_gfx_load_efc_fnt writes into its code (QUIRKS.md).
	"libgpu/FntFlush.c", "libgpu/FntLoad.c", "libgpu/FntOpen.c", "libgpu/FntPrint.c", "libgpu/SetDumpFnt.c",
	// LIBCD's stream: its ring and state lie in the PS1's RAM, where OPEN's
	// movie player reads them too (g_psyq_cd_stream_interrupt_pending); it
	// takes each sector from PSY-Z's drive (CdReady, CdGetSector), and its
	// port forms ask PSY-Z's DMA controller for the rest.
	"libcd/CdRead2.c", "libcd/StCdInterrupt.c", "libcd/StClearRing.c", "libcd/StFreeRing.c", "libcd/StGetBackloc.c",
	"libcd/StGetNext.c", "libcd/StRingStatus.c", "libcd/StSetMask.c", "libcd/StSetRing.c", "libcd/StSetStream.c",
	"libcd/StUnSetRing.c", "libcd/data_ready_callback.c", "libcd/dma_execute.c", "libcd/init_ring_status.c",
	"libcd/mem2mem.c", "libcd/psyq_cd_stream_ready_callback.c",
	// LIBGTE: every function the game calls, and what those call, on the
	// PS1's tables and matrix stack, each GTE command on PSY-Z's GTE.
	// VectorNormal's port form does its worker's work, as the worker
	// (psyq_gte_normalize_register_vector) takes and gives its vector in
	// registers C has not.
	"libgte/ApplyMatrixLV.c", "libgte/InitGeom.c", "libgte/Lzc.c", "libgte/MulMatrix.c", "libgte/MulMatrix0.c",
	"libgte/MulMatrix2.c", "libgte/NormalClip.c", "libgte/PopMatrix.c", "libgte/PushMatrix.c",
	"libgte/ReadGeomScreen.c", "libgte/RotMatrix.c", "libgte/RotTrans.c", "libgte/RotTransPers.c",
	"libgte/RotTransPers3.c", "libgte/RotTransPers4.c", "libgte/RotTransSV.c", "libgte/ScaleMatrix.c",
	"libgte/ScaleMatrixL.c", "libgte/SetBackColor.c", "libgte/SetColorMatrix.c", "libgte/SetFarColor.c",
	"libgte/SetGeomOffset.c", "libgte/SetGeomScreen.c", "libgte/SetLightMatrix.c", "libgte/SetRotMatrix.c",
	"libgte/SetTransMatrix.c", "libgte/SquareRoot0.c", "libgte/SquareRoot12.c", "libgte/TransMatrix.c",
	"libgte/VectorNormal.c", "libgte/csqrt.c", "libgte/psyq_gte_csqrt_kernel.c", "libgte/ratan2.c", "libgte/rcos.c",
	"libgte/rsin.c", "libgte/sin_1.c",
	// The C library's copies, which the system's lacks on Windows.
	"libapi/bcopy.c", "libapi/bzero.c",
}

// portCompilesPsyq reports whether the port compiles source, a Psy-Q
// library's (portPsyqSources).
func portCompilesPsyq(source string) bool {
	rest, ok := strings.CutPrefix(source, psyqLibraryDir)
	if !ok {
		return false
	}
	for _, compiled := range portPsyqSources {
		if rest == compiled || strings.HasSuffix(compiled, "/") && strings.HasPrefix(rest, compiled) {
			return true
		}
	}
	return false
}

// skipPortPlatform answers a walk of the sources for src/port/, the port's
// own platform code, which only its CMake project compiles: the checks of
// the game's C skip it.
func skipPortPlatform(root, path string, entry fs.DirEntry) error {
	if entry.IsDir() {
		if relative, err := filepath.Rel(root, path); err == nil && filepath.ToSlash(relative) == portCMakeDir {
			return filepath.SkipDir
		}
	}
	return nil
}

// portTargets are the machines the port builds for: Linux and Windows, each on
// 32-bit x86 and on x86-64.
var portTargets = []string{"linux32", "linux64", "win32", "win64"}

// portTargetWide reports whether target's programs are 64-bit: PSY-Z and the
// platform layer have 8-byte pointers there, and the game's code 4-byte ones.
func portTargetWide(target string) bool {
	return strings.HasSuffix(target, "64")
}

// portDefaultTarget is the target whose program make port-route and make
// port-replay run when none is named.
const portDefaultTarget = "linux32"

// portFile is target/port.yaml.
type portFile struct {
	Comment string
	Pending []portPending
}

// portPending is a source the port cannot compile yet, and why.
type portPending struct {
	Source string `yaml:"source"`
	Why    string `yaml:"why"`
}

type portYAML struct {
	Pending []portPending `yaml:"pending"`
}

func parsePort(data []byte) (*portFile, error) {
	decoder := yaml.NewDecoder(bytes.NewReader(data))
	decoder.KnownFields(true)
	var file portYAML
	if err := decoder.Decode(&file); err != nil {
		return nil, err
	}
	return &portFile{Comment: leadingComment(data), Pending: file.Pending}, nil
}

// renderPort writes the canonical form: the pending sources by path, one
// flow mapping per line.
func renderPort(port *portFile) []byte {
	pending := slices.Clone(port.Pending)
	sort.SliceStable(pending, func(i, j int) bool { return pending[i].Source < pending[j].Source })
	var out bytes.Buffer
	if port.Comment != "" {
		out.WriteString(port.Comment + "\n")
	}
	if len(pending) == 0 {
		out.WriteString("pending: []\n")
		return out.Bytes()
	}
	out.WriteString("pending:\n")
	for _, item := range pending {
		fmt.Fprintf(&out, "  - {source: %s, why: %s}\n", yamlText(item.Source), yamlText(item.Why))
	}
	return out.Bytes()
}

// buildsPort reports whether an edition builds PORT.
func (config *projectConfig) buildsPort() bool {
	if config.Editions == nil {
		return false
	}
	for _, edition := range config.Editions.Editions {
		if slices.Contains(edition.Options, portOption) {
			return true
		}
	}
	return false
}

// portEdition returns the edition name when it builds PORT, and nil
// otherwise.
func (config *projectConfig) portEdition(name string) *buildEdition {
	if config.Editions == nil || name == "" {
		return nil
	}
	edition := config.Editions.edition(name)
	if edition == nil || !slices.Contains(edition.Options, portOption) {
		return nil
	}
	return edition
}

// portSourceOf is the C source the port compiles for a function: its own, or
// its C twin when it is a routine in assembly; "" when the port compiles
// none, for a Psy-Q library's that PSY-Z gives (portPsyqSources) and for a
// routine without its twin yet.
func (m *moduleSpec) portSourceOf(f *functionSpec) string {
	source := m.sourceOf(f)
	switch {
	case strings.HasPrefix(source, psyqLibraryDir) && !portCompilesPsyq(source):
		return ""
	case f.Asm != "":
		return f.Twin
	case filepath.Ext(source) != ".c":
		return ""
	}
	return source
}

// portSources are the C sources the port compiles, sorted: the one of every
// function in every module (portSourceOf), once.
func (config *projectConfig) portSources() []string {
	seen := map[string]bool{}
	var sources []string
	for _, m := range config.Modules {
		for index := range m.Functions {
			f := &m.Functions[index]
			source := m.portSourceOf(f)
			if source == "" || seen[source] {
				continue
			}
			seen[source] = true
			sources = append(sources, source)
		}
	}
	sort.Strings(sources)
	return sources
}

// validatePortPsyqSources checks, when an edition builds PORT over a
// configuration that holds the Psy-Q libraries, that each of portPsyqSources
// is a function's C source, or a library's directory that holds one.
func validatePortPsyqSources(config *projectConfig, fail func(string, ...any)) {
	libraries := false
	found := map[string]bool{}
	for _, m := range config.Modules {
		for index := range m.Functions {
			source := m.sourceOf(&m.Functions[index])
			if !strings.HasPrefix(source, psyqLibraryDir) || filepath.Ext(source) != ".c" {
				continue
			}
			libraries = true
			rest := strings.TrimPrefix(source, psyqLibraryDir)
			for _, compiled := range portPsyqSources {
				found[compiled] = found[compiled] || rest == compiled || strings.HasSuffix(compiled, "/") && strings.HasPrefix(rest, compiled)
			}
		}
	}
	if !libraries || !config.buildsPort() {
		return
	}
	for _, compiled := range portPsyqSources {
		if !found[compiled] {
			fail("tools/port.go: portPsyqSources names %s%s, which is no function's C source", psyqLibraryDir, compiled)
		}
	}
}

// validatePort checks target/port.yaml: that an edition builds PORT, and
// that each source it lists is one the port compiles, listed once, with the
// reason.
func validatePort(config *projectConfig, fail func(string, ...any)) {
	if config.Port == nil {
		return
	}
	if !config.buildsPort() {
		fail("%s lists sources, but no edition of %s builds %s", portPath, editionsPath, portOption)
	}
	sources := map[string]bool{}
	for _, source := range config.portSources() {
		sources[source] = true
	}
	seen := map[string]bool{}
	for _, item := range config.Port.Pending {
		where := portPath + ": " + item.Source
		switch {
		case !sources[item.Source]:
			fail("%s is no source the port compiles: a function's C source, outside the libraries of %s save portPsyqSources", where, psyqLibraryDir)
		case seen[item.Source]:
			fail("%s appears twice", where)
		case strings.TrimSpace(item.Why) == "":
			fail("%s does not say why", where)
		}
		seen[item.Source] = true
	}
}

// portChangedSources are those of sources, the ones the port compiles, that a
// function row with a change names: the port compiles each a second time as
// the original game has it, with PORT alone, and picks at run time which of a
// row's two versions runs (bindPort).
func (config *projectConfig) portChangedSources(sources []string) []string {
	changed := map[string]bool{}
	for _, m := range config.Modules {
		for index := range m.Functions {
			if f := &m.Functions[index]; len(f.Change) > 0 {
				changed[m.portSourceOf(f)] = true
			}
		}
	}
	return slices.DeleteFunc(slices.Clone(sources), func(source string) bool { return !changed[source] })
}

// portSourcesCMake is build/<edition>/sources.cmake, which the port's CMake
// project includes: the edition's options, the sources it compiles, those of
// them it also compiles as the original game has them (portChangedSources) and
// the ones target/port.yaml lists, as paths from the repository root, and the
// loader's table and the switches beside it.
func portSourcesCMake(edition *buildEdition, compiled, changed, pending []string) []byte {
	var out bytes.Buffer
	fmt.Fprintf(&out, "# Written by make build EDITION=%s from target/.\n", edition.Name)
	fmt.Fprintf(&out, "set(FFT_PORT_OPTIONS %s)\n", strings.Join(edition.Options, " "))
	fmt.Fprintf(&out, "set(FFT_PORT_LOADER_TABLE ${CMAKE_CURRENT_LIST_DIR}/%s)\n", portLoaderTableName)
	fmt.Fprintf(&out, "set(FFT_PORT_SWITCHES ${CMAKE_CURRENT_LIST_DIR}/%s)\n", portSwitchesName)
	for _, list := range []struct {
		name    string
		sources []string
	}{{"FFT_PORT_SOURCES", compiled}, {"FFT_PORT_CHANGED_SOURCES", changed}, {"FFT_PORT_PENDING", pending}} {
		fmt.Fprintf(&out, "set(%s", list.name)
		for _, source := range list.sources {
			fmt.Fprintf(&out, "\n    %s", source)
		}
		out.WriteString(")\n")
	}
	return out.Bytes()
}

// portTargetSelection is make build's PORT_TARGET: the port targets it
// names, in portTargets' order, or every one when it names none.
func portTargetSelection(selection string) ([]string, error) {
	names := strings.Fields(selection)
	if len(names) == 0 {
		return portTargets, nil
	}
	for _, name := range names {
		if !slices.Contains(portTargets, name) {
			return nil, fmt.Errorf("unknown port target %s: the port builds %s", name, strings.Join(portTargets, ", "))
		}
	}
	var targets []string
	for _, target := range portTargets {
		if slices.Contains(names, target) {
			targets = append(targets, target)
		}
	}
	return targets, nil
}

// buildPort is make build with an edition that builds PORT: the C sources
// compiled for each of targets in build/<edition>/<target>, with PSY-Z and
// SDL3, then the layouts of the types the game's code and PSY-Z both define
// (checkPortABI), then each source target/port.yaml lists built apart, which
// must still fail, then the copy of its object each compiled function row gets,
// two for a row an option changes, with its names bound (bindPort), the program that links them
// (checkPortProgram), whose calls to PSY-Z must pass what it takes
// (checkPortPsyzFunctions), and the tests of the fault handler (testPortMemory),
// of the port's C of the game's assembly (testPortTwins), of the loader
// (testPortLoader) and of the program (testPortProgram).
func (p project) buildPort(config *projectConfig, edition *buildEdition, targets []string) error {
	for _, file := range []string{psyzCMakeFile, sdlCMakeFile} {
		if _, err := os.Stat(filepath.Join(p.root, file)); err != nil {
			return fmt.Errorf("%s is missing: the port builds PSY-Z from the submodule external/psyz and its own submodule external/SDL, which make build EDITION=%s fetches", file, edition.Name)
		}
	}
	if _, err := exec.LookPath("cmake"); err != nil {
		return fmt.Errorf("no cmake: the port builds in the Dockerfile's port stage, which make build EDITION=%s uses", edition.Name)
	}
	listed := map[string]bool{}
	if config.Port != nil {
		for _, item := range config.Port.Pending {
			listed[item.Source] = true
		}
	}
	var compiled, pending []string
	for _, source := range config.portSources() {
		if listed[source] {
			pending = append(pending, source)
		} else {
			compiled = append(compiled, source)
		}
	}
	changed := config.portChangedSources(compiled)
	out := filepath.Join(p.root, "build", edition.Name)
	sourcesFile := filepath.Join(out, "sources.cmake")
	if err := writeFileIfChanged(sourcesFile, portSourcesCMake(edition, compiled, changed, pending)); err != nil {
		return err
	}
	table, counts, err := portLoaderTable(config, edition)
	if err != nil {
		return err
	}
	if err := writeFileIfChanged(filepath.Join(out, portLoaderTableName), table); err != nil {
		return err
	}
	switches, err := portSwitchesTable(config, edition)
	if err != nil {
		return err
	}
	if err := writeFileIfChanged(filepath.Join(out, portSwitchesName), switches); err != nil {
		return err
	}
	jobs, err := toolJobs()
	if err != nil {
		return err
	}
	fmt.Printf("port: %d C sources, %d of them listed in %s; %d that an option changes compile a second time, as the original game has them\n",
		len(compiled)+len(pending), len(pending), portPath, len(changed))
	fmt.Printf("port: the loader's table (%s): %d modules, %d function rows, %d function words (%d more in Psy-Q's own tables, which PSY-Z replaces), %d data edits of %s, %d disc files\n",
		p.relative(filepath.Join(out, portLoaderTableName)), counts.modules, counts.rows, counts.words, counts.psyq, counts.edits,
		strings.Join(edition.Options, " "), counts.files)
	if config.Switches != nil {
		fmt.Printf("port: %d switches in %d groups (%s) turn the changed functions and the data edits on and off at run time\n",
			len(config.Switches.Switches), len(config.Switches.Groups), switchesPath)
	}
	for _, target := range targets {
		dir := filepath.Join(out, target)
		// The program's files that bindPort writes after the build are the
		// project's from its configure step on.
		for name, placeholder := range map[string][]byte{
			"traps.c":        portTrapsSource("", "", nil),
			"native.c":       []byte("/* Written by make build EDITION=port once the game is compiled. */\n"),
			"bridges.c":      []byte("/* Written by make build EDITION=port once the game is compiled. */\n"),
			"twin_bridges.c": []byte("/* Written by make build EDITION=port once the game is compiled. */\n"),
			"objects.rsp":    nil,
			"twins.rsp":      nil,
		} {
			path := filepath.Join(dir, "link", name)
			if _, err := os.Stat(path); err != nil {
				if err := writeFileIfChanged(path, placeholder); err != nil {
					return err
				}
			}
		}
		if err := p.writePortABISources(dir); err != nil {
			return err
		}
		if err := p.configurePort(dir, target, sourcesFile); err != nil {
			return err
		}
		failed, err := p.runPortBuild(dir, "build.log", jobs)
		if err != nil {
			return err
		}
		if len(failed) > 0 {
			return fmt.Errorf("port %s: the compile failed for %s (%s):\n  %s\nfix each, or list in %s, with why, one that waits for its port code",
				target, sourceCount(len(failed)), p.relative(filepath.Join(dir, "build.log")), strings.Join(failed, "\n  "), portPath)
		}
		if err := p.checkPortABI(dir, target, jobs); err != nil {
			return err
		}
		if target == "win64" {
			if err := p.checkPortPointerDifferences(dir, target); err != nil {
				return err
			}
		}
		if err := p.checkPortPending(dir, target, pending, jobs); err != nil {
			return err
		}
		link, err := p.bindPort(config, dir, listed, jobs)
		if err != nil {
			return err
		}
		fmt.Printf("port %s: compiled with PSY-Z and SDL3, and the %d sources %s lists still fail\n", target, len(pending), portPath)
		fmt.Printf("port %s: %d function copies in %s (%d under their module's name), %d globals at their PS1 addresses, %d traps\n",
			target, link.copies, p.relative(filepath.Join(dir, "rows")), link.qualified, len(link.labels), len(link.traps))
		fmt.Printf("port %s: %d changed functions in two versions, the Developer's Cut's and the original's, which the program picks at run time\n",
			target, len(link.changes))
		fmt.Printf("port %s: Psy-Q functions: %d from PSY-Z, %d from PSY-Z under names of its own, %d from the system's C library\n",
			target, len(link.psyq[portPsyqPSYZ]), len(link.psyq[portPsyqRenamed]), len(link.psyq[portPsyqSystem]))
		fmt.Printf("port %s: %d stops for functions without a body yet: %d Psy-Q functions, %d routines in assembly, %d functions of pending sources (%s)\n",
			target, len(link.stops), len(link.waiting[portWaitsPSYZ]), len(link.waiting[portWaitsTwin]), len(link.waiting[portWaitsPending]),
			p.relative(filepath.Join(dir, "link", "report.txt")))
		if failed, err := p.runPortBuild(dir, "program.log", jobs, portProgramName); err != nil || len(failed) > 0 {
			if err == nil {
				err = fmt.Errorf("failed on %s", strings.Join(failed, ", "))
			}
			return fmt.Errorf("port %s: the program does not build (%s): %v", target, p.relative(filepath.Join(dir, "program.log")), err)
		}
		if err := p.checkPortProgram(dir, target, link); err != nil {
			return err
		}
		if err := p.checkPortPsyzFunctions(dir, target, link); err != nil {
			return err
		}
		if err := p.testPortMemory(dir, target, jobs); err != nil {
			return err
		}
		if err := p.testPortTwins(config, dir, target, link, jobs); err != nil {
			return err
		}
		if err := p.testPortLoader(dir, target, jobs); err != nil {
			return err
		}
		if err := p.testPortProgram(config, dir, target, p.portTitleReference(config, edition), p.portOriginalTitleReference()); err != nil {
			return err
		}
	}
	return nil
}

// configurePort runs CMake's configure step for target in dir, once: later
// builds rerun it themselves when the project or the source list changes.
func (p project) configurePort(dir, target, sourcesFile string) error {
	if _, err := os.Stat(filepath.Join(dir, "build.ninja")); err == nil {
		return nil
	}
	if err := os.MkdirAll(dir, 0o755); err != nil {
		return err
	}
	log := filepath.Join(dir, "configure.log")
	err := runLogged(log, "cmake", "-S", filepath.Join(p.root, portCMakeDir), "-B", dir, "-G", "Ninja",
		"-DCMAKE_TOOLCHAIN_FILE="+filepath.Join(p.root, portCMakeDir, "cmake", target+".cmake"),
		"-DCMAKE_BUILD_TYPE=RelWithDebInfo", "-DCMAKE_EXPORT_COMPILE_COMMANDS=ON",
		"-DFFT_PORT_SOURCES_FILE="+sourcesFile)
	if err != nil {
		return fmt.Errorf("port %s: CMake's configure step failed (%s): %w", target, p.relative(log), err)
	}
	return nil
}

// runPortBuild builds dir's default targets (or the listed ones) past every
// failure, with its output in dir/logName, and returns the sources whose
// compile failed. An error is a failure that names no source.
func (p project) runPortBuild(dir, logName string, jobs int, targets ...string) ([]string, error) {
	command := []string{"cmake", "--build", dir, "--parallel", strconv.Itoa(jobs)}
	for _, target := range targets {
		command = append(command, "--target", target)
	}
	command = append(command, "--", "-k", "0")
	log := filepath.Join(dir, logName)
	buildErr := runLogged(log, command...)
	data, err := os.ReadFile(log)
	if err != nil {
		return nil, err
	}
	objects := ninjaFailures(data)
	if buildErr == nil {
		return nil, nil
	}
	if len(objects) == 0 {
		return nil, fmt.Errorf("cmake --build %s failed (%s): %w", p.relative(dir), p.relative(log), buildErr)
	}
	sources, err := p.portObjectSources(dir)
	if err != nil {
		return nil, err
	}
	var failed []string
	for _, object := range objects {
		source, ok := sources[object]
		if !ok {
			return nil, fmt.Errorf("cmake --build %s failed on %s, which is no compiled source (%s)", p.relative(dir), object, p.relative(log))
		}
		failed = append(failed, source)
	}
	sort.Strings(failed)
	return failed, nil
}

// checkPortPending builds the sources target/port.yaml lists, which must all
// still fail: one that compiles belongs in the build.
func (p project) checkPortPending(dir, target string, pending []string, jobs int) error {
	if len(pending) == 0 {
		return nil
	}
	failed, err := p.runPortBuild(dir, "pending.log", jobs, "fft_pending")
	if err != nil {
		return err
	}
	var compiles []string
	for _, source := range pending {
		if !slices.Contains(failed, source) {
			compiles = append(compiles, source)
		}
	}
	if len(compiles) > 0 {
		return fmt.Errorf("port %s: %s that %s lists compiled; remove each from it:\n  %s",
			target, sourceCount(len(compiles)), portPath, strings.Join(compiles, "\n  "))
	}
	return nil
}

// sourceCount is "1 source" or "N sources".
func sourceCount(count int) string {
	if count == 1 {
		return "1 source"
	}
	return fmt.Sprintf("%d sources", count)
}

// ninjaFailures returns the outputs of the commands that failed, from
// Ninja's "FAILED: <outputs>" lines.
func ninjaFailures(log []byte) []string {
	var outputs []string
	scanner := bufio.NewScanner(bytes.NewReader(log))
	scanner.Buffer(make([]byte, 64*1024), 16*1024*1024)
	for scanner.Scan() {
		if rest, ok := strings.CutPrefix(scanner.Text(), "FAILED: "); ok {
			outputs = append(outputs, strings.Fields(rest)...)
		}
	}
	return outputs
}

// portObjectSources maps each object of dir's compile_commands.json, as
// Ninja names it, to its source's path from the repository root.
func (p project) portObjectSources(dir string) (map[string]string, error) {
	data, err := os.ReadFile(filepath.Join(dir, "compile_commands.json"))
	if err != nil {
		return nil, err
	}
	var commands []struct {
		File    string `json:"file"`
		Command string `json:"command"`
		Output  string `json:"output"`
	}
	if err := json.Unmarshal(data, &commands); err != nil {
		return nil, fmt.Errorf("%s: %w", p.relative(filepath.Join(dir, "compile_commands.json")), err)
	}
	sources := make(map[string]string, len(commands))
	for _, command := range commands {
		output := command.Output
		if output == "" {
			output = compileOutput(command.Command)
		}
		if source, err := filepath.Rel(p.root, command.File); err == nil && output != "" {
			sources[output] = filepath.ToSlash(source)
		}
	}
	return sources, nil
}

// compileOutput is the object a compile command writes, its -o argument:
// the image's CMake (3.25) leaves compile_commands.json's output field out.
func compileOutput(command string) string {
	fields := strings.Fields(command)
	for index, field := range fields {
		if field == "-o" && index+1 < len(fields) {
			return fields[index+1]
		}
	}
	return ""
}

// runLogged runs a command with its output in log.
func runLogged(log string, command ...string) error {
	file, err := os.Create(log)
	if err != nil {
		return err
	}
	defer file.Close()
	cmd := exec.Command(command[0], command[1:]...)
	cmd.Stdout, cmd.Stderr = file, file
	return cmd.Run()
}

// writeFileIfChanged writes data unless path already holds it, so a build
// that watches path sees no change.
func writeFileIfChanged(path string, data []byte) error {
	if existing, err := os.ReadFile(path); err == nil && bytes.Equal(existing, data) {
		return nil
	}
	if err := os.MkdirAll(filepath.Dir(path), 0o755); err != nil {
		return err
	}
	return atomicWrite(path, data)
}

// relative is path from the repository root, for messages.
func (p project) relative(path string) string {
	if rel, err := filepath.Rel(p.root, path); err == nil {
		return filepath.ToSlash(rel)
	}
	return path
}
