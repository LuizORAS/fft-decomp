// port_link.go binds the native port's names. The port links every module
// into one program, which the PS1 never held at once, so each function row of
// target/ whose source the port compiles gets its own copy of that source's
// object, with each name the object uses bound the way the PS1 link binds it
// for that row (symbolResolver: the module's own rows, each module it links,
// MAIN, and the row's overrides first). A shared source thus keeps each
// module's globals. A function name in several modules takes its module's
// (qualifiedName) and a global with several addresses the module whose row
// gives the address, and the address too where one module gives two; every
// other name stays the source's. Each global is its PS1 address, which the
// link defines (link/globals.ld), and a function a module names in a module
// never in RAM with it binds to a trap that stops the game when called
// (link/traps.c).
package main

import (
	"bufio"
	"bytes"
	"debug/elf"
	"debug/pe"
	"errors"
	"fmt"
	"io"
	"os"
	"os/exec"
	"path/filepath"
	"slices"
	"sort"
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
}

func newPortBinder(config *projectConfig) *portBinder {
	binder := &portBinder{config: config, resolver: newSymbolResolver(config),
		modules: map[string][]string{}, starts: map[string]map[uint32]string{}, own: map[string]map[uint32][]string{}}
	for _, m := range config.Modules {
		starts, own := map[uint32]string{}, map[uint32][]string{}
		for _, f := range m.Functions {
			binder.modules[f.Name] = append(binder.modules[f.Name], m.ID)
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
func (binder *portBinder) nativeName(module, name string) string {
	if len(binder.modules[name]) == 1 {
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
// the name has one address, else the qualified name of the module that gives
// it, with the address appended where that module gives two.
func portDataLabels(bindings []portBinding) map[portBinding]string {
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
		case len(addresses[binding.name]) == 1:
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

// portObject is one compiled object's global symbols by C name: those it
// defines, those it uses, and those its code calls or jumps to.
type portObject struct {
	prefix  string // what the object puts before a C name: "_" in 32-bit COFF
	defined []string
	used    []string
	called  map[string]bool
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
	object := &portObject{called: map[string]bool{}}
	for _, symbol := range symbols {
		kind := elf.ST_TYPE(symbol.Info)
		if symbol.Name == "" || elf.ST_BIND(symbol.Info) == elf.STB_LOCAL || kind == elf.STT_SECTION || kind == elf.STT_FILE {
			continue
		}
		if symbol.Section == elf.SHN_UNDEF {
			object.used = append(object.used, symbol.Name)
		} else {
			object.defined = append(object.defined, symbol.Name)
		}
	}
	for _, section := range file.Sections {
		if section.Type != elf.SHT_REL {
			continue
		}
		data, err := section.Data()
		if err != nil {
			return nil, err
		}
		for offset := 0; offset+8 <= len(data); offset += 8 {
			info := file.ByteOrder.Uint32(data[offset+4:])
			index, kind := int(info>>8), elf.R_386(info&0xff)
			if (kind == elf.R_386_PC32 || kind == elf.R_386_PLT32) && index > 0 && index <= len(symbols) {
				object.called[symbols[index-1].Name] = true
			}
		}
	}
	return object, nil
}

func readCOFFPortObject(r io.ReaderAt) (*portObject, error) {
	const (
		classExternal = 2    // IMAGE_SYM_CLASS_EXTERNAL
		relocRel32    = 0x14 // IMAGE_REL_I386_REL32
	)
	file, err := pe.NewFile(r)
	if err != nil {
		return nil, err
	}
	object := &portObject{prefix: "_", called: map[string]bool{}}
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
		for _, reloc := range section.Relocs {
			if reloc.Type != relocRel32 || int(reloc.SymbolTableIndex) >= len(names) {
				continue
			}
			if cname, isC := strings.CutPrefix(names[reloc.SymbolTableIndex], object.prefix); isC {
				object.called[cname] = true
			}
		}
	}
	return object, nil
}

// portRow is one function row of target/ whose source the port compiles.
type portRow struct {
	module *moduleSpec
	f      *functionSpec
	source string
}

// portLink is what bindPort found for one target.
type portLink struct {
	copies    int
	qualified int // copies under their module's name
	labels    map[string]uint32
	traps     map[string]string // symbol: what the trap says
	waiting   map[string][]string
	runtime   []string
}

// Kinds of calls whose bodies are not in the port yet, for the report.
const (
	portWaitsPSYZ    = "Psy-Q functions, which PSY-Z gives (C4)"
	portWaitsTwin    = "routines in assembly, which wait for their C twins (C1, C2)"
	portWaitsPending = "functions of the sources " + portPath + " lists (C3)"
)

// bindPort gives each function row whose source compiled its own copy of the
// source's object in dir/rows/<module>/<name>.o, with the names bound for
// that row, and writes dir/link: the globals at their PS1 addresses
// (globals.ld), the traps (traps.c) and what still has no body (report.txt).
// It fails on a name that nothing binds, on a call bound to a global, and on
// a name two copies define.
func (p project) bindPort(config *projectConfig, dir string, pending map[string]bool, jobs int) (*portLink, error) {
	objectSources, err := p.portObjectSources(dir)
	if err != nil {
		return nil, err
	}
	objects := map[string]string{}
	for object, source := range objectSources {
		if !pending[source] && strings.HasSuffix(source, ".c") {
			objects[source] = filepath.Join(dir, object)
		}
	}
	var rows []portRow
	served := map[string]int{}
	for _, m := range config.Modules {
		for index := range m.Functions {
			f := &m.Functions[index]
			source := m.sourceOf(f)
			if f.Asm != "" || filepath.Ext(source) != ".c" || strings.HasPrefix(source, psyqLibraryDir) || pending[source] {
				continue
			}
			if _, ok := objects[source]; !ok {
				return nil, fmt.Errorf("%s: no object of %s in %s", m.ID, source, p.relative(dir))
			}
			rows = append(rows, portRow{m, f, source})
			served[source]++
		}
	}
	needed := map[string]string{}
	for _, row := range rows {
		needed[row.source] = objects[row.source]
	}
	read, err := readPortObjects(needed, jobs)
	if err != nil {
		return nil, err
	}
	binder := newPortBinder(config)
	link := &portLink{labels: map[string]uint32{}, traps: map[string]string{}, waiting: map[string][]string{}}
	var problems []string
	bound := make([]map[string]portBinding, len(rows))
	var data []portBinding
	runtime := map[string]bool{}
	for index, row := range rows {
		object := read[row.source]
		bindings := map[string]portBinding{}
		for _, name := range object.used {
			// A __ name is one the port's compiler emits on its own (mingw's
			// __main in main, its stack probe), never one the source names:
			// its runtime, not MAIN's __main, which runs the PS1's
			// constructors.
			if strings.HasPrefix(name, "__") {
				runtime[name] = true
				continue
			}
			binding, ok := binder.bind(row.module, row.f, name)
			if !ok {
				if compilerEmitted(name) {
					runtime[name] = true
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
		if served[row.source] > 1 && len(object.defined) > 1 {
			problems = append(problems, fmt.Sprintf("%s defines %s besides %s, and serves %d rows", row.source,
				strings.Join(slices.DeleteFunc(slices.Clone(object.defined), func(s string) bool { return s == row.f.sourceSymbol() }), ", "),
				row.f.sourceSymbol(), served[row.source]))
		}
		bound[index] = bindings
	}
	labels := portDataLabels(data)
	defined := map[string]string{}
	define := func(name, by string) {
		if previous, ok := defined[name]; ok && previous != by {
			problems = append(problems, fmt.Sprintf("%s is defined by %s and by %s", name, previous, by))
		}
		defined[name] = by
	}
	copies := make([]portObjectCopy, len(rows))
	waiting := map[string]map[string]bool{}
	for index, row := range rows {
		object := read[row.source]
		native := binder.nativeName(row.module.ID, row.f.Name)
		if native != row.f.Name {
			link.qualified++
		}
		by := row.module.ID + " " + row.f.Name
		renames := map[string]string{}
		if symbol := row.f.sourceSymbol(); symbol != native {
			renames[symbol] = native
		}
		for _, name := range object.defined {
			if name == row.f.sourceSymbol() {
				define(native, by)
			} else {
				define(name, by)
			}
		}
		for name, binding := range bound[index] {
			var target string
			switch binding.kind {
			case portFunction:
				target = binder.nativeName(binding.module, binding.name)
				callee := config.byID[binding.module].function(binding.name)
				switch source := config.byID[binding.module].sourceOf(callee); {
				case strings.HasPrefix(source, psyqLibraryDir):
					addWaiting(waiting, portWaitsPSYZ, target)
				case callee.Asm != "":
					addWaiting(waiting, portWaitsTwin, target)
				case pending[source]:
					addWaiting(waiting, portWaitsPending, target)
				}
			case portData:
				target = labels[binding]
				link.labels[target] = binding.addr
			case portTrap:
				target = portTrapSymbol(row.module.ID, name)
				link.traps[target] = fmt.Sprintf("%s calls %s, a function of %s, which is never in RAM with it (QUIRKS.md)",
					row.module.ID, binding.name, binding.module)
			}
			if target != name {
				renames[name] = target
			}
		}
		copies[index] = portObjectCopy{
			object:  objects[row.source],
			copy:    filepath.Join(dir, "rows", row.module.ID, row.f.Name+".o"),
			renames: portRenameLines(object.prefix, renames),
		}
	}
	for label := range link.labels {
		define(label, "link/globals.ld")
	}
	for trap := range link.traps {
		define(trap, "link/traps.c")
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
	for name := range runtime {
		link.runtime = append(link.runtime, name)
	}
	sort.Strings(link.runtime)
	link.copies = len(copies)
	objcopy, err := cmakeCacheValue(dir, "CMAKE_OBJCOPY")
	if err != nil {
		return nil, err
	}
	if err := copyPortObjects(objcopy, copies, jobs); err != nil {
		return nil, err
	}
	prefix := ""
	if len(rows) > 0 {
		prefix = read[rows[0].source].prefix
	}
	for name, data := range map[string][]byte{
		"globals.ld": portGlobalsScript(prefix, link.labels),
		"traps.c":    portTrapsSource(prefix, link.traps),
		"report.txt": portLinkReport(filepath.Base(dir), link),
	} {
		if err := writeFileIfChanged(filepath.Join(dir, "link", name), data); err != nil {
			return nil, err
		}
	}
	return link, nil
}

func addWaiting(waiting map[string]map[string]bool, kind, name string) {
	if waiting[kind] == nil {
		waiting[kind] = map[string]bool{}
	}
	waiting[kind][name] = true
}

// readPortObjects reads each source's object, jobs at a time.
func readPortObjects(objects map[string]string, jobs int) (map[string]*portObject, error) {
	sources := make([]string, 0, len(objects))
	for source := range objects {
		sources = append(sources, source)
	}
	sort.Strings(sources)
	read := make([]*portObject, len(sources))
	errs := make([]error, len(sources))
	work := make(chan int)
	var wait sync.WaitGroup
	for worker := 0; worker < max(jobs, 1); worker++ {
		wait.Add(1)
		go func() {
			defer wait.Done()
			for index := range work {
				read[index], errs[index] = readPortObject(objects[sources[index]])
			}
		}()
	}
	for index := range sources {
		work <- index
	}
	close(work)
	wait.Wait()
	if err := errors.Join(errs...); err != nil {
		return nil, err
	}
	result := make(map[string]*portObject, len(sources))
	for index, source := range sources {
		result[source] = read[index]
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

// portObjectCopy is one row's copy of its source's object, and its renames.
type portObjectCopy struct {
	object, copy string
	renames      []byte
}

// copyPortObjects writes each copy whose renames changed, or whose object is
// newer, jobs at a time.
func copyPortObjects(objcopy string, copies []portObjectCopy, jobs int) error {
	errs := make([]error, len(copies))
	work := make(chan int)
	var wait sync.WaitGroup
	for worker := 0; worker < max(jobs, 1); worker++ {
		wait.Add(1)
		go func() {
			defer wait.Done()
			for index := range work {
				errs[index] = copyPortObject(objcopy, copies[index])
			}
		}()
	}
	for index := range copies {
		work <- index
	}
	close(work)
	wait.Wait()
	return errors.Join(errs...)
}

func copyPortObject(objcopy string, c portObjectCopy) error {
	syms := strings.TrimSuffix(c.copy, ".o") + ".syms"
	previous, err := os.ReadFile(syms)
	fresh := err == nil && bytes.Equal(previous, c.renames)
	if fresh {
		object, err := os.Stat(c.object)
		if err != nil {
			return err
		}
		copied, err := os.Stat(c.copy)
		fresh = err == nil && !object.ModTime().After(copied.ModTime())
	}
	if fresh {
		return nil
	}
	if err := writeFileIfChanged(syms, c.renames); err != nil {
		return err
	}
	output, err := exec.Command(objcopy, "--redefine-syms="+syms, c.object, c.copy).CombinedOutput()
	if err != nil {
		return fmt.Errorf("%s %s: %w\n%s", filepath.Base(objcopy), c.copy, err, output)
	}
	return nil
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

// portTrapsSource is the C of the traps: each stops the game with the call
// that reached it.
func portTrapsSource(prefix string, traps map[string]string) []byte {
	symbols := make([]string, 0, len(traps))
	for symbol := range traps {
		symbols = append(symbols, symbol)
	}
	sort.Strings(symbols)
	var out bytes.Buffer
	out.WriteString("/* Written by make build EDITION=port from target/: a trap for each function\n" +
		" * a module names in a module never in RAM with it, which stops the game. */\n" +
		"void port_trap(const char *call) __attribute__((noreturn));\n")
	for index, symbol := range symbols {
		fmt.Fprintf(&out, "\nvoid trap_%d(void) __asm__(\"%s%s\");\nvoid trap_%d(void) {\n    port_trap(\"%s\");\n}\n",
			index, prefix, symbol, index, traps[symbol])
	}
	return out.Bytes()
}

// portLinkReport says what bindPort did for a target and what has no body
// in the port yet.
func portLinkReport(target string, link *portLink) []byte {
	var out bytes.Buffer
	fmt.Fprintf(&out, "# Written by make build EDITION=port from target/: the names of the port's\n# link for %s.\n\n", target)
	fmt.Fprintf(&out, "function copies: %d (%d under their module's name)\n", link.copies, link.qualified)
	fmt.Fprintf(&out, "globals at their PS1 addresses: %d\n", len(link.labels))
	fmt.Fprintf(&out, "traps: %d\n", len(link.traps))
	for _, kind := range []string{portWaitsPSYZ, portWaitsTwin, portWaitsPending} {
		fmt.Fprintf(&out, "\n%s: %d\n", kind, len(link.waiting[kind]))
		for _, name := range link.waiting[kind] {
			fmt.Fprintf(&out, "  %s\n", name)
		}
	}
	fmt.Fprintf(&out, "\ncompiler runtime: %d\n", len(link.runtime))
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
