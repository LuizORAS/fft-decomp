package main

import (
	"fmt"
	"path/filepath"
	"strings"
	"testing"
)

func TestPortReadAndWriteCanonically(t *testing.T) {
	port, err := parsePort([]byte("# Pending.\npending:\n" +
		"  - {source: src/world/b.c, why: \"pins a register\"}\n" +
		"  - {source: src/battle/a.c, why: runs}\n"))
	if err != nil {
		t.Fatal(err)
	}
	want := "# Pending.\npending:\n" +
		"  - {source: src/battle/a.c, why: runs}\n" +
		"  - {source: src/world/b.c, why: \"pins a register\"}\n"
	if got := string(renderPort(port)); got != want {
		t.Fatalf("canonical form:\n%s", got)
	}
	empty, err := parsePort([]byte("pending: []\n"))
	if err != nil || string(renderPort(empty)) != "pending: []\n" {
		t.Fatalf("empty: %v %q", err, renderPort(empty))
	}
	if _, err := parsePort([]byte("pending:\n  - {file: src/battle/a.c, why: runs}\n")); err == nil {
		t.Fatal("an unknown key read")
	}
}

// portTestConfig has a BATTLE and a WORLD that share one source, a routine
// in assembly with its C twin and one without, a Psy-Q library function, and
// the dc and port editions.
func portTestConfig() *projectConfig {
	battle := &moduleSpec{ID: "battle", SourceDir: "src/battle", Functions: []functionSpec{
		{Name: "battle_a"},
		{Name: "battle_shared", Source: "src/shared/s/shared.c", SourceSymbol: "shared"},
		{Name: "battle_asm", Asm: "reads $sp"},
		{Name: "battle_twin", Asm: "traps", Twin: "src/battle/battle_twin.c"},
	}}
	world := &moduleSpec{ID: "world", SourceDir: "src/world", Functions: []functionSpec{
		{Name: "world_b"},
		{Name: "world_shared", Source: "src/shared/s/shared.c", SourceSymbol: "shared"},
		{Name: "DrawOTag", Source: "src/lib/psyq/libgpu/DrawOTag.c"},
	}}
	return &projectConfig{
		Modules: []*moduleSpec{battle, world},
		byID:    map[string]*moduleSpec{battle.ID: battle, world.ID: world},
		Editions: &editionsFile{Options: []buildOption{{Name: "FIX_BUGS", Why: "a"}, {Name: "PORT", Why: "b"}},
			Editions: []buildEdition{{Name: "dc", Title: "Developer's Cut", Options: []string{"FIX_BUGS"}},
				{Name: "port", Title: "Enhanced Edition", Options: []string{"FIX_BUGS", "PORT"}}}},
	}
}

func TestPortSourcesAndEditions(t *testing.T) {
	config := portTestConfig()
	got := strings.Join(config.portSources(), " ")
	if want := "src/battle/battle_a.c src/battle/battle_twin.c src/shared/s/shared.c src/world/world_b.c"; got != want {
		t.Fatalf("port sources: %s", got)
	}
	if !config.buildsPort() || config.portEdition("port") == nil {
		t.Fatal("the port edition builds PORT")
	}
	for _, name := range []string{"", "dc", "unknown"} {
		if config.portEdition(name) != nil {
			t.Fatalf("edition %q is no port edition", name)
		}
	}
	cmake := string(portSourcesCMake(config.portEdition("port"), []string{"src/battle/battle_a.c", "src/world/world_b.c"},
		[]string{"src/world/world_b.c"}, nil))
	want := "# Written by make build EDITION=port from target/.\n" +
		"set(FFT_PORT_OPTIONS FIX_BUGS PORT)\n" +
		"set(FFT_PORT_LOADER_TABLE ${CMAKE_CURRENT_LIST_DIR}/loader_table.c)\nset(FFT_PORT_SWITCHES ${CMAKE_CURRENT_LIST_DIR}/switches.c)\n" +
		"set(FFT_PORT_SOURCES\n    src/battle/battle_a.c\n    src/world/world_b.c)\n" +
		"set(FFT_PORT_CHANGED_SOURCES\n    src/world/world_b.c)\n" +
		"set(FFT_PORT_PENDING)\n"
	if cmake != want {
		t.Fatalf("sources.cmake:\n%s", cmake)
	}
}

func TestPortChangedSourcesAreThoseOfTheRowsAnOptionChanges(t *testing.T) {
	config := portTestConfig()
	sources := config.portSources()
	if changed := config.portChangedSources(sources); len(changed) != 0 {
		t.Fatalf("no row changes: %q", changed)
	}
	config.byID["world"].function("world_shared").Change = []string{"FIX_BUGS"}
	config.byID["battle"].function("battle_a").Change = []string{"FIX_BUGS"}
	got := strings.Join(config.portChangedSources(sources), " ")
	if want := "src/battle/battle_a.c src/shared/s/shared.c"; got != want || len(sources) != 4 {
		t.Fatalf("changed sources: %s of %q", got, sources)
	}
	if pending := config.portChangedSources([]string{"src/world/world_b.c"}); len(pending) != 0 {
		t.Fatalf("a source the port does not compile: %q", pending)
	}
}

func TestPortTargetSelection(t *testing.T) {
	for selection, want := range map[string]string{"": "linux32 linux64 win32 win64", "win32": "win32", "win32 linux32": "linux32 win32", " linux64 ": "linux64"} {
		targets, err := portTargetSelection(selection)
		if got := strings.Join(targets, " "); err != nil || got != want {
			t.Fatalf("%q: %q %v, want %q", selection, got, err, want)
		}
	}
	if _, err := portTargetSelection("linux32 macos"); err == nil || !strings.Contains(err.Error(), "unknown port target macos: the port builds linux32, linux64, win32, win64") {
		t.Fatalf("unknown target: %v", err)
	}
}

func TestValidatePort(t *testing.T) {
	cases := []struct {
		name    string
		pending []portPending
		want    string
	}{
		{"good", []portPending{{Source: "src/battle/battle_a.c", Why: "pins"}, {Source: "src/shared/s/shared.c", Why: "runs"}}, ""},
		{"asm", []portPending{{Source: "src/battle/battle_asm.s", Why: "x"}}, "battle_asm.s is no source the port compiles"},
		{"twin", []portPending{{Source: "src/battle/battle_twin.c", Why: "pins"}}, ""},
		{"library", []portPending{{Source: "src/lib/psyq/libgpu/DrawOTag.c", Why: "x"}}, "DrawOTag.c is no source the port compiles"},
		{"unknown", []portPending{{Source: "src/battle/none.c", Why: "x"}}, "none.c is no source the port compiles"},
		{"twice", []portPending{{Source: "src/world/world_b.c", Why: "x"}, {Source: "src/world/world_b.c", Why: "y"}}, "world_b.c appears twice"},
		{"no why", []portPending{{Source: "src/world/world_b.c", Why: " "}}, "world_b.c does not say why"},
	}
	for _, c := range cases {
		config := portTestConfig()
		config.Port = &portFile{Pending: c.pending}
		var problems []string
		validatePort(config, func(format string, args ...any) { problems = append(problems, fmt.Sprintf(format, args...)) })
		got := strings.Join(problems, "; ")
		if c.want == "" && got != "" || c.want != "" && !strings.Contains(got, c.want) {
			t.Fatalf("%s: got %q, want %q", c.name, got, c.want)
		}
	}
	config := portTestConfig()
	config.Editions.Editions = config.Editions.Editions[:1]
	config.Port = &portFile{}
	var problems []string
	validatePort(config, func(format string, args ...any) { problems = append(problems, fmt.Sprintf(format, args...)) })
	if len(problems) != 1 || !strings.Contains(problems[0], "no edition of target/editions.yaml builds PORT") {
		t.Fatalf("without a port edition: %q", problems)
	}
}

func TestValidatePortPsyqSources(t *testing.T) {
	config := portTestConfig()
	var problems []string
	validatePortPsyqSources(config, func(format string, args ...any) { problems = append(problems, fmt.Sprintf(format, args...)) })
	if len(problems) != len(portPsyqSources) {
		t.Fatalf("a configuration without the libraries: %d problems for %d sources", len(problems), len(portPsyqSources))
	}
	m := config.Modules[0]
	for _, compiled := range portPsyqSources {
		source := psyqLibraryDir + compiled
		if strings.HasSuffix(compiled, "/") {
			source += "Gs.c"
		}
		m.Functions = append(m.Functions, functionSpec{Addr: 0x80070000 + uint32(len(m.Functions))*4, Size: 4, Name: "psyq_" + filepath.Base(source), Source: source})
	}
	problems = nil
	validatePortPsyqSources(config, func(format string, args ...any) { problems = append(problems, fmt.Sprintf(format, args...)) })
	if len(problems) != 0 {
		t.Fatalf("each source a function's: %q", problems)
	}
	if !portCompilesPsyq(psyqLibraryDir+"libgs/GsSortPoly.c") || portCompilesPsyq(psyqLibraryDir+"libgpu/DrawOTag.c") || portCompilesPsyq("src/battle/libgs/x.c") {
		t.Fatal("portCompilesPsyq")
	}
}

func TestNinjaFailures(t *testing.T) {
	log := "[1/3] Building C object CMakeFiles/fft.dir/__/battle/a.c.o\n" +
		"FAILED: CMakeFiles/fft.dir/__/battle/b.c.o \n" +
		"/usr/bin/gcc -c b.c\n" +
		"b.c:1:1: error: x\n" +
		"FAILED: CMakeFiles/fft.dir/__/world/c.c.o\n" +
		"ninja: build stopped: cannot make progress due to previous errors.\n"
	got := strings.Join(ninjaFailures([]byte(log)), " ")
	if want := "CMakeFiles/fft.dir/__/battle/b.c.o CMakeFiles/fft.dir/__/world/c.c.o"; got != want {
		t.Fatalf("failures: %s", got)
	}
}

func TestCompileOutput(t *testing.T) {
	command := "/usr/bin/gcc -DPORT -m32 -o CMakeFiles/fft.dir/work/src/battle/a.c.o -c /work/src/battle/a.c"
	if got := compileOutput(command); got != "CMakeFiles/fft.dir/work/src/battle/a.c.o" {
		t.Fatalf("output: %q", got)
	}
	if got := compileOutput("gcc -c a.c"); got != "" {
		t.Fatalf("no -o: %q", got)
	}
}
