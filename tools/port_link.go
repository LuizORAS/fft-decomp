// port_link.go binds the native port's names. The port links every module
// into one program, which the PS1 never held at once, so each function row of
// target/ whose source the port compiles gets its own copy of that source's
// object, with each name the object uses bound the way the PS1 link binds it
// for that row (symbolResolver: the module's own rows, each module it links,
// MAIN, and the row's overrides first). A shared source thus keeps each
// module's globals. A function name in several modules takes its module's
// (qualifiedName) and a global with several addresses the module whose row
// gives the address, and the address too where one module gives two; every
// other name stays the source's, save MAIN's main (main.main: main is the
// port's) and a Psy-Q function the port compiles (portPsyqSources), which
// takes its module's, apart from PSY-Z's and the system's. Each global is its PS1 address, which the link defines
// (link/globals.ld), and a function a module names in a module never in RAM
// with it binds to a trap that stops the game when called (link/traps.c). A
// Psy-Q function the port does not compile binds to PSY-Z's of that name, to the one PSY-Z gives
// under a name of its own, or to the system's C library's where PSY-Z leaves
// it to it; a function the port has no body for yet binds to a stop that
// names it (link/traps.c). Each copy's code goes into one section between
// two marks, so that the program knows the game's code, and link/native.c
// gives the loader each row's function; make build links the copies
// (link/objects.rsp) into the program.
//
// A row an option of the Developer's Cut changes gets two copies: its
// source's object with the edition's options (<name>.changed) and the object
// of the same source as the original game has it, with PORT alone
// (<name>.original). Its own name is a jump in link/native.c to the one the
// program picks at run time (src/port/changes.c), so every caller and every
// data word that holds the function's address reach the version picked.
package main

import (
	"bufio"
	"bytes"
	"cmp"
	"debug/elf"
	"debug/pe"
	"encoding/binary"
	"errors"
	"fmt"
	"io"
	"maps"
	"os"
	"os/exec"
	"path/filepath"
	"slices"
	"sort"
	"strconv"
	"strings"
	"sync"
)

// portBindingKind is what a name binds to in the port.
type portBindingKind int

const (
	portFunction portBindingKind = iota // a function row: its copy, or the port code it waits for
	portData                            // a global: its PS1 address
	portTrap                            // a function of a module never in RAM with the caller
)

// portBinding is what one name binds to for one function row: a function
// or a trap names the row's module and name, data the module whose row or
// override gives the address.
type portBinding struct {
	kind   portBindingKind
	module string
	name   string
	addr   uint32
}

// portBinder binds the names the port's objects use, with the PS1 link's
// resolver.
type portBinder struct {
	config   *projectConfig
	resolver symbolResolver
	modules  map[string][]string            // each function name's modules
	starts   map[string]map[uint32]string   // each module's functions by address
	own      map[string]map[uint32][]string // each module's own rows and imports by address
	psyq     map[string]bool                // the qualified names of the Psy-Q functions the port compiles
}

func newPortBinder(config *projectConfig) *portBinder {
	binder := &portBinder{config: config, resolver: newSymbolResolver(config),
		modules: map[string][]string{}, starts: map[string]map[uint32]string{}, own: map[string]map[uint32][]string{},
		psyq: map[string]bool{}}
	for _, m := range config.Modules {
		starts, own := map[uint32]string{}, map[uint32][]string{}
		for index, f := range m.Functions {
			binder.modules[f.Name] = append(binder.modules[f.Name], m.ID)
			if portCompilesPsyq(m.sourceOf(&m.Functions[index])) {
				binder.psyq[qualifiedName(m.ID, f.Name)] = true
			}
			starts[f.Addr] = f.Name
			own[f.Addr] = append(own[f.Addr], f.Name)
		}
		for _, symbol := range append(append([]symbolSpec(nil), m.Data...), m.Imports...) {
			own[symbol.Addr] = append(own[symbol.Addr], symbol.Name)
		}
		for _, names := range own {
			sort.Strings(names)
		}
		binder.starts[m.ID], binder.own[m.ID] = starts, own
	}
	return binder
}

// nativeName is a function row's name in the port: its own when no other
// module has a function of that name, its module's qualified one otherwise.
// MAIN's main, which the PS1's start-up calls, is main.main: main is the
// port's (src/port/main.c), which calls it. A Psy-Q function the port
// compiles takes its module's name too (main.SetPolyF3): PSY-Z, or the
// system's C library, gives one of its name.
func (binder *portBinder) nativeName(module, name string) string {
	if len(binder.modules[name]) == 1 && name != "main" && !binder.psyq[qualifiedName(module, name)] {
		return name
	}
	return qualifiedName(module, name)
}

// bind returns what name, which f of m uses, binds to: f's override of it
// when the override gives another address than m's resolution, else the row
// m resolves it to. A row or override that gives only an address binds to
// the function of that name that starts there, or to what starts there for
// m (named).
func (binder *portBinder) bind(m *moduleSpec, f *functionSpec, name string) (portBinding, bool) {
	resolved, ok := binder.resolver.resolve(m, name)
	for _, override := range m.Overrides {
		if override.Function != f.Name || override.Name != name || ok && resolved == override.Addr {
			continue
		}
		return binder.named(m, name, override.Addr), true
	}
	if !ok {
		return portBinding{}, false
	}
	if _, own := binder.resolver.own[m.ID][name]; own {
		if owner, ok := binder.resolver.owners[m.ID][name]; ok {
			return binder.rowOf(m, owner.module, owner.symbol, resolved), true
		}
		return binder.named(m, name, resolved), true
	}
	for _, link := range append(append([]string(nil), m.Links...), mainModuleID) {
		if _, ok := binder.resolver.exported[link][name]; !ok {
			continue
		}
		if owner, ok := binder.resolver.owners[link][name]; ok {
			return binder.rowOf(m, owner.module, owner.symbol, resolved), true
		}
		return binder.rowOf(m, link, name, resolved), true
	}
	return portBinding{}, false
}

// rowOf binds m's use of module's row symbol at addr: the function's copy
// while the two modules are in RAM together and a trap otherwise, or the
// address of a global.
func (binder *portBinder) rowOf(m *moduleSpec, module, symbol string, addr uint32) portBinding {
	if slices.Contains(binder.modules[symbol], module) {
		if binder.config.resident(m.ID, module) {
			return portBinding{kind: portFunction, module: module, name: symbol}
		}
		return portBinding{kind: portTrap, module: module, name: symbol}
	}
	return portBinding{kind: portData, module: module, addr: addr}
}

// named binds name, which m gives only an address (a row without In, an
// import, an override): the function of that name that starts there, in m,
// a module it links, MAIN or the one module in RAM with m that has it, else
// in the only module that has it (a trap, never in RAM with m); else what
// starts at addr for m (at).
func (binder *portBinder) named(m *moduleSpec, name string, addr uint32) portBinding {
	var modules, resident []string
	for _, module := range binder.modules[name] {
		if binder.starts[module][addr] == name {
			modules = append(modules, module)
			if binder.config.resident(m.ID, module) {
				resident = append(resident, module)
			}
		}
	}
	for _, id := range append(append([]string{m.ID}, m.Links...), mainModuleID) {
		if slices.Contains(modules, id) {
			return binder.rowOf(m, id, name, addr)
		}
	}
	if len(resident) == 1 || len(resident) == 0 && len(modules) == 1 {
		return binder.rowOf(m, append(resident, modules...)[0], name, addr)
	}
	return binder.at(m, addr)
}

// at is what starts at addr for m: the row of another module that one of
// m's own rows there names (In), else the function of m, of a module it
// links or of MAIN, else that of the one module in RAM with m that starts a
// function there, else the address: a module never in RAM with m has
// nothing there for it.
func (binder *portBinder) at(m *moduleSpec, addr uint32) portBinding {
	for _, name := range binder.own[m.ID][addr] {
		if owner, ok := binder.resolver.owners[m.ID][name]; ok {
			return binder.rowOf(m, owner.module, owner.symbol, addr)
		}
	}
	for _, id := range append(append([]string{m.ID}, m.Links...), mainModuleID) {
		if name, ok := binder.starts[id][addr]; ok && binder.config.resident(m.ID, id) {
			return portBinding{kind: portFunction, module: id, name: name}
		}
	}
	var found []portBinding
	for _, other := range binder.config.Modules {
		if name, ok := binder.starts[other.ID][addr]; ok && binder.config.resident(m.ID, other.ID) {
			found = append(found, portBinding{kind: portFunction, module: other.ID, name: name})
		}
	}
	if len(found) == 1 {
		return found[0]
	}
	return portBinding{kind: portData, module: m.ID, addr: addr}
}

// portDataLabels names each global the port's code binds: its own name when
// the name has one address and no library of the program (taken) defines it,
// else the qualified name of the module that gives it, with the address
// appended where that module gives two. A Psy-Q library the port compiles
// keeps its globals at their PS1 addresses apart from PSY-Z's of the same
// names (GsDRAWENV).
func portDataLabels(bindings []portBinding, taken map[string]bool) map[portBinding]string {
	addresses := map[string]map[uint32]bool{}
	byModule := map[string]map[uint32]bool{}
	for _, binding := range bindings {
		qualified := qualifiedName(binding.module, binding.name)
		if addresses[binding.name] == nil {
			addresses[binding.name] = map[uint32]bool{}
		}
		if byModule[qualified] == nil {
			byModule[qualified] = map[uint32]bool{}
		}
		addresses[binding.name][binding.addr] = true
		byModule[qualified][binding.addr] = true
	}
	labels := map[portBinding]string{}
	for _, binding := range bindings {
		qualified := qualifiedName(binding.module, binding.name)
		switch {
		case len(addresses[binding.name]) == 1 && !taken[binding.name]:
			labels[binding] = binding.name
		case len(byModule[qualified]) == 1:
			labels[binding] = qualified
		default:
			labels[binding] = fmt.Sprintf("%s.%08x", qualified, binding.addr)
		}
	}
	return labels
}

// portTrapSymbol is the trap for caller's use of a function of a module
// never in RAM with it.
func portTrapSymbol(caller, name string) string {
	return "trap." + qualifiedName(caller, name)
}

// portTrapSymbol's kin: the stop for a call to native, a function the port
// has no body for yet.
func portStopSymbol(native string) string {
	return "missing." + native
}

// portObject is one compiled object's global symbols by C name: those it
// defines, those it uses, and those its code calls or jumps to; and its
// sections of code.
type portObject struct {
	prefix  string // what the object puts before a C name: "_" in 32-bit COFF
	wide    bool   // an object of a 64-bit program
	coff    bool   // a Windows object
	defined []string
	used    []string
	called  map[string]bool
	code    []string
}

// readPortObject reads an ELF (Linux) or COFF (Windows) object.
func readPortObject(path string) (*portObject, error) {
	file, err := os.Open(path)
	if err != nil {
		return nil, err
	}
	defer file.Close()
	var magic [4]byte
	if _, err := file.ReadAt(magic[:], 0); err != nil {
		return nil, fmt.Errorf("%s: %w", path, err)
	}
	var object *portObject
	if string(magic[:]) == elf.ELFMAG {
		object, err = readELFPortObject(file)
	} else {
		object, err = readCOFFPortObject(file)
	}
	if err != nil {
		return nil, fmt.Errorf("%s: %w", path, err)
	}
	sort.Strings(object.defined)
	sort.Strings(object.used)
	sort.Strings(object.code)
	object.code = slices.Compact(object.code)
	return object, nil
}

func readELFPortObject(r io.ReaderAt) (*portObject, error) {
	file, err := elf.NewFile(r)
	if err != nil {
		return nil, err
	}
	symbols, err := file.Symbols()
	if err != nil && !errors.Is(err, elf.ErrNoSymbols) {
		return nil, err
	}
	object := &portObject{wide: file.Class == elf.ELFCLASS64, called: map[string]bool{}}
	for _, symbol := range symbols {
		kind := elf.ST_TYPE(symbol.Info)
		// The linker gives _GLOBAL_OFFSET_TABLE_ to the code that names it.
		if symbol.Name == "" || symbol.Name == "_GLOBAL_OFFSET_TABLE_" || elf.ST_BIND(symbol.Info) == elf.STB_LOCAL || kind == elf.STT_SECTION || kind == elf.STT_FILE {
			continue
		}
		if symbol.Section == elf.SHN_UNDEF {
			object.used = append(object.used, symbol.Name)
		} else {
			object.defined = append(object.defined, symbol.Name)
		}
	}
	for _, section := range file.Sections {
		if section.Flags&elf.SHF_EXECINSTR != 0 {
			object.code = append(object.code, section.Name)
		}
		if section.Type != elf.SHT_REL && section.Type != elf.SHT_RELA {
			continue
		}
		data, err := section.Data()
		if err != nil {
			return nil, err
		}
		call := func(index int) {
			if index > 0 && index <= len(symbols) {
				object.called[symbols[index-1].Name] = true
			}
		}
		if object.wide {
			// x86-64's: PC32 is an address the code takes, relative to the
			// instruction, and PLT32 a call or a jump.
			for offset := 0; offset+24 <= len(data); offset += 24 {
				info := file.ByteOrder.Uint64(data[offset+8:])
				if elf.R_X86_64(info&0xffffffff) == elf.R_X86_64_PLT32 {
					call(int(info >> 32))
				}
			}
			continue
		}
		for offset := 0; offset+8 <= len(data); offset += 8 {
			info := file.ByteOrder.Uint32(data[offset+4:])
			if kind := elf.R_386(info & 0xff); kind == elf.R_386_PC32 || kind == elf.R_386_PLT32 {
				call(int(info >> 8))
			}
		}
	}
	return object, nil
}

func readCOFFPortObject(r io.ReaderAt) (*portObject, error) {
	const (
		classExternal = 2    // IMAGE_SYM_CLASS_EXTERNAL
		relocRel32    = 0x14 // IMAGE_REL_I386_REL32
		relocWide32   = 0x4  // IMAGE_REL_AMD64_REL32
		sectionCode   = 0x20 // IMAGE_SCN_CNT_CODE
	)
	file, err := pe.NewFile(r)
	if err != nil {
		return nil, err
	}
	object := &portObject{prefix: "_", coff: true, called: map[string]bool{}}
	if file.Machine == pe.IMAGE_FILE_MACHINE_AMD64 {
		object.prefix, object.wide = "", true
	}
	names := make([]string, len(file.COFFSymbols))
	for index := 0; index < len(file.COFFSymbols); index++ {
		symbol := &file.COFFSymbols[index]
		name, err := symbol.FullName(file.StringTable)
		if err != nil {
			return nil, err
		}
		names[index] = name
		cname, isC := strings.CutPrefix(name, object.prefix)
		if symbol.StorageClass == classExternal && isC {
			if symbol.SectionNumber == 0 && symbol.Value == 0 {
				object.used = append(object.used, cname)
			} else {
				object.defined = append(object.defined, cname)
			}
		}
		index += int(symbol.NumberOfAuxSymbols)
	}
	for _, section := range file.Sections {
		if section.Characteristics&sectionCode != 0 {
			object.code = append(object.code, section.Name)
		}
		var code []byte
		if object.wide && section.Characteristics&sectionCode != 0 {
			if code, err = section.Data(); err != nil {
				return nil, err
			}
		}
		for _, reloc := range section.Relocs {
			if int(reloc.SymbolTableIndex) >= len(names) {
				continue
			}
			if object.wide {
				// x86-64's is an address relative to the instruction, the
				// operand of a call or a jump after E8 or E9 alone.
				at := int(reloc.VirtualAddress)
				if reloc.Type != relocWide32 || at < 1 || at > len(code) || code[at-1]&0xfe != 0xe8 {
					continue
				}
			} else if reloc.Type != relocRel32 {
				continue
			}
			if cname, isC := strings.CutPrefix(names[reloc.SymbolTableIndex], object.prefix); isC {
				object.called[cname] = true
			}
		}
	}
	return object, nil
}

// portRow is one function row of target/ whose source the port compiles, or
// one of the two versions of a row an option changes: object is what its
// copy is made from and version what the copy adds to the row's name in the
// port, nothing for a row no option changes.
type portRow struct {
	module  *moduleSpec
	f       *functionSpec
	source  string
	object  string
	version string
}

// The versions of a function an option changes.
const (
	portChangedVersion  = ".changed"  // with the edition's options
	portOriginalVersion = ".original" // as the original game has it
)

// portLink is what bindPort found for one target.
type portLink struct {
	copies    int
	qualified int // copies under their module's name
	labels    map[string]uint32
	traps     map[string]string // symbol: what the trap says
	stops     map[string]string // symbol: what the stop says
	waiting   map[string][]string
	psyq      map[string][]string // the Psy-Q functions bound each way
	runtime   []string
	twins     []portTwin      // the copies the twin test compares with the PS1's assembly
	prefix    string          // what the target puts before a C name
	functions []string        // the copies' functions and the changed rows' jumps, by their names in the port
	changes   []portChange    // the rows an option changes, in portLoaderRows' order
	game      map[string]bool // every name the copies define
	bridges   []string        // the functions outside the game's code it reaches by a bridge, on 64-bit Windows
}

// portChange is a function row an option changes: its index in
// portLoaderRows' order and its name in the port, the jump's, to which each
// version's copy adds its own ending, and its switch's place in
// target/switches.yaml.
type portChange struct {
	row      int
	native   string
	inSwitch int
}

// Kinds of calls whose bodies are not in the port yet, each a stop, for the
// report, and what the stop says of the function.
const (
	portWaitsPSYZ    = "Psy-Q functions PSY-Z does not give yet (C4)"
	portWaitsTwin    = "routines in assembly without their C twins"
	portWaitsPending = "functions of the sources " + portPath + " lists (C3)"
)

var portStopSays = map[string]string{
	portWaitsPSYZ:    "a Psy-Q function PSY-Z does not give yet (C4)",
	portWaitsTwin:    "a routine in assembly without its C twin",
	portWaitsPending: "a function of a source " + portPath + " lists (C3)",
}

// The ways a Psy-Q function binds, for the report.
const (
	portPsyqPSYZ    = "Psy-Q functions PSY-Z gives"
	portPsyqRenamed = "Psy-Q functions PSY-Z gives under names of its own"
	portPsyqSystem  = "Psy-Q functions of the C library, which PSY-Z leaves to the system's"
)

// portPSYZNames are the Psy-Q functions PSY-Z gives under names of its own,
// to which its headers turn the SDK's: the BIOS's files (psyz/system.h) and
// the critical sections, whose names Windows takes (kernel.h). The game
// includes include/psx, not those headers, so the link turns them.
var portPSYZNames = map[string]string{
	"open": "psyz_open", "close": "psyz_close", "lseek": "psyz_lseek", "read": "psyz_read", "write": "psyz_write",
	"ioctl": "psyz_ioctl", "undelete": "psyz_undelete", "_get_errno": "psyz_get_errno",
	"EnterCriticalSection": "PS1_EnterCriticalSection", "ExitCriticalSection": "PS1_ExitCriticalSection",
}

// portSystemC are the Psy-Q functions of the C library that PSY-Z leaves to
// the system's, the same functions: printf is the BIOS's, which prints on its
// debug console, the system's on the program's output.
var portSystemC = []string{"memcpy", "memmove", "memset", "strcat", "strcmp", "strcpy", "strlen", "sprintf", "printf"}

// psyqBinding is what a call to the Psy-Q function name binds to, and how:
// PSY-Z's function of that name, the one PSY-Z gives under a name of its
// own, or the system's C library's; no way when the port has none of them,
// and the call binds to a stop. A Psy-Q function never binds to a system
// function of its name otherwise: the game's open, read and write are the
// BIOS's, on the memory card's files, and the C library's csqrt is a
// complex root.
func psyqBinding(name string, psyz map[string]bool) (target, way string) {
	switch {
	case psyz[name]:
		return name, portPsyqPSYZ
	case portPSYZNames[name] != "":
		return portPSYZNames[name], portPsyqRenamed
	case slices.Contains(portSystemC, name):
		return name, portPsyqSystem
	}
	return "", ""
}

// portPlatformName reports whether name is one the port's own code gives the
// game's code under PORT: PSY-Z's, whose own names start with Psyz_, or
// src/port/'s, whose names start with port_.
func portPlatformName(name string, psyz map[string]bool) bool {
	return strings.HasPrefix(name, "port_") || strings.HasPrefix(name, "Psyz_") && psyz[name]
}

// The libraries of the port's program that CMake builds in a target's
// directory, whose names no name of the game's may take.
const (
	portPSYZLibrary = "psyz/libpsyz.a"
	portSDLLibrary  = "psyz/sdl/libSDL3.a"
)

// readArchiveSymbols is the set of C names an archive's members define, from
// its GNU symbol index (the member "/", which ranlib writes first), with
// prefix, what the target puts before a C name, taken off.
func readArchiveSymbols(path, prefix string) (map[string]bool, error) {
	file, err := os.Open(path)
	if err != nil {
		return nil, err
	}
	defer file.Close()
	header := make([]byte, 8+60)
	if _, err := io.ReadFull(file, header); err != nil || string(header[:8]) != "!<arch>\n" {
		return nil, fmt.Errorf("%s: no archive", path)
	}
	size, err := strconv.Atoi(strings.TrimSpace(string(header[8+48 : 8+58])))
	if strings.TrimRight(string(header[8:8+16]), " ") != "/" || err != nil || size < 4 {
		return nil, fmt.Errorf("%s: no symbol index", path)
	}
	index := make([]byte, size)
	if _, err := io.ReadFull(file, index); err != nil {
		return nil, fmt.Errorf("%s: %w", path, err)
	}
	count := int(binary.BigEndian.Uint32(index))
	if 4+4*count > size {
		return nil, fmt.Errorf("%s: a symbol index of %d names in %d bytes", path, count, size)
	}
	names := strings.Split(string(index[4+4*count:]), "\x00")
	if len(names) < count {
		return nil, fmt.Errorf("%s: a symbol index of %d names holds %d", path, count, len(names))
	}
	symbols := map[string]bool{}
	for _, name := range names[:count] {
		if cname, ok := strings.CutPrefix(name, prefix); ok {
			symbols[cname] = true
		}
	}
	return symbols, nil
}

// bindPort gives each function row whose source compiled its own copy of the
// source's object in dir/rows/<module>/<name>.o, or two for a row an option
// changes (<name>.changed.o and <name>.original.o), with the names bound for
// that row and its code in the game's section, and writes dir/link: the
// globals at their PS1 addresses (globals.ld), the traps and the stops
// (traps.c), each row's function, the changed rows' jumps and the marks
// around the game's code (native.c), the copies the program links (objects.rsp), those the twin
// test compares (twins.rsp) and what still has no body (report.txt). It fails on a name that nothing binds, on a call
// bound to a global, on a name two copies define and on one of the game's
// that PSY-Z or SDL3 defines.
func (p project) bindPort(config *projectConfig, dir string, pending map[string]bool, jobs int) (*portLink, error) {
	objectSources, err := p.portObjectSources(dir)
	if err != nil {
		return nil, err
	}
	objects, originals := map[string]string{}, map[string]string{}
	for object, source := range objectSources {
		if pending[source] || !strings.HasSuffix(source, ".c") {
			continue
		}
		if strings.HasPrefix(object, portOriginalObjects) {
			originals[source] = filepath.Join(dir, object)
		} else {
			objects[source] = filepath.Join(dir, object)
		}
	}
	var rows []portRow
	served := map[string]int{} // the rows each object gives a copy
	for _, m := range config.Modules {
		for index := range m.Functions {
			f := &m.Functions[index]
			source := m.portSourceOf(f)
			if source == "" || pending[source] {
				continue
			}
			if _, ok := objects[source]; !ok {
				return nil, fmt.Errorf("%s: no object of %s in %s", m.ID, source, p.relative(dir))
			}
			served[objects[source]]++
			if len(f.Change) == 0 {
				rows = append(rows, portRow{m, f, source, objects[source], ""})
				continue
			}
			if _, ok := originals[source]; !ok {
				return nil, fmt.Errorf("%s: no object of %s as the original game has it in %s", m.ID, source, p.relative(dir))
			}
			served[originals[source]]++
			rows = append(rows, portRow{m, f, source, objects[source], portChangedVersion},
				portRow{m, f, source, originals[source], portOriginalVersion})
		}
	}
	replaces := map[string]bool{} // the sources whose C replaces assembly in the port
	for _, row := range rows {
		if _, ok := replaces[row.source]; ok {
			continue
		}
		source, err := os.ReadFile(filepath.Join(p.root, row.source))
		if err != nil {
			return nil, err
		}
		replaces[row.source] = portReplacesAssembly(source)
	}
	needed := make([]string, 0, len(served))
	for object := range served {
		needed = append(needed, object)
	}
	read, err := readPortObjects(needed, jobs)
	if err != nil {
		return nil, err
	}
	prefix, wide, coff := "", false, false
	if len(rows) > 0 {
		first := read[rows[0].object]
		prefix, wide, coff = first.prefix, first.wide, first.coff
	}
	psyz, err := readArchiveSymbols(filepath.Join(dir, portPSYZLibrary), prefix)
	if err != nil {
		return nil, err
	}
	sdl, err := readArchiveSymbols(filepath.Join(dir, portSDLLibrary), prefix)
	if err != nil {
		return nil, err
	}
	binder := newPortBinder(config)
	link := &portLink{labels: map[string]uint32{}, traps: map[string]string{}, stops: map[string]string{},
		waiting: map[string][]string{}, psyq: map[string][]string{}, game: map[string]bool{}}
	link.prefix = prefix
	// A 64-bit Windows program's bridges (src/port/bridge.h): what the game's
	// code calls a function outside it, and those of the twin test's copies.
	bridges, twinBridges := map[string]bool{}, map[string]bool{}
	bridge := func(name string, twin int) string {
		if !wide || !coff || portUnbridged(name) {
			return name
		}
		bridges[name] = true
		if twin >= 0 {
			twinBridges[name] = true
		}
		return portBridgePrefix + name
	}
	outside := make([][]string, len(rows)) // the names no row binds, the compiler's and the port's own
	var problems []string
	bound := make([]map[string]portBinding, len(rows))
	var data []portBinding
	runtime := map[string]bool{}
	for index, row := range rows {
		object := read[row.object]
		bindings := map[string]portBinding{}
		for _, name := range object.used {
			// A __ name is one the port's compiler emits on its own (mingw's
			// __main in main, its stack probe), never one the source names:
			// its runtime, not MAIN's __main, which runs the PS1's
			// constructors.
			if strings.HasPrefix(name, "__") {
				runtime[name] = true
				outside[index] = append(outside[index], name)
				continue
			}
			binding, ok := binder.bind(row.module, row.f, name)
			if !ok {
				if compilerEmitted(name) || portPlatformName(name, psyz) {
					runtime[name] = true
					outside[index] = append(outside[index], name)
				} else {
					problems = append(problems, fmt.Sprintf("%s %s uses %s, which no row binds", row.module.ID, row.f.Name, name))
				}
				continue
			}
			if binding.kind == portData && object.called[name] {
				problems = append(problems, fmt.Sprintf("%s %s calls %s, which binds to the global at 0x%08x", row.module.ID, row.f.Name, name, binding.addr))
			}
			if binding.kind == portData {
				binding.name = name
				data = append(data, binding)
			}
			bindings[name] = binding
		}
		if !slices.Contains(object.defined, row.f.sourceSymbol()) {
			problems = append(problems, fmt.Sprintf("%s does not define %s", row.source, row.f.sourceSymbol()))
		}
		copies := served[row.object]
		if row.version != "" {
			copies *= 2 // the other version's object defines them too
		}
		if copies > 1 && len(object.defined) > 1 {
			problems = append(problems, fmt.Sprintf("%s defines %s besides %s, and gives %d copies", row.source,
				strings.Join(slices.DeleteFunc(slices.Clone(object.defined), func(s string) bool { return s == row.f.sourceSymbol() }), ", "),
				row.f.sourceSymbol(), copies))
		}
		bound[index] = bindings
	}
	taken := maps.Clone(psyz)
	maps.Copy(taken, sdl)
	labels := portDataLabels(data, taken)
	defined := map[string]string{}
	define := func(name, by string) {
		if previous, ok := defined[name]; ok && previous != by {
			problems = append(problems, fmt.Sprintf("%s is defined by %s and by %s", name, previous, by))
		}
		defined[name] = by
	}
	copies := make([]portObjectCopy, len(rows))
	waiting := map[string]map[string]bool{}
	psyqWays := map[string]map[string]bool{}
	sections := portGameSections(coff)
	for index, row := range rows {
		object := read[row.object]
		native := binder.nativeName(row.module.ID, row.f.Name)
		if native != row.f.Name && row.version != portOriginalVersion {
			link.qualified++
		}
		native += row.version
		copied := filepath.Join(dir, "rows", row.module.ID, row.f.Name+row.version+".o")
		link.functions = append(link.functions, native)
		twin := -1
		if row.f.Twin != "" || replaces[row.source] || portCompilesPsyq(row.source) {
			if row.version != "" {
				problems = append(problems, fmt.Sprintf("%s holds the port's C of the PS1's assembly and an option changes it: the twin test compares no function in two versions", row.source))
			}
			twin = len(link.twins)
			link.twins = append(link.twins, portTwin{row.module, row.f, native, copied, nil})
		}
		by := row.module.ID + " " + row.f.Name + strings.ReplaceAll(row.version, ".", ", ")
		renames := map[string]string{}
		if symbol := row.f.sourceSymbol(); symbol != native {
			renames[symbol] = native
		}
		for _, name := range object.defined {
			if name == row.f.sourceSymbol() {
				name = native
			}
			define(name, by)
			link.game[name] = true
		}
		for name, binding := range bound[index] {
			var target string
			switch binding.kind {
			case portFunction:
				target = binder.nativeName(binding.module, binding.name)
				callee := config.byID[binding.module].function(binding.name)
				kind := ""
				switch source := config.byID[binding.module].sourceOf(callee); {
				case strings.HasPrefix(source, psyqLibraryDir) && !portCompilesPsyq(source):
					bound, way := psyqBinding(binding.name, psyz)
					switch way {
					case "":
						kind, target = portWaitsPSYZ, binding.name
					case portPsyqRenamed:
						if !psyz[bound] {
							problems = append(problems, fmt.Sprintf("%s calls %s, which PSY-Z gives as %s, but %s defines no %s",
								row.module.ID, binding.name, bound, portPSYZLibrary, bound))
						}
						addWaiting(psyqWays, way, binding.name+": "+bound)
						target = bridge(bound, twin)
					default:
						addWaiting(psyqWays, way, binding.name)
						target = bridge(bound, twin)
					}
				case callee.Asm != "" && callee.Twin == "":
					kind = portWaitsTwin
				case pending[config.byID[binding.module].portSourceOf(callee)]:
					kind = portWaitsPending
				}
				if kind != "" {
					addWaiting(waiting, kind, target)
					link.stops[portStopSymbol(target)] = fmt.Sprintf("the game called %s, %s", target, portStopSays[kind])
					target = portStopSymbol(target)
				}
			case portData:
				target = labels[binding]
				link.labels[target] = binding.addr
			case portTrap:
				target = portTrapSymbol(row.module.ID, name)
				link.traps[target] = fmt.Sprintf("%s calls %s, a function of %s, which is never in RAM with it (QUIRKS.md)",
					row.module.ID, binding.name, binding.module)
			}
			if twin >= 0 && binding.kind == portFunction {
				link.twins[twin].calls = append(link.twins[twin].calls, portCall{binding.module, binding.name,
					config.byID[binding.module].function(binding.name).Addr, target})
			}
			if target != name {
				renames[name] = target
			}
		}
		for _, name := range outside[index] {
			if target := bridge(name, twin); target != name {
				renames[name] = target
			}
		}
		if twin >= 0 {
			slices.SortFunc(link.twins[twin].calls, func(a, b portCall) int { return cmp.Compare(a.addr, b.addr) })
		}
		copies[index] = portObjectCopy{
			object:   row.object,
			copy:     copied,
			renames:  portRenameLines(object.prefix, renames),
			sections: portSectionLines(object.code, sections[1]),
		}
	}
	for label := range link.labels {
		define(label, "link/globals.ld")
	}
	for trap := range link.traps {
		define(trap, "link/traps.c")
	}
	for stop := range link.stops {
		define(stop, "link/traps.c")
	}
	natives, changes, gameMain, err := portRowNatives(config, binder, rows, psyz, func(name string) string { return bridge(name, -1) })
	if err != nil {
		problems = append(problems, err.Error())
	}
	link.changes = changes
	for _, change := range changes {
		define(change.native, "link/native.c")
		link.game[change.native] = true
		link.functions = append(link.functions, change.native)
	}
	for name, by := range defined {
		for _, library := range []struct {
			path    string
			symbols map[string]bool
		}{{portPSYZLibrary, psyz}, {portSDLLibrary, sdl}} {
			if library.symbols[name] {
				problems = append(problems, fmt.Sprintf("%s, which %s defines, is also defined by %s", name, by, library.path))
			}
		}
	}
	if len(problems) > 0 {
		sort.Strings(problems)
		return nil, fmt.Errorf("port %s: the names do not bind:\n  %s", filepath.Base(dir), strings.Join(slices.Compact(problems), "\n  "))
	}
	for kind, names := range waiting {
		for name := range names {
			link.waiting[kind] = append(link.waiting[kind], name)
		}
		sort.Strings(link.waiting[kind])
	}
	for way, names := range psyqWays {
		for name := range names {
			link.psyq[way] = append(link.psyq[way], name)
		}
		sort.Strings(link.psyq[way])
	}
	for name := range runtime {
		link.runtime = append(link.runtime, name)
	}
	sort.Strings(link.runtime)
	link.copies = len(copies)
	objcopy, err := cmakeCacheValue(dir, "CMAKE_OBJCOPY")
	if err != nil {
		return nil, err
	}
	written, err := copyPortObjects(objcopy, copies, jobs)
	if err != nil {
		return nil, err
	}
	var objectList, twinList bytes.Buffer
	for _, c := range copies {
		objectList.WriteString(c.copy + "\n")
	}
	for _, twin := range link.twins {
		twinList.WriteString(twin.object + "\n")
	}
	// The links of the program and of the twins' test depend on the lists,
	// which stand for the copies.
	if written > 0 {
		for _, name := range []string{"objects.rsp", "twins.rsp"} {
			if err := os.Remove(filepath.Join(dir, "link", name)); err != nil && !errors.Is(err, os.ErrNotExist) {
				return nil, err
			}
		}
	}
	traps := bridge("port_trap", -1)
	link.bridges = slices.Sorted(maps.Keys(bridges))
	stops := maps.Clone(link.traps)
	maps.Copy(stops, link.stops)
	for name, data := range map[string][]byte{
		"globals.ld":     portGlobalsScript(prefix, link.labels),
		"traps.c":        portTrapsSource(prefix, traps, stops),
		"native.c":       portNativeSource(prefix, wide, coff, sections, natives, changes, gameMain),
		"bridges.c":      portBridgesSource(bridges),
		"twin_bridges.c": portBridgesSource(twinBridges),
		"objects.rsp":    objectList.Bytes(),
		"twins.rsp":      twinList.Bytes(),
		"report.txt":     portLinkReport(filepath.Base(dir), link),
	} {
		if err := writeFileIfChanged(filepath.Join(dir, "link", name), data); err != nil {
			return nil, err
		}
	}
	return link, nil
}

// portGameSections are the sections of the game's code in the program: the
// mark of its start, the code of every copy, and the mark of its end. The
// default linker script of each system sorts these by name, SORT(.text.sorted.*)
// in ELF and SORT(.text$*) in PE, so the game's code lies between the marks,
// which the fault handler takes as the game's (src/port/memory.c).
func portGameSections(coff bool) [3]string {
	if coff {
		return [3]string{".text$fft_game_0", ".text$fft_game_1", ".text$fft_game_2"}
	}
	return [3]string{".text.sorted.fft_game_0", ".text.sorted.fft_game_1", ".text.sorted.fft_game_2"}
}

// portSectionLines are a copy's section renames, "old=new" a line: each of
// its sections of code into the game's.
func portSectionLines(code []string, section string) []byte {
	var out bytes.Buffer
	for _, name := range code {
		fmt.Fprintf(&out, "%s=%s\n", name, section)
	}
	return out.Bytes()
}

// portRowNatives is each function row's function in the port, in the order
// of portLoaderRows: its copy, the jump to its two versions' copies, or what a
// Psy-Q row binds to, or "" when the port has no body for it; the rows with
// two versions; and the index of MAIN's main, which the port's main calls.
func portRowNatives(config *projectConfig, binder *portBinder, rows []portRow, psyz map[string]bool, bridge func(string) string) ([]string, []portChange, int, error) {
	copied, changed := map[*functionSpec]bool{}, map[*functionSpec]bool{}
	for _, row := range rows {
		copied[row.f] = true
		changed[row.f] = row.version != ""
	}
	var natives []string
	var changes []portChange
	gameMain := -1
	for _, m := range config.Modules {
		for index := range m.Functions {
			f := &m.Functions[index]
			native := ""
			switch {
			case copied[f]:
				native = binder.nativeName(m.ID, f.Name)
				if m.ID == mainModuleID && f.Name == "main" {
					gameMain = len(natives)
				}
				if changed[f] {
					inSwitch := -1
					if config.Switches != nil {
						inSwitch = config.Switches.indexOfFunction(f.Name)
					}
					if inSwitch < 0 {
						return nil, nil, 0, fmt.Errorf("%s %s: no switch of %s holds it", m.ID, f.Name, switchesPath)
					}
					changes = append(changes, portChange{len(natives), native, inSwitch})
				}
			case strings.HasPrefix(m.sourceOf(f), psyqLibraryDir):
				if native, _ = psyqBinding(f.Name, psyz); native != "" {
					native = bridge(native)
				}
			}
			natives = append(natives, native)
		}
	}
	if gameMain < 0 {
		return nil, nil, 0, fmt.Errorf("%s has no copy of main, which the port's main calls", mainModuleID)
	}
	return natives, changes, gameMain, nil
}

// portNativeSource is link/native.c: the function of each row, which the
// loader writes in the data words that hold a row's address
// (port_loader_native), MAIN's main (port_game_main), the rows an option
// changes, with the switch and both versions of each (port_changed_functions) and the jump
// that is the row's function, to the version the program picks
// (port_changed_targets), and the marks around the game's code
// (port_game_code_start and port_game_code_end). The jumps lie between the
// marks, with the copies; in a 64-bit program (wide) each reads a pointer of 8
// bytes, relative to the instruction.
func portNativeSource(prefix string, wide, coff bool, sections [3]string, natives []string, changes []portChange, gameMain int) []byte {
	var out bytes.Buffer
	out.WriteString("/* Written by make build EDITION=port from target/: the port's function of\n" +
		" * each function row of target/, in its order (port_loader_native, 0 for a row\n" +
		" * the port has no body for), MAIN's main, the rows an option changes with\n" +
		" * their switches, their two versions and their jumps (changes.h), and the\n" +
		" * marks around the game's code. */\n#include <stdint.h>\n\n#include \"changes.h\"\n#include \"loader.h\"\n#include \"program.h\"\n\n")
	declared := map[string]int{}
	for _, native := range natives {
		if _, ok := declared[native]; native != "" && !ok {
			fmt.Fprintf(&out, "void PORT_GAME_CALL row_%d(void) __asm__(%s);\n", len(declared), cStringLiteral(prefix+native))
			declared[native] = len(declared)
		}
	}
	fmt.Fprintf(&out, "\nstatic const port_game_function_t natives[%d] = {\n", len(natives))
	for _, native := range natives {
		if native == "" {
			out.WriteString("    0,\n")
		} else {
			fmt.Fprintf(&out, "    row_%d,\n", declared[native])
		}
	}
	fmt.Fprintf(&out, "};\n\nuint32_t port_loader_native(int row) {\n"+
		"    return row >= 0 && row < %d ? (uint32_t)(uintptr_t)natives[row] : 0;\n}\n\n", len(natives))
	fmt.Fprintf(&out, "const port_game_function_t port_game_main = row_%d;\n\n", declared[natives[gameMain]])
	targets, versions := "0", "{ -1, 0, 0, 0 }" // C has no array of none
	if len(changes) > 0 {
		targets, versions = "", ""
	}
	for index, change := range changes {
		fmt.Fprintf(&out, "void changed_%d(void) __asm__(%s);\nvoid original_%d(void) __asm__(%s);\n",
			index, cStringLiteral(prefix+change.native+portChangedVersion), index, cStringLiteral(prefix+change.native+portOriginalVersion))
		targets += fmt.Sprintf("\n    changed_%d,", index)
		versions += fmt.Sprintf("\n    { %d, %d, changed_%d, original_%d },", change.row, change.inSwitch, index, index)
	}
	fmt.Fprintf(&out, "\nconst int port_changed_function_count = %d;\n", len(changes))
	fmt.Fprintf(&out, "const port_changed_function_t port_changed_functions[] = {%s\n};\n", versions)
	fmt.Fprintf(&out, "/* What each jump below jumps to, in port_changed_functions' order. */\n"+
		"void (*port_changed_targets[])(void) = {%s\n};\n\n", targets)
	// COFF's assembler has no .pushsection: there the marks go back to .text.
	open, flags, back := ".pushsection ", `"ax",@progbits`, ".popsection"
	if coff {
		open, flags, back = ".section ", `"x"`, ".text"
	}
	assembly := func(comment string, lines []string) {
		quoted := make([]string, len(lines))
		for index, line := range lines {
			quoted[index] = `"` + strings.ReplaceAll(line, `"`, `\"`) + `\n"`
		}
		out.WriteString("/* " + comment + " */\n__asm__(" + strings.Join(quoted, "\n        ") + ");\n")
	}
	var lines []string
	for index, mark := range []string{"port_game_code_start", "port_game_code_end"} {
		lines = append(lines, open+sections[2*index]+","+flags, ".globl "+prefix+mark, prefix+mark+":", back)
	}
	assembly("The marks around the game's code, in the sections the linker puts before\n * and after the copies' code.", lines)
	if len(changes) > 0 {
		jump := func(index int) string {
			if wide {
				return fmt.Sprintf("jmp *%sport_changed_targets+%d(%%rip)", prefix, 8*index)
			}
			return fmt.Sprintf("jmp *%sport_changed_targets+%d", prefix, 4*index)
		}
		lines = []string{open + sections[1] + "," + flags}
		for index, change := range changes {
			lines = append(lines, ".p2align 4", ".globl "+prefix+change.native)
			if !coff { // ELF: a function, as its versions are (portFunctionNames)
				lines = append(lines, ".type "+change.native+",@function")
			}
			lines = append(lines, prefix+change.native+":", jump(index))
		}
		out.WriteString("\n")
		assembly("The function of each row an option changes, a jump to the version picked, of\n"+
			" * 6 bytes: a hook takes a function's first 5 (run.c, replay.c).", append(lines, back))
	}
	return out.Bytes()
}

func addWaiting(waiting map[string]map[string]bool, kind, name string) {
	if waiting[kind] == nil {
		waiting[kind] = map[string]bool{}
	}
	waiting[kind][name] = true
}

// readPortObjects reads objects, jobs at a time.
func readPortObjects(objects []string, jobs int) (map[string]*portObject, error) {
	read := make([]*portObject, len(objects))
	errs := make([]error, len(objects))
	work := make(chan int)
	var wait sync.WaitGroup
	for worker := 0; worker < max(jobs, 1); worker++ {
		wait.Add(1)
		go func() {
			defer wait.Done()
			for index := range work {
				read[index], errs[index] = readPortObject(objects[index])
			}
		}()
	}
	for index := range objects {
		work <- index
	}
	close(work)
	wait.Wait()
	if err := errors.Join(errs...); err != nil {
		return nil, err
	}
	result := make(map[string]*portObject, len(objects))
	for index, object := range objects {
		result[object] = read[index]
	}
	return result, nil
}

// portRenameLines is objcopy's --redefine-syms file: one "old new" line per
// rename, with the object's prefix on both names, sorted.
func portRenameLines(prefix string, renames map[string]string) []byte {
	names := make([]string, 0, len(renames))
	for name := range renames {
		names = append(names, name)
	}
	sort.Strings(names)
	var out bytes.Buffer
	for _, name := range names {
		fmt.Fprintf(&out, "%s%s %s%s\n", prefix, name, prefix, renames[name])
	}
	return out.Bytes()
}

// portObjectCopy is one row's copy of its source's object, its renames and
// its section renames.
type portObjectCopy struct {
	object, copy string
	renames      []byte
	sections     []byte
}

// copyPortObjects writes each copy whose renames changed, or whose object is
// newer, jobs at a time, and returns how many it wrote.
func copyPortObjects(objcopy string, copies []portObjectCopy, jobs int) (int, error) {
	errs := make([]error, len(copies))
	written := make([]bool, len(copies))
	work := make(chan int)
	var wait sync.WaitGroup
	for worker := 0; worker < max(jobs, 1); worker++ {
		wait.Add(1)
		go func() {
			defer wait.Done()
			for index := range work {
				written[index], errs[index] = copyPortObject(objcopy, copies[index])
			}
		}()
	}
	for index := range copies {
		work <- index
	}
	close(work)
	wait.Wait()
	count := 0
	for _, w := range written {
		if w {
			count++
		}
	}
	return count, errors.Join(errs...)
}

func copyPortObject(objcopy string, c portObjectCopy) (bool, error) {
	syms := strings.TrimSuffix(c.copy, ".o") + ".syms"
	renamed := strings.TrimSuffix(c.copy, ".o") + ".sections"
	previous, err := os.ReadFile(syms)
	previousSections, sectionsErr := os.ReadFile(renamed)
	fresh := err == nil && bytes.Equal(previous, c.renames) && sectionsErr == nil && bytes.Equal(previousSections, c.sections)
	if fresh {
		object, err := os.Stat(c.object)
		if err != nil {
			return false, err
		}
		copied, err := os.Stat(c.copy)
		fresh = err == nil && !object.ModTime().After(copied.ModTime())
	}
	if fresh {
		return false, nil
	}
	if err := writeFileIfChanged(syms, c.renames); err != nil {
		return false, err
	}
	if err := writeFileIfChanged(renamed, c.sections); err != nil {
		return false, err
	}
	arguments := []string{"--redefine-syms=" + syms}
	for _, line := range strings.Fields(string(c.sections)) {
		arguments = append(arguments, "--rename-section", line)
	}
	output, err := exec.Command(objcopy, append(arguments, c.object, c.copy)...).CombinedOutput()
	if err != nil {
		return false, fmt.Errorf("%s %s: %w\n%s", filepath.Base(objcopy), c.copy, err, output)
	}
	return true, nil
}

// cmakeCacheValue is a variable of dir's CMakeCache.txt.
func cmakeCacheValue(dir, name string) (string, error) {
	file, err := os.Open(filepath.Join(dir, "CMakeCache.txt"))
	if err != nil {
		return "", err
	}
	defer file.Close()
	scanner := bufio.NewScanner(file)
	for scanner.Scan() {
		if key, value, ok := strings.Cut(scanner.Text(), "="); ok && strings.HasPrefix(key, name+":") {
			return value, nil
		}
	}
	if err := scanner.Err(); err != nil {
		return "", err
	}
	return "", fmt.Errorf("%s has no %s", filepath.Join(dir, "CMakeCache.txt"), name)
}

// portGlobalsScript is the linker script that defines each global the
// port's code binds at its PS1 address.
func portGlobalsScript(prefix string, labels map[string]uint32) []byte {
	names := make([]string, 0, len(labels))
	for name := range labels {
		names = append(names, name)
	}
	sort.Strings(names)
	var out bytes.Buffer
	out.WriteString("/* Written by make build EDITION=port from target/: each global the game's\n" +
		" * code uses, at its PS1 address. */\n")
	for _, name := range names {
		fmt.Fprintf(&out, "\"%s%s\" = 0x%08x;\n", prefix, name, labels[name])
	}
	return out.Bytes()
}

// portTrapsSource is the C of the traps and the stops: each stops the game
// with the call that reached it (port_trap, src/port/main.c).
func portTrapsSource(prefix, trap string, traps map[string]string) []byte {
	symbols := make([]string, 0, len(traps))
	for symbol := range traps {
		symbols = append(symbols, symbol)
	}
	sort.Strings(symbols)
	var out bytes.Buffer
	out.WriteString("/* Written by make build EDITION=port from target/: a trap for each function\n" +
		" * a module names in a module never in RAM with it, and a stop for each\n" +
		" * function the port has no body for yet, which stop the game. */\n" +
		"void port_trap(const char *call)")
	if trap != "" {
		fmt.Fprintf(&out, " __asm__(%s)", cStringLiteral(prefix+trap))
	}
	out.WriteString(" __attribute__((noreturn));\n")
	for index, symbol := range symbols {
		fmt.Fprintf(&out, "\nvoid trap_%d(void) __asm__(%s);\nvoid trap_%d(void) {\n    port_trap(%s);\n}\n",
			index, cStringLiteral(prefix+symbol), index, cStringLiteral(traps[symbol]))
	}
	return out.Bytes()
}

// portLinkReport says what bindPort did for a target and what has no body
// in the port yet.
func portLinkReport(target string, link *portLink) []byte {
	var out bytes.Buffer
	fmt.Fprintf(&out, "# Written by make build EDITION=port from target/: the names of the port's\n# link for %s.\n\n", target)
	fmt.Fprintf(&out, "function copies: %d (%d under their module's name)\n", link.copies, link.qualified)
	fmt.Fprintf(&out, "functions in two versions, the one an option changes and the original's: %d\n", len(link.changes))
	fmt.Fprintf(&out, "globals at their PS1 addresses: %d\n", len(link.labels))
	fmt.Fprintf(&out, "traps: %d\n", len(link.traps))
	fmt.Fprintf(&out, "stops, for functions without a body yet: %d\n", len(link.stops))
	fmt.Fprintf(&out, "\n%s: %d\n", portPsyqPSYZ, len(link.psyq[portPsyqPSYZ]))
	for _, way := range []string{portPsyqRenamed, portPsyqSystem} {
		fmt.Fprintf(&out, "\n%s: %d\n", way, len(link.psyq[way]))
		for _, name := range link.psyq[way] {
			fmt.Fprintf(&out, "  %s\n", name)
		}
	}
	for _, kind := range []string{portWaitsPSYZ, portWaitsTwin, portWaitsPending} {
		fmt.Fprintf(&out, "\nstops, %s: %d\n", kind, len(link.waiting[kind]))
		for _, name := range link.waiting[kind] {
			fmt.Fprintf(&out, "  %s\n", name)
		}
	}
	fmt.Fprintf(&out, "\ncompiler runtime and the port's own code: %d\n", len(link.runtime))
	for _, name := range link.runtime {
		fmt.Fprintf(&out, "  %s\n", name)
	}
	symbols := make([]string, 0, len(link.traps))
	for symbol := range link.traps {
		symbols = append(symbols, symbol)
	}
	sort.Strings(symbols)
	fmt.Fprintf(&out, "\ntraps:\n")
	for _, symbol := range symbols {
		fmt.Fprintf(&out, "  %s: %s\n", symbol, link.traps[symbol])
	}
	return out.Bytes()
}

// portBridgePrefix is what the game's code calls a function outside it by in
// a 64-bit Windows program (PORT_BRIDGE_PREFIX, src/port/bridge.h).
const portBridgePrefix = "bridge."

// portBridgeKinds are the functions outside the game's code whose bridge is
// not PORT_BRIDGE: those that take a function of the game to call back, by its
// argument, and those that take as many arguments as they are given.
var portBridgeKinds = map[string]string{
	"CdDataCallback": "CALLBACK_1", "CdReadCallback": "CALLBACK_1", "CdReadyCallback": "CALLBACK_1", "CdSyncCallback": "CALLBACK_1",
	"DecDCTinCallback": "CALLBACK_1", "DecDCToutCallback": "CALLBACK_1", "DrawSyncCallback": "CALLBACK_1",
	"SpuSetTransferCallback": "CALLBACK_1", "VSyncCallback": "CALLBACK_1",
	"_SpuDataCallback": "CALLBACK_1", "_addque": "CALLBACK_1", "_addque2": "CALLBACK_1",
	"DMACallback": "CALLBACK_2", "InterruptCallback": "CALLBACK_2", "VSyncCallbacks": "CALLBACK_2",
	"OpenEvent": "CALLBACK_4",
	"printf":    "VARIADIC", "psyz_open": "VARIADIC", "sprintf": "VARIADIC",
}

// portUnbridged reports whether the game's code reaches name with registers of
// its own: the R3000's divisions (src/port/divide.c) and the compiler's stack
// probe.
func portUnbridged(name string) bool {
	return name == "port_divide_signed" || name == "port_divide_unsigned" || name == "___chkstk_ms"
}

func portBridgesSource(names map[string]bool) []byte {
	var out bytes.Buffer
	out.WriteString("/* Written by make build EDITION=port: a bridge to each function outside the\n * game's code that it names, in a 64-bit Windows program (bridge.h). */\n#include \"bridge.h\"\n\n")
	for index, name := range slices.Sorted(maps.Keys(names)) {
		macro := "PORT_BRIDGE"
		if kind := portBridgeKinds[name]; kind != "" {
			macro += "_" + kind
		}
		fmt.Fprintf(&out, "%s(%d, %s)\n", macro, index, cStringLiteral(name))
	}
	return out.Bytes()
}
