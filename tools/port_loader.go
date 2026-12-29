// port_loader.go writes the table of the port's loader (src/port/loader.c)
// from target/ and tests the loader. The loader reads the player's disc,
// loads MAIN, and gives each sector of the disc with the port's changes:
// the native address in each data word that holds a function's, and the
// data edits of the edition's options whose switches are on. The table says
// what it needs of the original disc, without its bytes: each file's place
// and size, each module's sha256 and load address, each function row with its
// hash (the rows' order is the one port_loader_native takes), the function
// words and the edits with the hashes of the bytes they replace and their
// switches (build/<edition>/loader_table.c, src/port/loader_table.h).
package main

import (
	"bytes"
	"encoding/hex"
	"fmt"
	"os"
	"os/exec"
	"path/filepath"
	"slices"
	"sort"
	"strings"
)

// portLoaderTableName is the table's file in build/<edition>.
const portLoaderTableName = "loader_table.c"

// portLoaderWord is a data word of a module that holds, on the original
// disc, the address of the function row row.
type portLoaderWord struct {
	addr uint32
	row  int
}

// portLoaderCounts says what the table holds.
type portLoaderCounts struct {
	modules, rows, words, edits, files int
	psyq                               int // function words in Psy-Q's own tables, left out
}

// portLoaderRows numbers every function row of target/ in its order, the
// modules' and then each module's: the number the loader's table and
// port_loader_native give a row.
func portLoaderRows(config *projectConfig) map[string]map[uint32]int {
	rows := map[string]map[uint32]int{}
	count := 0
	for _, m := range config.Modules {
		rows[m.ID] = map[uint32]int{}
		for _, f := range m.Functions {
			rows[m.ID][f.Addr] = count
			count++
		}
	}
	return rows
}

// nameModule is the module whose row a name m uses is, and the address it
// gives: m's own row or import (another module's, when the row names one
// with In), else a linked module's or MAIN's, as resolve finds it.
func (resolver symbolResolver) nameModule(m *moduleSpec, name string) (string, uint32, bool) {
	if module, symbol, ok := splitQualifiedName(name); ok {
		addr, ok := resolver.exported[module][symbol]
		return module, addr, ok
	}
	if addr, ok := resolver.own[m.ID][name]; ok {
		if owner, ok := resolver.owners[m.ID][name]; ok {
			return owner.module, addr, true
		}
		return m.ID, addr, true
	}
	for _, link := range m.Links {
		if addr, ok := resolver.exported[link][name]; ok {
			return link, addr, true
		}
	}
	addr, ok := resolver.exported[mainModuleID][name]
	return mainModuleID, addr, ok
}

// portLoaderWords returns m's relocations that hold the address of a
// function row, by address, and how many it leaves out: those that lie in a
// Psy-Q library's own data (a g_psyq_ row) and hold one of its functions,
// tables PSY-Z replaces, which the port never reads.
func portLoaderWords(config *projectConfig, resolver symbolResolver, rows map[string]map[uint32]int, m *moduleSpec) ([]portLoaderWord, int) {
	data := slices.Clone(m.Data)
	sort.SliceStable(data, func(i, j int) bool { return data[i].Addr < data[j].Addr })
	holder := func(addr uint32) string {
		index := sort.Search(len(data), func(i int) bool { return data[i].Addr > addr }) - 1
		if index < 0 {
			return ""
		}
		return data[index].Name
	}
	var words []portLoaderWord
	left := 0
	for _, relocation := range m.Relocations {
		module, addr, ok := resolver.nameModule(m, relocation.target())
		if !ok {
			continue
		}
		row, ok := rows[module][addr+relocation.Offset]
		if !ok {
			continue
		}
		target := config.byID[module]
		f := target.functionAt(addr + relocation.Offset)
		if source := target.sourceOf(f); strings.HasPrefix(source, psyqLibraryDir) && !portCompilesPsyq(source) && strings.HasPrefix(holder(relocation.Addr), "g_psyq_") {
			left++
			continue
		}
		words = append(words, portLoaderWord{relocation.Addr, row})
	}
	sort.Slice(words, func(i, j int) bool { return words[i].addr < words[j].addr })
	return words, left
}

// functionAt is m's function row that starts at addr, or nil.
func (m *moduleSpec) functionAt(addr uint32) *functionSpec {
	for index := range m.Functions {
		if m.Functions[index].Addr == addr {
			return &m.Functions[index]
		}
	}
	return nil
}

// portLoaderTable is loader_table.c for edition: every module, function row,
// function word, data edit of the edition's options and disc file, and
// where the Psy-Q start-up works on MAIN.
func portLoaderTable(config *projectConfig, edition *buildEdition) ([]byte, portLoaderCounts, error) {
	var counts portLoaderCounts
	if config.Disc == nil {
		return nil, counts, fmt.Errorf("the port's loader needs %s", discLayoutPath)
	}
	mainModule := config.byID[mainModuleID]
	if mainModule == nil {
		return nil, counts, fmt.Errorf("the port's loader needs the module %s", mainModuleID)
	}
	resolver := newSymbolResolver(config)
	rows := portLoaderRows(config)
	hashBytes := func(text, what string, length int) (string, error) {
		value, err := hex.DecodeString(text)
		if err != nil || len(value) < length {
			return "", fmt.Errorf("%s has no hash of %d hex digits (make checksums)", what, length*2)
		}
		return cByteList(value[:length]), nil
	}

	var out bytes.Buffer
	fmt.Fprintf(&out, "/* Written by make build EDITION=%s from target/: what the port's loader\n"+
		" * knows of the original disc (src/port/loader_table.h). */\n#include \"loader_table.h\"\n\n", edition.Name)
	fmt.Fprintf(&out, "const char port_loader_options[] = %s;\n\n", cStringLiteral(strings.Join(edition.Options, " ")))

	var modules, functions, rodata, words bytes.Buffer
	rowCount, rodataCount, wordCount, mainIndex := 0, 0, 0, -1
	for index, m := range config.Modules {
		if m.ID == mainModuleID {
			mainIndex = index
		}
		sum, err := hashBytes(m.SHA256, m.ID, 32)
		if err != nil {
			return nil, counts, err
		}
		moduleWords, left := portLoaderWords(config, resolver, rows, m)
		counts.psyq += left
		fmt.Fprintf(&modules, "    {%s, %s, 0x%08x, %d, %s, %d, %d, %d, %d},\n", cStringLiteral(m.ID), cStringLiteral(m.File), m.Load, m.Size,
			sum, rowCount, len(m.Functions), wordCount, len(moduleWords))
		for _, f := range m.Functions {
			hash, err := hashBytes(f.Hash, m.ID+" "+f.Name, 8)
			if err != nil {
				return nil, counts, err
			}
			fmt.Fprintf(&functions, "    {%s, %d, 0x%08x, %d, %s, %d, %d},\n", cStringLiteral(f.Name), index, f.Addr, f.Size, hash, rodataCount, len(f.Rodata))
			for _, r := range f.Rodata {
				hash, err := hashBytes(r.Hash, fmt.Sprintf("%s %s .rodata at 0x%08x", m.ID, f.Name, r.Addr), 8)
				if err != nil {
					return nil, counts, err
				}
				fmt.Fprintf(&rodata, "    {0x%08x, %d, %s},\n", r.Addr, r.Size, hash)
				rodataCount++
			}
			rowCount++
		}
		for _, word := range moduleWords {
			fmt.Fprintf(&words, "    {0x%08x, %d},\n", word.addr, word.row)
		}
		wordCount += len(moduleWords)
	}
	if mainIndex < 0 {
		return nil, counts, fmt.Errorf("the port's loader needs the module %s", mainModuleID)
	}
	writeCArray(&out, "port_loader_module_t", "port_loader_modules", modules.Bytes(), "{0}")
	fmt.Fprintf(&out, "const int port_loader_module_count = %d;\nconst int port_loader_main = %d;\n\n", len(config.Modules), mainIndex)
	writeCArray(&out, "port_loader_row_t", "port_loader_rows", functions.Bytes(), "{0}")
	fmt.Fprintf(&out, "const int port_loader_row_count = %d;\n\n", rowCount)
	writeCArray(&out, "port_loader_rodata_t", "port_loader_rodata", rodata.Bytes(), "{0}")
	out.WriteString("\n")
	writeCArray(&out, "port_loader_word_t", "port_loader_words", words.Bytes(), "{0}")
	fmt.Fprintf(&out, "const int port_loader_word_count = %d;\n\n", wordCount)

	var edits bytes.Buffer
	editCount := 0
	if config.Edits != nil {
		for _, e := range config.Edits.Edits {
			if !slices.Contains(edition.Options, e.Option) {
				continue
			}
			file, offset := e.File, e.Offset
			if m := config.byID[e.Module]; m != nil {
				file, offset = m.File, uint32(m.offset(e.Addr))
			}
			hash, err := hashBytes(e.Hash, "the edit at "+e.where(), 8)
			if err != nil {
				return nil, counts, err
			}
			inSwitch := -1
			if config.Switches != nil {
				inSwitch = config.Switches.index(e.Switch)
			}
			if inSwitch < 0 {
				return nil, counts, fmt.Errorf("the edit at %s names no switch of %s", e.where(), switchesPath)
			}
			fmt.Fprintf(&out, "static const uint8_t edit_%d[] = %s;\n", editCount, cByteList(e.Bytes))
			fmt.Fprintf(&edits, "    {%s, 0x%x, %d, edit_%d, %s, %s, %s, %d},\n", cStringLiteral(file), offset, len(e.Bytes), editCount, hash,
				cStringLiteral(e.Option), cStringLiteral(e.where()), inSwitch)
			editCount++
		}
	}
	writeCArray(&out, "port_loader_edit_t", "port_loader_edits", edits.Bytes(), "{0}")
	fmt.Fprintf(&out, "const int port_loader_edit_count = %d;\n\n", editCount)

	var files bytes.Buffer
	fileCount := 0
	modulesByFile := discModuleFiles(config)
	for index := range config.Disc.Entries {
		entry := &config.Disc.Entries[index]
		if entry.File == "" {
			continue
		}
		size := 0
		switch {
		case entry.Type == "mixed":
			size = entry.sectors(modulesByFile) * discDataSectorBytes
		case entry.Size != nil:
			size = *entry.Size
		case modulesByFile[entry.File] != nil:
			size = modulesByFile[entry.File].Size
		}
		fmt.Fprintf(&files, "    {%s, %d, %d},\n", cStringLiteral(entry.File), entry.LBA, size)
		fileCount++
	}
	writeCArray(&out, "port_loader_file_t", "port_loader_files", files.Bytes(), "{0}")
	fmt.Fprintf(&out, "const int port_loader_file_count = %d;\n\n", fileCount)

	addresses := map[string]uint32{}
	for _, symbol := range mainModule.Data {
		addresses[symbol.Name] = symbol.Addr
	}
	var crt []string
	for _, name := range []string{"g_psyq_crt_saved_ra", "g_psyq_crt_bss_end", "_ramsize", "_stacksize", "g_psyq_crt_heap_base", "g_psyq_crt_heap_size"} {
		addr, ok := addresses[name]
		if !ok {
			return nil, counts, fmt.Errorf("the port's loader needs %s's data row %s", mainModuleID, name)
		}
		crt = append(crt, fmt.Sprintf("0x%08x", addr))
	}
	fmt.Fprintf(&out, "/* g_psyq_crt_saved_ra, g_psyq_crt_bss_end, _ramsize, _stacksize, g_psyq_crt_heap_base and\n"+
		" * g_psyq_crt_heap_size. */\nconst port_loader_crt_t port_loader_crt = {%s};\n", strings.Join(crt, ", "))

	counts.modules, counts.rows, counts.words, counts.edits, counts.files = len(config.Modules), rowCount, wordCount, editCount, fileCount
	return out.Bytes(), counts, nil
}

// writeCArray writes a C array of type and name from its initializer lines,
// with one empty element when there is none (C has no empty array).
func writeCArray(out *bytes.Buffer, kind, name string, lines []byte, empty string) {
	fmt.Fprintf(out, "const %s %s[] = {\n", kind, name)
	if len(lines) == 0 {
		fmt.Fprintf(out, "    %s,\n", empty)
	}
	out.Write(lines)
	out.WriteString("};\n")
}

// cByteList spells bytes as a C initializer.
func cByteList(values []byte) string {
	fields := make([]string, len(values))
	for index, value := range values {
		fields[index] = fmt.Sprintf("0x%02x", value)
	}
	return "{" + strings.Join(fields, ", ") + "}"
}

// cStringLiteral spells text as a C string literal.
func cStringLiteral(text string) string {
	var out strings.Builder
	out.WriteByte('"')
	for _, r := range []byte(text) {
		switch {
		case r == '"' || r == '\\':
			out.WriteByte('\\')
			out.WriteByte(r)
		case r < 0x20 || r >= 0x7f:
			fmt.Fprintf(&out, "\\%03o", r)
		default:
			out.WriteByte(r)
		}
	}
	out.WriteByte('"')
	return out.String()
}

// testPortLoader builds the loader's test and runs it where the host runs
// target's programs: over a synthetic disc, and over the player's disc
// (scus-94221.bin at the repository's root) when it is there.
func (p project) testPortLoader(dir, target string, jobs int) error {
	if failed, err := p.runPortBuild(dir, "loader_test.log", jobs, "fft_loader_test"); err != nil || len(failed) > 0 {
		return fmt.Errorf("port %s: the loader test does not build (%s): %v", target, p.relative(filepath.Join(dir, "loader_test.log")), err)
	}
	program := filepath.Join(dir, "fft_loader_test")
	if !portRunsHere(target) {
		fmt.Printf("port %s: loader test built (%s.exe), to run on its system\n", target, p.relative(program))
		return nil
	}
	arguments := []string{filepath.Join(dir, "test")}
	bin := filepath.Join(p.root, targetInput)
	_, binErr := os.Stat(bin)
	if binErr == nil {
		arguments = append(arguments, bin)
	}
	if err := os.MkdirAll(arguments[0], 0o755); err != nil {
		return err
	}
	output, err := exec.Command(program, arguments...).CombinedOutput()
	if writeErr := os.WriteFile(program+".out", output, 0o644); writeErr != nil {
		return writeErr
	}
	var lines []string
	passed := false
	for _, line := range strings.Split(string(output), "\n") {
		if line == "loader test: passed" {
			passed = true
		} else if summary, ok := strings.CutPrefix(line, "loader test: "); ok {
			lines = append(lines, summary)
		}
	}
	if err != nil || !passed {
		return fmt.Errorf("port %s: the loader test failed (%s): %v", target, p.relative(program+".out"), err)
	}
	for _, line := range lines {
		fmt.Printf("port %s: loader test: %s\n", target, line)
	}
	if binErr != nil {
		fmt.Printf("port %s: loader test: no %s at the repository's root, so the synthetic disc alone\n", target, targetInput)
	}
	return nil
}
