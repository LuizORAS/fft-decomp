package main

import (
	"debug/dwarf"
	"os"
	"path/filepath"
	"strings"
	"testing"
)

func abiUint(size int64) dwarf.Type {
	return &dwarf.UintType{BasicType: dwarf.BasicType{CommonType: dwarf.CommonType{ByteSize: size, Name: "unsigned"}}}
}

func abiInt(size int64) dwarf.Type {
	return &dwarf.IntType{BasicType: dwarf.BasicType{CommonType: dwarf.CommonType{ByteSize: size, Name: "int"}}}
}

func abiStruct(kind string, size int64, fields ...*dwarf.StructField) dwarf.Type {
	return &dwarf.StructType{CommonType: dwarf.CommonType{ByteSize: size}, StructName: "s", Kind: kind, Field: fields}
}

func abiTypedef(name string, t dwarf.Type) dwarf.Type {
	return &dwarf.TypedefType{CommonType: dwarf.CommonType{Name: name}, Type: t}
}

// The PS1's tag, a 24-bit address and an 8-bit length in one word, against a
// pointer and a length in two.
func TestPortABITagDiffers(t *testing.T) {
	ps1 := abiTypedef("P_TAG", abiStruct("struct", 8,
		&dwarf.StructField{Name: "addr", Type: abiUint(4), DataBitOffset: 0, BitSize: 24},
		&dwarf.StructField{Name: "len", Type: abiUint(4), DataBitOffset: 24, BitSize: 8},
		&dwarf.StructField{Name: "r0", Type: abiUint(1), ByteOffset: 4},
	))
	wide := abiTypedef("P_TAG", abiStruct("struct", 12,
		&dwarf.StructField{Name: "tag", Type: &dwarf.PtrType{CommonType: dwarf.CommonType{ByteSize: 4}}, ByteOffset: 0},
		&dwarf.StructField{Name: "len", Type: abiUint(4), ByteOffset: 4},
		&dwarf.StructField{Name: "r0", Type: abiUint(1), ByteOffset: 8},
	))
	lines := portABIDifferences(ps1, wide, "game", "PSY-Z", false)
	want := []string{
		"8 bytes in game, 12 in PSY-Z",
		"bit 0: addr (u:, 24 bits) in game, tag (p4, 32 bits) in PSY-Z",
		"bit 24: len (u:, 8 bits) only in game",
		"bit 32: r0 (u1, 8 bits) in game, len (u4, 32 bits) in PSY-Z",
		"bit 64: r0 (u1, 8 bits) only in PSY-Z",
	}
	if strings.Join(lines, "\n") != strings.Join(want, "\n") {
		t.Fatalf("differences:\n%s\nwant:\n%s", strings.Join(lines, "\n"), strings.Join(want, "\n"))
	}
}

// One bit-field as DWARF 5 places it and as DWARF 4 does, from the top of
// its storage unit, with its storage unit's type and the names aside.
func TestPortABIBitFieldForms(t *testing.T) {
	five := abiStruct("struct", 4,
		&dwarf.StructField{Name: "p", Type: abiUint(4), DataBitOffset: 0, BitSize: 24},
		&dwarf.StructField{Name: "num", Type: abiUint(1), DataBitOffset: 24, BitSize: 8},
	)
	four := abiStruct("struct", 4,
		&dwarf.StructField{Name: "_unknown_00", Type: abiUint(4), ByteSize: 4, BitOffset: 8, BitSize: 24},
		&dwarf.StructField{Name: "_unknown_03", Type: abiUint(4), ByteSize: 4, BitOffset: 0, BitSize: 8},
	)
	if lines := portABIDifferences(five, four, "a", "b", false); len(lines) != 0 {
		t.Fatalf("one layout read as two:\n%s", strings.Join(lines, "\n"))
	}
	signed := abiStruct("struct", 4,
		&dwarf.StructField{Name: "p", Type: abiUint(4), DataBitOffset: 0, BitSize: 24},
		&dwarf.StructField{Name: "num", Type: abiInt(4), DataBitOffset: 24, BitSize: 8},
	)
	if lines := portABIDifferences(five, signed, "a", "b", false); strings.Join(lines, "\n") != "bit 24: num (u:, 8 bits) in a, num (s:, 8 bits) in b" {
		t.Fatalf("a signed bit-field against an unsigned one:\n%s", strings.Join(lines, "\n"))
	}
}

// A plain char is a char, signed or not; a signed char is not.
func TestPortABIChars(t *testing.T) {
	plain := func(signed bool) dwarf.Type {
		common := dwarf.CommonType{ByteSize: 1, Name: "char"}
		if signed {
			return &dwarf.ArrayType{CommonType: dwarf.CommonType{ByteSize: 2}, Type: &dwarf.CharType{BasicType: dwarf.BasicType{CommonType: common}}, Count: 2}
		}
		return &dwarf.ArrayType{CommonType: dwarf.CommonType{ByteSize: 2}, Type: &dwarf.UcharType{BasicType: dwarf.BasicType{CommonType: common}}, Count: 2}
	}
	if lines := portABIDifferences(plain(false), plain(true), "a", "b", false); len(lines) != 0 {
		t.Fatalf("a plain char read by its signedness:\n%s", strings.Join(lines, "\n"))
	}
	signedChar := &dwarf.CharType{BasicType: dwarf.BasicType{CommonType: dwarf.CommonType{ByteSize: 1, Name: "signed char"}}}
	unsignedChar := &dwarf.UcharType{BasicType: dwarf.BasicType{CommonType: dwarf.CommonType{ByteSize: 1, Name: "unsigned char"}}}
	if lines := portABIDifferences(signedChar, unsignedChar, "a", "b", false); len(lines) != 1 {
		t.Fatalf("signed char against unsigned char: %q", lines)
	}
}

// DR_MOVE's halves against the SDK's whole words hold the same bytes; a
// pointer where an integer was, or a word moved, does not.
func TestPortABISameBytes(t *testing.T) {
	halves := abiStruct("struct", 8,
		&dwarf.StructField{Name: "tag", Type: abiUint(4)},
		&dwarf.StructField{Name: "sx", Type: abiInt(2), ByteOffset: 4},
		&dwarf.StructField{Name: "sy", Type: abiInt(2), ByteOffset: 6})
	words := abiStruct("struct", 8,
		&dwarf.StructField{Name: "tag", Type: abiUint(4)},
		&dwarf.StructField{Name: "code", Type: abiUint(4), ByteOffset: 4})
	if !portABISameBytes(halves, words, false) {
		t.Fatal("a word's halves read as other bytes")
	}
	pointer := abiStruct("struct", 8,
		&dwarf.StructField{Name: "tag", Type: &dwarf.PtrType{CommonType: dwarf.CommonType{ByteSize: 4}}},
		&dwarf.StructField{Name: "code", Type: abiUint(4), ByteOffset: 4})
	if portABISameBytes(halves, pointer, false) {
		t.Fatal("a pointer read as an integer's bytes")
	}
	gap := abiStruct("struct", 8,
		&dwarf.StructField{Name: "tag", Type: abiUint(4)},
		&dwarf.StructField{Name: "sx", Type: abiInt(2), ByteOffset: 4})
	if portABISameBytes(halves, gap, false) {
		t.Fatal("bytes no field holds read as an integer's")
	}
	incomplete := &dwarf.StructType{CommonType: dwarf.CommonType{ByteSize: 0}, Kind: "struct", Incomplete: true}
	if portABIInteger(portABIScalars(incomplete, 0, "", nil)[0].kind) {
		t.Fatal("an incomplete struct read as an integer")
	}
}

// A signed field against an unsigned one, inside an array, and a union's
// members at one place counted once.
func TestPortABIKindsArraysUnions(t *testing.T) {
	pair := func(second dwarf.Type) dwarf.Type {
		return abiStruct("struct", 4,
			&dwarf.StructField{Name: "a", Type: abiInt(2), ByteOffset: 0},
			&dwarf.StructField{Name: "b", Type: second, ByteOffset: 2})
	}
	array := func(second dwarf.Type) dwarf.Type {
		return &dwarf.ArrayType{CommonType: dwarf.CommonType{ByteSize: 8}, Type: pair(second), Count: 2}
	}
	lines := portABIDifferences(array(abiInt(2)), array(abiUint(2)), "a", "b", false)
	want := "bit 16: [0].b (s2, 16 bits) in a, [0].b (u2, 16 bits) in b\nbit 48: [1].b (s2, 16 bits) in a, [1].b (u2, 16 bits) in b"
	if strings.Join(lines, "\n") != want {
		t.Fatalf("differences:\n%s\nwant:\n%s", strings.Join(lines, "\n"), want)
	}
	union := abiStruct("union", 4,
		&dwarf.StructField{Name: "word", Type: abiUint(4)},
		&dwarf.StructField{Name: "same", Type: abiUint(4)})
	single := abiStruct("struct", 4, &dwarf.StructField{Name: "word", Type: abiUint(4)})
	if lines := portABIDifferences(union, single, "a", "b", false); len(lines) != 0 {
		t.Fatalf("a union's members at one place read apart:\n%s", strings.Join(lines, "\n"))
	}
}

// The game's probe leaves out the register views and the instructions in
// line; PSY-Z's takes its headers of the names include/psx has.
func TestPortABISources(t *testing.T) {
	root := t.TempDir()
	for _, file := range []string{"include/psx/libgpu.h", "include/psx/types.h", "include/psx/gte_inline.h",
		"include/psx/card_abi_inline.h", "include/psx/cpu_return_abi.h", psyzIncludeDir + "/libgpu.h", psyzIncludeDir + "/psyz.h"} {
		path := filepath.Join(root, filepath.FromSlash(file))
		if err := os.MkdirAll(filepath.Dir(path), 0o755); err != nil {
			t.Fatal(err)
		}
		if err := os.WriteFile(path, nil, 0o644); err != nil {
			t.Fatal(err)
		}
	}
	sources, err := project{root: root}.portABISources()
	if err != nil {
		t.Fatal(err)
	}
	includes := func(name string) string {
		var out []string
		for _, line := range strings.Split(string(sources[name]), "\n") {
			if strings.HasPrefix(line, "#include") {
				out = append(out, line)
			}
		}
		return strings.Join(out, "\n")
	}
	if got, want := includes("game.c"), "#include \"psx/libgpu.h\"\n#include \"psx/types.h\""; got != want {
		t.Fatalf("game.c includes:\n%s\nwant:\n%s", got, want)
	}
	if got, want := includes("psyz.c"), "#include \"libgpu.h\""; got != want {
		t.Fatalf("psyz.c includes:\n%s\nwant:\n%s", got, want)
	}
}

// What of a function's values the game's code would pass apart in a 64-bit
// program.
func TestPortWideValue(t *testing.T) {
	pointer := func(to dwarf.Type) dwarf.Type {
		return &dwarf.PtrType{CommonType: dwarf.CommonType{ByteSize: 8}, Type: to}
	}
	for _, test := range []struct {
		what string
		t    dwarf.Type
		wide bool
	}{
		{"int", abiInt(4), false},
		{"long", abiTypedef("s64", abiInt(8)), true},
		{"unsigned long", abiUint(8), true},
		{"void*", pointer(&dwarf.VoidType{}), false},
		{"int*", pointer(abiInt(4)), false},
		{"long*", pointer(abiInt(8)), true},
		{"u_long**", pointer(pointer(abiUint(4))), true},
		{"RECT*", pointer(abiStruct("struct", 8)), false},
	} {
		if got := portWideValue(test.t, false); got != test.wide {
			t.Errorf("%s: %v, want %v", test.what, got, test.wide)
		}
	}
}

// In a 64-bit program the game's pointers have 4 bytes and PSY-Z's 8: a
// record of PSY-Z's holds one as a word, and a type that is a pointer is
// passed in a register.
func TestPortABIWidePointers(t *testing.T) {
	pointer := func(size int64) dwarf.Type {
		return &dwarf.PtrType{CommonType: dwarf.CommonType{ByteSize: size}, Type: &dwarf.VoidType{}}
	}
	record := func(next dwarf.Type) dwarf.Type {
		return abiStruct("struct", 4+next.Size(), &dwarf.StructField{Name: "size", Type: abiInt(4)},
			&dwarf.StructField{Name: "next", Type: next, ByteOffset: 4})
	}
	for _, test := range []struct {
		what       string
		game, psyz dwarf.Type
		wide, same bool
	}{
		{"a word for a pointer", record(pointer(4)), record(abiUint(4)), true, true},
		{"a word for a pointer in a 32-bit program", record(pointer(4)), record(abiUint(4)), false, false},
		{"a signed word for a pointer", record(pointer(4)), record(abiInt(4)), true, false},
		{"a pointer of 8 bytes in a record", record(pointer(4)), record(pointer(8)), true, false},
		{"a callback's type", abiTypedef("CdlCB", pointer(4)), abiTypedef("CdlCB", pointer(8)), true, true},
	} {
		if lines := portABIDifferences(test.game, test.psyz, "game", "PSY-Z", test.wide); (len(lines) == 0) != test.same {
			t.Errorf("%s: %q", test.what, lines)
		}
	}
	if !portABISameBytes(record(pointer(4)), record(abiInt(4)), true) || portABISameBytes(record(pointer(4)), record(abiInt(4)), false) {
		t.Error("the same bytes, a pointer against a signed word")
	}
}
