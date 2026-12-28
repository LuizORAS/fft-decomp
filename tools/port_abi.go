// port_abi.go checks that the game's code and PSY-Z lay out alike each type
// both define. The game's code sees the Psy-Q libraries through
// include/psx's headers and PSY-Z's code through its own, and a type the two
// lay out differently passes its fields apart, as PSY-Z's primitives, with a
// pointer for their tag, did before its PS1 mode. So make build EDITION=port
// writes, for each target, a probe of each side's headers
// (build/<edition>/<target>/abi), builds each with that side's flags and
// every type in its debug information, and compares each type both name: its
// size, and each scalar it holds by its bit offset, its bits and its kind.
// Field names are not compared: include/psx names a field the game never
// uses _unknown_XX. A plain char is a char on both sides, though the game's
// code is compiled with it unsigned, as on the PS1, and PSY-Z with it
// signed: that is the flag's, for every char, not the type's.
package main

import (
	"debug/dwarf"
	"debug/elf"
	"debug/pe"
	"fmt"
	"os"
	"path/filepath"
	"slices"
	"sort"
	"strings"
)

const (
	portABIDir     = "abi"
	psyzIncludeDir = "external/psyz/psyz/include"
)

// portABIProbe is one side's probe: the CMake target that builds it, a
// shared library of that name, from abi/<source>.
type portABIProbe struct {
	target, source, side string
}

var portABIProbes = []portABIProbe{
	{"fft_abi_game", "game.c", "include/psx"},
	{"fft_abi_psyz", "psyz.c", "PSY-Z"},
}

// portABIViews are the types include/psx splits otherwise than PSY-Z over
// the same bytes, each with why: the check still fails on one whose bytes
// differ, or that no longer differs.
var portABIViews = map[string]string{
	"DR_MOVE":         "the game names the 16-bit halves of the move's last three words, which PSY-Z's keeps whole (code[2] to code[4])",
	"struct DIRENTRY": "include/psx names the first word (head) of the last 8 bytes, which PSY-Z's keeps whole (system[8]); the game's code reads neither",
}

// portABIWideViews are the types the two sides may lay out apart in a 64-bit
// program, each with why.
var portABIWideViews = map[string]string{
	"va_list":              portABIOwnArguments,
	"__builtin_va_list":    portABIOwnArguments,
	"struct __va_list_tag": portABIOwnArguments,
}

const portABIOwnArguments = "each side reads its own functions' arguments, and passes no list of them to the other"

// portABISources returns the probes' sources: the game's includes each
// header of include/psx but the register views (abi) and the instructions
// written in line (inline), and PSY-Z's each of its own headers of the same
// name.
func (p project) portABISources() (map[string][]byte, error) {
	entries, err := os.ReadDir(filepath.Join(p.root, "include", "psx"))
	if err != nil {
		return nil, err
	}
	var game, psyz []string
	for _, entry := range entries {
		name := entry.Name()
		if !strings.HasSuffix(name, ".h") || strings.Contains(name, "abi") || strings.Contains(name, "inline") {
			continue
		}
		game = append(game, "psx/"+name)
		if _, err := os.Stat(filepath.Join(p.root, psyzIncludeDir, name)); err == nil {
			psyz = append(psyz, name)
		}
	}
	if len(psyz) == 0 {
		return nil, fmt.Errorf("%s has no header of a name include/psx has", psyzIncludeDir)
	}
	probe := func(what string, headers []string) []byte {
		var out strings.Builder
		out.WriteString("/* Written by make build EDITION=port (tools/port_abi.go): " + what + ",\n")
		out.WriteString(" * whose types it compares with the other side's. */\n")
		for _, header := range headers {
			out.WriteString("#include \"" + header + "\"\n")
		}
		return []byte(out.String())
	}
	return map[string][]byte{
		"game.c": probe("the headers of include/psx the game's code sees", game),
		"psyz.c": probe("PSY-Z's headers of the names include/psx has", psyz),
	}, nil
}

// writePortABISources writes the probes into dir, before CMake's configure
// step, which needs them.
func (p project) writePortABISources(dir string) error {
	sources, err := p.portABISources()
	if err != nil {
		return err
	}
	for name, data := range sources {
		if err := writeFileIfChanged(filepath.Join(dir, portABIDir, name), data); err != nil {
			return err
		}
	}
	return nil
}

// portABIScalar is one scalar a type holds: its first bit from the type's
// start, its bits and its kind (s4 a signed 4-byte integer, u1, c1 a plain
// char, f8, p4 a pointer, e4 an enum, u: an unsigned bit-field, whose
// storage unit's type the layout does not depend on once its bit is known),
// with its field's path for the report.
type portABIScalar struct {
	bit, bits int64
	kind      string
	path      string
}

// portABIScalars appends the scalars of t, at base bytes from the outer
// type's start.
func portABIScalars(t dwarf.Type, base int64, path string, out []portABIScalar) []portABIScalar {
	switch t := t.(type) {
	case *dwarf.TypedefType:
		return portABIScalars(t.Type, base, path, out)
	case *dwarf.QualType:
		return portABIScalars(t.Type, base, path, out)
	case *dwarf.StructType:
		if t.Incomplete {
			return append(out, portABIScalar{base * 8, 0, t.Kind + " incomplete", path})
		}
		for _, field := range t.Field {
			name := path + "." + field.Name
			if field.BitSize == 0 {
				out = portABIScalars(field.Type, base+field.ByteOffset, name, out)
				continue
			}
			kind := portABIScalars(field.Type, 0, "", nil)[0].kind[:1] + ":"
			// DWARF 5 gives the bit from the struct's start; DWARF 2 to 4 the
			// bit from the top of a storage unit of ByteSize bytes.
			bit := base*8 + field.DataBitOffset
			if field.ByteSize != 0 {
				bit = (base+field.ByteOffset)*8 + field.ByteSize*8 - field.BitOffset - field.BitSize
			}
			out = append(out, portABIScalar{bit, field.BitSize, kind, name})
		}
		return out
	case *dwarf.ArrayType:
		element := t.Type.Size()
		for i := int64(0); i < t.Count; i++ {
			out = portABIScalars(t.Type, base+i*element, fmt.Sprintf("%s[%d]", path, i), out)
		}
		return out
	case *dwarf.PtrType:
		return append(out, portABIScalar{base * 8, t.Size() * 8, fmt.Sprintf("p%d", t.Size()), path})
	case *dwarf.EnumType:
		return append(out, portABIScalar{base * 8, t.Size() * 8, fmt.Sprintf("e%d", t.Size()), path})
	case *dwarf.CharType:
		return append(out, portABIScalar{base * 8, 8, portABICharKind(t.Name, "s1"), path})
	case *dwarf.UcharType:
		return append(out, portABIScalar{base * 8, 8, portABICharKind(t.Name, "u1"), path})
	case *dwarf.IntType, *dwarf.BoolType:
		return append(out, portABIScalar{base * 8, t.Size() * 8, fmt.Sprintf("s%d", t.Size()), path})
	case *dwarf.UintType:
		return append(out, portABIScalar{base * 8, t.Size() * 8, fmt.Sprintf("u%d", t.Size()), path})
	case *dwarf.FloatType:
		return append(out, portABIScalar{base * 8, t.Size() * 8, fmt.Sprintf("f%d", t.Size()), path})
	}
	return append(out, portABIScalar{base * 8, t.Size() * 8, strings.TrimPrefix(fmt.Sprintf("%T", t), "*dwarf."), path})
}

// portABICharKind is a char's kind: c1 for a plain char, whatever its
// signedness.
func portABICharKind(name, kind string) string {
	if name == "char" {
		return "c1"
	}
	return kind
}

// portABILayout is a type's size and its scalars in bit order; a union's
// members overlap, so one scalar several of them hold at one place counts
// once.
func portABILayout(t dwarf.Type) (int64, []portABIScalar) {
	scalars := portABIScalars(t, 0, "", nil)
	sort.SliceStable(scalars, func(i, j int) bool {
		a, b := scalars[i], scalars[j]
		if a.bit != b.bit {
			return a.bit < b.bit
		}
		if a.bits != b.bits {
			return a.bits < b.bits
		}
		return a.kind < b.kind
	})
	var out []portABIScalar
	for _, scalar := range scalars {
		if n := len(out); n > 0 && out[n-1].bit == scalar.bit && out[n-1].bits == scalar.bits && out[n-1].kind == scalar.kind {
			continue
		}
		out = append(out, scalar)
	}
	return t.Size(), out
}

// portABIDifferences returns how b's layout, PSY-Z's, differs from a's, the
// game's, a line each, or nothing when they agree. In a 64-bit program (wide)
// the game's pointers have 4 bytes and PSY-Z's 8: a type that is a pointer is
// passed in a register, which holds either, and a record of PSY-Z's holds a
// pointer of the game's as a word (PSYZ_WORD_POINTER).
func portABIDifferences(a, b dwarf.Type, sideA, sideB string, wide bool) []string {
	if wide && portABIPointer(a) && portABIPointer(b) {
		return nil
	}
	sizeA, scalarsA := portABILayout(a)
	sizeB, scalarsB := portABILayout(b)
	var lines []string
	if sizeA != sizeB {
		lines = append(lines, fmt.Sprintf("%d bytes in %s, %d in %s", sizeA, sideA, sizeB, sideB))
	}
	describe := func(s portABIScalar) string {
		path := s.path
		if path == "" {
			path = "the whole"
		}
		return fmt.Sprintf("%s (%s, %d bits)", strings.TrimPrefix(path, "."), s.kind, s.bits)
	}
	i, j := 0, 0
	for i < len(scalarsA) || j < len(scalarsB) {
		switch {
		case j == len(scalarsB) || i < len(scalarsA) && scalarsA[i].bit < scalarsB[j].bit:
			lines = append(lines, fmt.Sprintf("bit %d: %s only in %s", scalarsA[i].bit, describe(scalarsA[i]), sideA))
			i++
		case i == len(scalarsA) || scalarsB[j].bit < scalarsA[i].bit:
			lines = append(lines, fmt.Sprintf("bit %d: %s only in %s", scalarsB[j].bit, describe(scalarsB[j]), sideB))
			j++
		default:
			word := wide && scalarsA[i].kind == "p4" && scalarsB[j].kind == "u4"
			if scalarsA[i].bits != scalarsB[j].bits || scalarsA[i].kind != scalarsB[j].kind && !word {
				lines = append(lines, fmt.Sprintf("bit %d: %s in %s, %s in %s", scalarsA[i].bit, describe(scalarsA[i]), sideA, describe(scalarsB[j]), sideB))
			}
			i++
			j++
		}
	}
	return lines
}

// portABIPointer reports whether t is a pointer, by whatever name.
func portABIPointer(t dwarf.Type) bool {
	for {
		typedef, ok := t.(*dwarf.TypedefType)
		if !ok {
			_, ok = t.(*dwarf.PtrType)
			return ok
		}
		t = typedef.Type
	}
}

// portABIInteger reports whether kind is a whole integer's: s, u, c or e and
// its bytes.
func portABIInteger(kind string) bool {
	return len(kind) >= 2 && strings.ContainsRune("suce", rune(kind[0])) && kind[1] >= '1' && kind[1] <= '9'
}

// portABISameBytes reports whether a and b hold the same bytes split
// otherwise: the same size, the same scalars other than whole integers, and
// the same bits in runs of whole integers, a 4-byte pointer of a 64-bit
// program's (wide) being a word (portABIDifferences).
func portABISameBytes(a, b dwarf.Type, wide bool) bool {
	runs := func(t dwarf.Type) (int64, []portABIScalar) {
		size, scalars := portABILayout(t)
		var out []portABIScalar
		for _, scalar := range scalars {
			if !portABIInteger(scalar.kind) && !(wide && scalar.kind == "p4") {
				out = append(out, portABIScalar{scalar.bit, scalar.bits, scalar.kind, ""})
				continue
			}
			if n := len(out); n > 0 && out[n-1].kind == "integer" && out[n-1].bit+out[n-1].bits == scalar.bit {
				out[n-1].bits += scalar.bits
				continue
			}
			out = append(out, portABIScalar{scalar.bit, scalar.bits, "integer", ""})
		}
		return size, out
	}
	sizeA, runsA := runs(a)
	sizeB, runsB := runs(b)
	if sizeA != sizeB || len(runsA) != len(runsB) {
		return false
	}
	for i := range runsA {
		if runsA[i] != runsB[i] {
			return false
		}
	}
	return true
}

// portABITypes reads the types a probe's library names in its probe's own
// compilation unit: each typedef, and each struct, union and enum by its
// tag.
func portABITypes(program, source string) (map[string]dwarf.Type, error) {
	data, err := portDebugInformation(program)
	if err != nil {
		return nil, err
	}
	reader := data.Reader()
	types := map[string]dwarf.Type{}
	for {
		unit, err := reader.Next()
		if err != nil {
			return nil, fmt.Errorf("%s: %w", program, err)
		}
		if unit == nil {
			break
		}
		if unit.Tag != dwarf.TagCompileUnit {
			reader.SkipChildren()
			continue
		}
		name, _ := unit.Val(dwarf.AttrName).(string)
		if filepath.Base(filepath.FromSlash(name)) != source {
			reader.SkipChildren()
			continue
		}
		for {
			entry, err := reader.Next()
			if err != nil {
				return nil, fmt.Errorf("%s: %w", program, err)
			}
			if entry == nil || entry.Tag == 0 {
				break
			}
			if entry.Children {
				reader.SkipChildren()
			}
			name, _ := entry.Val(dwarf.AttrName).(string)
			key := ""
			switch entry.Tag {
			case dwarf.TagTypedef:
				key = name
			case dwarf.TagStructType:
				key = "struct " + name
			case dwarf.TagUnionType:
				key = "union " + name
			case dwarf.TagEnumerationType:
				key = "enum " + name
			}
			if name == "" || key == "" {
				continue
			}
			if declaration, _ := entry.Val(dwarf.AttrDeclaration).(bool); declaration {
				continue
			}
			t, err := data.Type(entry.Offset)
			if err != nil {
				return nil, fmt.Errorf("%s: %s: %w", program, key, err)
			}
			types[key] = t
		}
		return types, nil
	}
	return nil, fmt.Errorf("%s has no compilation unit of %s", program, source)
}

// checkPortABI builds the probes in dir, compares the layout of each type
// both sides define and writes abi/report.txt; it fails on a type laid out
// differently.
func (p project) checkPortABI(dir, target string, jobs int) error {
	var targets []string
	for _, probe := range portABIProbes {
		targets = append(targets, probe.target)
	}
	log := filepath.Join(dir, "abi.log")
	if failed, err := p.runPortBuild(dir, "abi.log", jobs, targets...); err != nil || len(failed) > 0 {
		if err == nil {
			err = fmt.Errorf("failed on %s", strings.Join(failed, ", "))
		}
		return fmt.Errorf("port %s: the probes of the types the game's code and PSY-Z both define do not build (%s): %v", target, p.relative(log), err)
	}
	wide := portTargetWide(target)
	var sides [2]map[string]dwarf.Type
	for i, probe := range portABIProbes {
		library := filepath.Join(dir, probe.target+".so")
		if _, err := os.Stat(library); err != nil {
			library = filepath.Join(dir, probe.target+".dll")
		}
		types, err := portABITypes(library, probe.source)
		if err != nil {
			return fmt.Errorf("port %s: %w", target, err)
		}
		sides[i] = types
	}
	var common []string
	for name := range sides[0] {
		if _, ok := sides[1][name]; ok {
			common = append(common, name)
		}
	}
	sort.Strings(common)
	var report strings.Builder
	fmt.Fprintf(&report, "The types both include/psx (the game's code) and PSY-Z define, as %s builds them: %d.\n", target, len(common))
	var differ, views []string
	for _, name := range common {
		lines := portABIDifferences(sides[0][name], sides[1][name], portABIProbes[0].side, portABIProbes[1].side, wide)
		why, view := portABIViews[name]
		if why, ok := portABIWideViews[name]; ok && wide {
			fmt.Fprintf(&report, "%s: not compared: %s\n", name, why)
			continue
		}
		switch {
		case len(lines) == 0 && !view:
			fmt.Fprintf(&report, "%s: the same\n", name)
			continue
		case len(lines) == 0:
			differ = append(differ, name)
			fmt.Fprintf(&report, "%s: the same, though portABIViews lists it\n", name)
			continue
		case view && portABISameBytes(sides[0][name], sides[1][name], wide):
			views = append(views, name)
			fmt.Fprintf(&report, "%s: the same bytes, split otherwise: %s\n", name, why)
		default:
			differ = append(differ, name)
			fmt.Fprintf(&report, "%s: differs\n", name)
		}
		for _, line := range lines {
			fmt.Fprintf(&report, "  %s\n", line)
		}
	}
	for name := range portABIViews {
		if _, ok := sides[0][name]; !ok {
			differ = append(differ, name)
			fmt.Fprintf(&report, "%s: listed in portABIViews, but include/psx does not define it\n", name)
		} else if _, ok := sides[1][name]; !ok {
			differ = append(differ, name)
			fmt.Fprintf(&report, "%s: listed in portABIViews, but PSY-Z does not define it\n", name)
		}
	}
	reportPath := filepath.Join(dir, portABIDir, "report.txt")
	if err := writeFileIfChanged(reportPath, []byte(report.String())); err != nil {
		return err
	}
	if len(common) == 0 {
		return fmt.Errorf("port %s: no type both include/psx and PSY-Z define: the probes read nothing (%s)", target, p.relative(reportPath))
	}
	if len(differ) > 0 {
		return fmt.Errorf("port %s: %d of the %d types both include/psx and PSY-Z define are laid out differently, so the game's code and PSY-Z would read their fields apart, or portABIViews lists one wrong: %s (%s)",
			target, len(differ), len(common), strings.Join(differ, ", "), p.relative(reportPath))
	}
	fmt.Printf("port %s: the %d types both include/psx and PSY-Z define are laid out alike, %d of them split otherwise over the same bytes (%s)\n",
		target, len(common), len(views), p.relative(reportPath))
	return nil
}

// portWideValue reports whether a value of type t, or what it points to when
// pointed, takes 8 bytes: a 64-bit integer, as PSY-Z's long is on 64-bit
// Linux, a pointer in memory, or a double.
func portWideValue(t dwarf.Type, pointed bool) bool {
	switch t := t.(type) {
	case *dwarf.TypedefType:
		return portWideValue(t.Type, pointed)
	case *dwarf.QualType:
		return portWideValue(t.Type, pointed)
	case *dwarf.PtrType:
		return pointed && t.Size() > 4 || portWideValue(t.Type, true)
	case *dwarf.IntType, *dwarf.UintType, *dwarf.EnumType, *dwarf.FloatType:
		return t.Size() > 4
	}
	return false
}

// portWideFunctionsRead are the functions of the game whose C computes in 8
// signed bytes for 64-bit Windows, each read and found to give the PS1's
// result.
var portWideFunctionsRead = map[string]string{
	"battle_util_cross_product_q12": "64-bit products, as on the PS1",
	"battle_util_mul_div_s64":       "a 64-bit product, as on the PS1",
	"world_util_cross_product_q12":  "64-bit products, as on the PS1",
	"world_util_mul_div_s64":        "a 64-bit product, as on the PS1",
	"StFreeRing":                    "two addresses in the stream's ring, their difference divided",
	"main_heap_free":                "two addresses in the RAM, their difference cut to 32 bits before the shift",
	"main_heap_reserve_at":          "two addresses in the RAM, their difference divided",
	"suzuki_sound_alloc":            "two addresses in the RAM, their difference cut to 32 bits before the comparison",
}

// portWideComputed returns the functions of a compiler's first tree
// (-fdump-tree-original) that compute in 8 signed bytes, with the line.
func portWideComputed(tree []byte) map[string]string {
	computed := map[string]string{}
	function := ""
	for line := range strings.Lines(string(tree)) {
		if rest, ok := strings.CutPrefix(line, ";; Function "); ok {
			function, _, _ = strings.Cut(strings.TrimSpace(rest), " ")
		} else if strings.Contains(line, "(long long int)") && computed[function] == "" {
			computed[function] = strings.TrimSpace(line)
		}
	}
	return computed
}

// checkPortPointerDifferences checks that no function of the game but
// portWideFunctionsRead subtracts pointers, or computes otherwise, in 8 signed
// bytes. GCC gives such a difference 8 bytes for 64-bit Windows, with 4-byte
// pointers too, and 4 on the PS1 and the other targets: compared with an
// unsigned word or shifted, a negative one gives another result there. A cast
// to 32 bits in the source gives the PS1's.
func (p project) checkPortPointerDifferences(dir, target string) error {
	sources, err := p.portObjectSources(dir)
	if err != nil {
		return err
	}
	trees, found, unread := 0, map[string]bool{}, []string{}
	for object, source := range sources {
		if !strings.HasPrefix(source, "src/") || strings.HasPrefix(source, "src/port/") {
			continue
		}
		paths, err := filepath.Glob(filepath.Join(dir, strings.TrimSuffix(object, ".obj")+".c.*t.original"))
		if err != nil {
			return err
		}
		if len(paths) != 1 {
			return fmt.Errorf("port %s: %d trees of %s beside its object, not one", target, len(paths), source)
		}
		tree, err := os.ReadFile(paths[0])
		if err != nil {
			return err
		}
		trees++
		for function, line := range portWideComputed(tree) {
			found[function] = true
			if portWideFunctionsRead[function] == "" {
				unread = append(unread, fmt.Sprintf("%s: %s: %s", source, function, line))
			}
		}
	}
	if len(unread) > 0 {
		sort.Strings(unread)
		return fmt.Errorf("port %s: functions that compute in 8 bytes what the PS1 computes in 4 (a difference of pointers: cast it to 32 bits, or list the function in portWideFunctionsRead with why):\n  %s",
			target, strings.Join(slices.Compact(unread), "\n  "))
	}
	for function := range portWideFunctionsRead {
		if !found[function] {
			return fmt.Errorf("port %s: portWideFunctionsRead lists %s, which computes nothing in 8 bytes", target, function)
		}
	}
	fmt.Printf("port %s: in %d trees of the game's code, %d functions alone compute in 8 signed bytes, each read (portWideFunctionsRead)\n", target, trees, len(found))
	return nil
}

// portSignature is what a function takes and returns: its debug information's
// types, each parameter's name, and whether it takes more, as printf does.
type portSignature struct {
	result     dwarf.Type
	parameters []dwarf.Type
	names      []string
	variadic   bool
}

// portSignatures reads the definitions of the functions of names in a
// program's debug information, and returns the names it has no definition of
// too.
func portSignatures(program string, names map[string]bool) (map[string]portSignature, []string, error) {
	data, err := portDebugInformation(program)
	if err != nil {
		return nil, nil, err
	}
	found := map[string]portSignature{}
	reader := data.Reader()
	valueType := func(entry *dwarf.Entry) (dwarf.Type, error) {
		offset, ok := entry.Val(dwarf.AttrType).(dwarf.Offset)
		if !ok {
			return &dwarf.VoidType{}, nil
		}
		return data.Type(offset)
	}
	for {
		entry, err := reader.Next()
		if err != nil {
			return nil, nil, fmt.Errorf("%s: %w", program, err)
		}
		if entry == nil {
			break
		}
		if entry.Tag == dwarf.TagCompileUnit || entry.Tag == 0 {
			continue
		}
		name, _ := entry.Val(dwarf.AttrName).(string)
		external, _ := entry.Val(dwarf.AttrExternal).(bool)
		declaration, _ := entry.Val(dwarf.AttrDeclaration).(bool)
		_, again := found[name]
		if entry.Tag != dwarf.TagSubprogram || !names[name] || !external || declaration || again {
			if entry.Children {
				reader.SkipChildren()
			}
			continue
		}
		var signature portSignature
		if signature.result, err = valueType(entry); err != nil {
			return nil, nil, fmt.Errorf("%s: %s: %w", program, name, err)
		}
		for entry.Children {
			child, err := reader.Next()
			if err != nil {
				return nil, nil, fmt.Errorf("%s: %s: %w", program, name, err)
			}
			if child == nil || child.Tag == 0 {
				break
			}
			if child.Children {
				reader.SkipChildren()
			}
			signature.variadic = signature.variadic || child.Tag == dwarf.TagUnspecifiedParameters
			if child.Tag != dwarf.TagFormalParameter {
				continue
			}
			parameter, err := valueType(child)
			if err != nil {
				return nil, nil, fmt.Errorf("%s: %s: %w", program, name, err)
			}
			called, _ := child.Val(dwarf.AttrName).(string)
			signature.parameters = append(signature.parameters, parameter)
			signature.names = append(signature.names, called)
		}
		found[name] = signature
	}
	var missing []string
	for name := range names {
		if _, ok := found[name]; !ok {
			missing = append(missing, name)
		}
	}
	sort.Strings(missing)
	return found, missing, nil
}

// portWideFunctions returns the functions that take or return a value of 8
// bytes, or a pointer to one, with what does.
func portWideFunctions(signatures map[string]portSignature) []string {
	var wide []string
	for name, signature := range signatures {
		if portWideValue(signature.result, false) {
			wide = append(wide, fmt.Sprintf("%s returns %s", name, signature.result))
		}
		for index, parameter := range signature.parameters {
			if portWideValue(parameter, false) {
				wide = append(wide, fmt.Sprintf("%s takes %s %s", name, parameter, signature.names[index]))
			}
		}
	}
	sort.Strings(wide)
	return wide
}

// portPlainType is t without its typedefs and qualifiers.
func portPlainType(t dwarf.Type) dwarf.Type {
	for {
		switch named := t.(type) {
		case *dwarf.TypedefType:
			t = named.Type
		case *dwarf.QualType:
			t = named.Type
		default:
			return t
		}
	}
}

// portBridgeArguments is how many arguments PORT_BRIDGE passes on.
const portBridgeArguments = 7

// portBridgeDifferences returns the functions whose bridge in a 64-bit
// Windows program (src/port/bridge.h) does not pass what they take: more
// arguments than it has, a function to call back that it does not wrap, as
// many arguments as it is given, a value that is no word.
func portBridgeDifferences(signatures map[string]portSignature) []string {
	var differ []string
	for name, signature := range signatures {
		kind := ""
		for index, parameter := range signature.parameters {
			switch plain := portPlainType(parameter).(type) {
			case *dwarf.PtrType:
				// The platform layer takes a function of the game's as such.
				if _, ok := portPlainType(plain.Type).(*dwarf.FuncType); ok && !strings.HasPrefix(name, "port_") {
					kind += fmt.Sprintf("CALLBACK_%d", index+1)
				}
			case *dwarf.StructType, *dwarf.FloatType:
				differ = append(differ, fmt.Sprintf("%s takes %s %s by value", name, parameter, signature.names[index]))
			}
		}
		switch portPlainType(signature.result).(type) {
		case *dwarf.StructType, *dwarf.FloatType:
			differ = append(differ, fmt.Sprintf("%s returns %s by value", name, signature.result))
		}
		if signature.variadic {
			kind += "VARIADIC"
		}
		if kind != portBridgeKinds[name] {
			differ = append(differ, fmt.Sprintf("%s needs a bridge of kind %q and has %q", name, kind, portBridgeKinds[name]))
		}
		if len(signature.parameters) > portBridgeArguments {
			differ = append(differ, fmt.Sprintf("%s takes %d arguments", name, len(signature.parameters)))
		}
	}
	sort.Strings(differ)
	return differ
}

// checkPortPsyzFunctions checks that the functions of PSY-Z the game's code
// calls take and return what that code passes: words of 4 bytes and
// pointers to them. In a 64-bit program an 8-byte integer's upper half is not
// the sign the game's word has, and through a pointer to one PSY-Z would
// write past the game's variable.
func (p project) checkPortPsyzFunctions(dir, target string, link *portLink) error {
	program := filepath.Join(dir, portProgramName)
	if _, err := os.Stat(program + ".exe"); err == nil {
		program += ".exe"
	}
	names := map[string]bool{}
	for _, name := range link.psyq[portPsyqPSYZ] {
		names[name] = true
	}
	for _, renamed := range link.psyq[portPsyqRenamed] {
		_, name, _ := strings.Cut(renamed, ": ")
		names[name] = true
	}
	signatures, missing, err := portSignatures(program, names)
	if err != nil {
		return fmt.Errorf("port %s: %w", target, err)
	}
	if len(missing) > 0 {
		return fmt.Errorf("port %s: no definition in the debug information of %d functions PSY-Z gives the game: %s", target, len(missing), strings.Join(missing, ", "))
	}
	if wide := portWideFunctions(signatures); len(wide) > 0 {
		return fmt.Errorf("port %s: functions PSY-Z gives the game hold values of 8 bytes where the game's code has 4:\n  %s", target, strings.Join(wide, "\n  "))
	}
	fmt.Printf("port %s: the %d functions PSY-Z gives the game take and return values of 4 bytes, or pointers to such\n", target, len(names))
	if len(link.bridges) == 0 {
		return nil
	}
	// The C library's have no debug information, and are few and known.
	bridged := map[string]bool{}
	for _, name := range link.bridges {
		if !slices.Contains(portSystemC, name) && !compilerEmitted(name) {
			bridged[name] = true
		}
	}
	if signatures, missing, err = portSignatures(program, bridged); err != nil {
		return fmt.Errorf("port %s: %w", target, err)
	}
	if len(missing) > 0 {
		return fmt.Errorf("port %s: no definition in the debug information of %d functions the game's code reaches by a bridge: %s", target, len(missing), strings.Join(missing, ", "))
	}
	if differ := portBridgeDifferences(signatures); len(differ) > 0 {
		return fmt.Errorf("port %s: bridges that do not pass what their functions take (portBridgeKinds):\n  %s", target, strings.Join(differ, "\n  "))
	}
	fmt.Printf("port %s: the bridges to %d functions outside the game's code pass what each takes, besides %d of the C library\n",
		target, len(bridged), len(link.bridges)-len(bridged))
	return nil
}

// portDebugInformation reads the DWARF of an ELF or PE file.
func portDebugInformation(program string) (*dwarf.Data, error) {
	if file, err := elf.Open(program); err == nil {
		defer file.Close()
		data, err := file.DWARF()
		if err != nil {
			return nil, fmt.Errorf("%s: %w", program, err)
		}
		return data, nil
	}
	file, err := pe.Open(program)
	if err != nil {
		return nil, fmt.Errorf("%s is neither ELF nor PE", program)
	}
	defer file.Close()
	data, err := file.DWARF()
	if err != nil {
		return nil, fmt.Errorf("%s: %w", program, err)
	}
	return data, nil
}
