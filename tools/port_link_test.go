package main

import (
	"bytes"
	"debug/dwarf"
	"encoding/binary"
	"fmt"
	"os"
	"path/filepath"
	"strings"
	"testing"
)

// portLinkTestConfig is MAIN, BATTLE with an EVENT overlay beside it, and
// WORLD, which links BATTLE as the game's does but is never in RAM with it.
// BATTLE and WORLD each run the shared sound_queue on a global of their own;
// BATTLE's two camera entries share one source, each with its own global.
func portLinkTestConfig() *projectConfig {
	main := &moduleSpec{ID: mainModuleID, Load: 0x80010000, Size: 0x1000,
		Functions: []functionSpec{{Addr: 0x80010000, Size: 8, Name: "main_tick"}, {Addr: 0x80010008, Size: 8, Name: "main"}},
		Data: []symbolSpec{{Addr: 0x80010800, Name: "g_main_value"},
			{Addr: 0x801bf000, Name: "main_attack_entry", In: "event-attack"},
			{Addr: 0x800e0000, Name: "main_world_sound_queue", In: "world"}},
		// WORLD's copy, which only an address names.
		Overrides: []overrideSpec{{Function: "main_tick", Name: "sound_queue", Addr: 0x800e0000}}}
	battle := &moduleSpec{ID: "battle", Load: 0x80067000, Size: 0x1000,
		Functions: []functionSpec{
			{Addr: 0x80067000, Size: 8, Name: "battle_helper"},
			{Addr: 0x80067010, Size: 8, Name: "sound_queue", Source: "src/shared/sound/sound_queue.c"},
			{Addr: 0x80067020, Size: 8, Name: "battle_camera_set_real"},
			{Addr: 0x80067030, Size: 8, Name: "battle_camera_set_zoom", Source: "src/battle/battle_camera_set_real.c", SourceSymbol: "battle_camera_set_real"},
		},
		Data: []symbolSpec{{Addr: 0x80067800, Name: "g_sound_pending"}, {Addr: 0x80067810, Name: "g_camera_coord"}},
		Overrides: []overrideSpec{
			{Function: "battle_camera_set_zoom", Name: "g_camera_coord", Addr: 0x80067820},
			{Function: "battle_helper", Name: "helper_alias", Addr: 0x80067010},
		}}
	world := &moduleSpec{ID: "world", Load: 0x800e0000, Size: 0x1000, Links: []string{"battle"},
		Functions: []functionSpec{
			{Addr: 0x800e0000, Size: 8, Name: "sound_queue", Source: "src/shared/sound/sound_queue.c"},
			{Addr: 0x800e0010, Size: 8, Name: "world_copy_of_battle_code"},
		},
		Data:    []symbolSpec{{Addr: 0x800e0800, Name: "g_sound_pending"}},
		Imports: []symbolSpec{{Addr: 0x801bf000, Name: "attack_entry"}},
		// BATTLE's helper starts at WORLD's 0x80067000 only while BATTLE is
		// loaded, which it never is with WORLD.
		Overrides: []overrideSpec{{Function: "world_copy_of_battle_code", Name: "g_world_flags", Addr: 0x80067000}},
	}
	// The resolution's own address: the override changes nothing.
	world.Overrides = append(world.Overrides, overrideSpec{Function: "world_copy_of_battle_code", Name: "battle_helper", Addr: 0x80067000})
	attack := &moduleSpec{ID: "event-attack", Load: 0x801bf000, Size: 0x1000, Links: []string{"battle"},
		Functions: []functionSpec{{Addr: 0x801bf000, Size: 8, Name: "attack_entry"}}}
	config := &projectConfig{Modules: []*moduleSpec{main, battle, world, attack},
		RAM: &ramMap{States: []ramState{
			{Name: "battle", Windows: []string{"main", "battle", "companion"}},
			{Name: "world", Windows: []string{"main", "world"}},
		}},
		windows: map[string]string{mainModuleID: "main", "battle": "battle", "world": "world", "event-attack": "companion"},
		byID:    map[string]*moduleSpec{}}
	for _, m := range config.Modules {
		config.byID[m.ID] = m
	}
	return config
}

func TestPortBinderBindsAsThePS1LinkInRAMTogether(t *testing.T) {
	config := portLinkTestConfig()
	binder := newPortBinder(config)
	row := func(module, name string) (*moduleSpec, *functionSpec) {
		m := config.byID[module]
		return m, m.function(name)
	}
	for _, test := range []struct {
		module, function, name string
		want                   portBinding
	}{
		{"battle", "sound_queue", "g_sound_pending", portBinding{kind: portData, module: "battle", addr: 0x80067800}},
		{"world", "sound_queue", "g_sound_pending", portBinding{kind: portData, module: "world", addr: 0x800e0800}},
		{"battle", "battle_camera_set_real", "g_camera_coord", portBinding{kind: portData, module: "battle", addr: 0x80067810}},
		{"battle", "battle_camera_set_zoom", "g_camera_coord", portBinding{kind: portData, module: "battle", addr: 0x80067820}},
		{"battle", "battle_helper", "helper_alias", portBinding{kind: portFunction, module: "battle", name: "sound_queue"}},
		{"world", "world_copy_of_battle_code", "battle_helper", portBinding{kind: portTrap, module: "battle", name: "battle_helper"}},
		{"event-attack", "attack_entry", "battle_helper", portBinding{kind: portFunction, module: "battle", name: "battle_helper"}},
		{"event-attack", "attack_entry", "g_main_value", portBinding{kind: portData, module: mainModuleID, addr: 0x80010800}},
		{mainModuleID, "main_tick", "main_attack_entry", portBinding{kind: portFunction, module: "event-attack", name: "attack_entry"}},
		{mainModuleID, "main_tick", "sound_queue", portBinding{kind: portFunction, module: "world", name: "sound_queue"}},
		{"world", "world_copy_of_battle_code", "attack_entry", portBinding{kind: portTrap, module: "event-attack", name: "attack_entry"}},
		{"world", "world_copy_of_battle_code", "g_world_flags", portBinding{kind: portData, module: "world", addr: 0x80067000}},
	} {
		m, f := row(test.module, test.function)
		if got, ok := binder.bind(m, f, test.name); !ok || got != test.want {
			t.Fatalf("%s %s %s: %+v %v, want %+v", test.module, test.function, test.name, got, ok, test.want)
		}
	}
	if _, ok := binder.bind(config.byID["battle"], config.byID["battle"].function("battle_helper"), "g_nowhere"); ok {
		t.Fatal("a name no row has binds")
	}
	for _, test := range []struct{ module, name, want string }{
		{"battle", "battle_helper", "battle_helper"},
		{"battle", "sound_queue", "battle.sound_queue"},
		{"world", "sound_queue", "world.sound_queue"},
		{"event-attack", "attack_entry", "attack_entry"},
		{mainModuleID, "main", "main.main"},
	} {
		if got := binder.nativeName(test.module, test.name); got != test.want {
			t.Fatalf("native name of %s %s: %s", test.module, test.name, got)
		}
	}
}

func TestPortDataLabelsQualifyWhatMeansSeveralThingsOrALibraryTakes(t *testing.T) {
	bindings := []portBinding{
		{kind: portData, module: mainModuleID, name: "g_main_value", addr: 0x80010800},
		{kind: portData, module: "battle", name: "g_main_value", addr: 0x80010800},
		{kind: portData, module: "battle", name: "g_sound_pending", addr: 0x80067800},
		{kind: portData, module: "world", name: "g_sound_pending", addr: 0x800e0800},
		{kind: portData, module: "event-attack", name: "g_sound_pending", addr: 0x80067800},
		{kind: portData, module: "battle", name: "g_camera_coord", addr: 0x80067810},
		{kind: portData, module: "battle", name: "g_camera_coord", addr: 0x80067820},
		{kind: portData, module: "world", name: "GsDRAWENV", addr: 0x800f0000},
	}
	labels := portDataLabels(bindings, map[string]bool{"GsDRAWENV": true})
	for index, want := range []string{"g_main_value", "g_main_value", "battle.g_sound_pending", "world.g_sound_pending",
		"event_attack.g_sound_pending", "battle.g_camera_coord.80067810", "battle.g_camera_coord.80067820",
		"world.GsDRAWENV"} {
		if got := labels[bindings[index]]; got != want {
			t.Fatalf("label of %+v: %s, want %s", bindings[index], got, want)
		}
	}
}

func TestPortLinkFilesNameEachSymbolWithTheTargetsPrefix(t *testing.T) {
	if got := string(portRenameLines("_", map[string]string{"sound_queue": "world.sound_queue", "g_a": "world.g_a"})); got != "_g_a _world.g_a\n_sound_queue _world.sound_queue\n" {
		t.Fatalf("renames:\n%s", got)
	}
	globals := string(portGlobalsScript("", map[string]uint32{"world.g_a": 0x800e0800, "g_main_value": 0x80010800}))
	if !strings.Contains(globals, "\"g_main_value\" = 0x80010800;\n\"world.g_a\" = 0x800e0800;\n") {
		t.Fatalf("globals:\n%s", globals)
	}
	traps := string(portTrapsSource("_", "port_trap", map[string]string{portTrapSymbol("world", "battle_helper"): "world calls battle_helper"}))
	for _, want := range []string{
		"void port_trap(const char *call) __asm__(\"_port_trap\") __attribute__((noreturn));\n",
		"void trap_0(void) __asm__(\"_trap.world.battle_helper\");\nvoid trap_0(void) {\n    port_trap(\"world calls battle_helper\");\n}\n",
	} {
		if !strings.Contains(traps, want) {
			t.Fatalf("traps lack %q:\n%s", want, traps)
		}
	}
	dir := t.TempDir()
	if err := os.WriteFile(filepath.Join(dir, "CMakeCache.txt"), []byte("//comment\nCMAKE_OBJCOPY:FILEPATH=/usr/bin/objcopy\n"), 0o644); err != nil {
		t.Fatal(err)
	}
	if got, err := cmakeCacheValue(dir, "CMAKE_OBJCOPY"); err != nil || got != "/usr/bin/objcopy" {
		t.Fatalf("objcopy %q %v", got, err)
	}
	if _, err := cmakeCacheValue(dir, "CMAKE_NM"); err == nil {
		t.Fatal("a variable the cache lacks")
	}
}

func TestPortBridgesPassWhatTheirFunctionsTake(t *testing.T) {
	bridges := string(portBridgesSource(map[string]bool{"VSync": true, "OpenEvent": true, "printf": true}))
	if !strings.HasSuffix(bridges, "\n\nPORT_BRIDGE_CALLBACK_4(0, \"OpenEvent\")\nPORT_BRIDGE(1, \"VSync\")\nPORT_BRIDGE_VARIADIC(2, \"printf\")\n") {
		t.Fatalf("bridges:\n%s", bridges)
	}
	word := &dwarf.IntType{BasicType: dwarf.BasicType{CommonType: dwarf.CommonType{ByteSize: 4, Name: "int"}}}
	callback := &dwarf.TypedefType{CommonType: dwarf.CommonType{Name: "f"}, Type: &dwarf.PtrType{Type: &dwarf.FuncType{}}}
	take := func(parameters ...dwarf.Type) portSignature {
		return portSignature{result: word, parameters: parameters, names: make([]string, len(parameters))}
	}
	for _, test := range []struct {
		name      string
		signature portSignature
		passes    bool
	}{
		{"VSync", take(word), true},
		{"VSyncCallback", take(callback), true},
		{"OpenEvent", take(word, word, word, callback), true},
		{"printf", portSignature{result: word, parameters: []dwarf.Type{word}, names: []string{""}, variadic: true}, true},
		{"LoadTPage", take(word, word, word, word, word, word, word), true},
		{"LoadTPage", take(word, word, word, word, word, word, word, word), false},
		{"VSyncCallback", take(word), false},
		{"NewCallback", take(callback), false},
		{"DMACallback", take(word, callback), true},
		{"port_thread_new", take(callback), true},
		{"OpenEvent", take(word, word, callback, word), false},
		{"FntPrint", portSignature{result: word, variadic: true}, false},
		{"VSync", take(&dwarf.StructType{StructName: "RECT"}), false},
		{"VSync", portSignature{result: &dwarf.FloatType{}}, false},
	} {
		if differ := portBridgeDifferences(map[string]portSignature{test.name: test.signature}); (len(differ) == 0) != test.passes {
			t.Errorf("%s: %v", test.name, differ)
		}
	}
}

func TestPsyqBindingNeverTakesASystemFunctionByChance(t *testing.T) {
	psyz := map[string]bool{"VSync": true, "psyz_open": true, "PS1_EnterCriticalSection": true}
	for _, test := range []struct{ name, target, way string }{
		{"VSync", "VSync", portPsyqPSYZ},
		{"open", "psyz_open", portPsyqRenamed},
		{"EnterCriticalSection", "PS1_EnterCriticalSection", portPsyqRenamed},
		{"memcpy", "memcpy", portPsyqSystem},
		{"csqrt", "", ""},
		{"GsSortSprite", "", ""},
	} {
		if target, way := psyqBinding(test.name, psyz); target != test.target || way != test.way {
			t.Fatalf("%s: %q %q, want %q %q", test.name, target, way, test.target, test.way)
		}
	}
}

func TestPortPlatformNames(t *testing.T) {
	psyz := map[string]bool{"Psyz_GteCommand": true, "VSync": true}
	for name, want := range map[string]bool{"Psyz_GteCommand": true, "port_restart_game_loop": true,
		"Psyz_GteMissing": false, "VSync": false, "g_port_value": false} {
		if got := portPlatformName(name, psyz); got != want {
			t.Fatalf("%s: %v, want %v", name, got, want)
		}
	}
}

// testArchive is a GNU archive whose symbol index names names, and one
// member.
func testArchive(names ...string) []byte {
	var index bytes.Buffer
	binary.Write(&index, binary.BigEndian, uint32(len(names)))
	for range names {
		binary.Write(&index, binary.BigEndian, uint32(8+60+0))
	}
	for _, name := range names {
		index.WriteString(name + "\x00")
	}
	if index.Len()%2 != 0 {
		index.WriteByte('\n')
	}
	var out bytes.Buffer
	out.WriteString("!<arch>\n")
	fmt.Fprintf(&out, "%-16s%-12s%-6s%-6s%-8s%-10d`\n", "/", "0", "0", "0", "0", index.Len())
	out.Write(index.Bytes())
	fmt.Fprintf(&out, "%-16s%-12s%-6s%-6s%-8s%-10d`\n", "a.o/", "0", "0", "0", "644", 2)
	out.WriteString("..")
	return out.Bytes()
}

func TestReadArchiveSymbolsTakesTheIndexsCNames(t *testing.T) {
	dir := t.TempDir()
	path := filepath.Join(dir, "lib.a")
	if err := os.WriteFile(path, testArchive("_VSync", "_psyz_open", "__imp__x"), 0o644); err != nil {
		t.Fatal(err)
	}
	symbols, err := readArchiveSymbols(path, "_")
	if err != nil || len(symbols) != 3 || !symbols["VSync"] || !symbols["psyz_open"] || !symbols["_imp__x"] {
		t.Fatalf("%v %v", symbols, err)
	}
	if symbols, err = readArchiveSymbols(path, ""); err != nil || !symbols["_VSync"] {
		t.Fatalf("%v %v", symbols, err)
	}
	if err := os.WriteFile(path, []byte("!<arch>\na.o/           0           0     0     644     2         `\n.."), 0o644); err != nil {
		t.Fatal(err)
	}
	if _, err := readArchiveSymbols(path, ""); err == nil {
		t.Fatal("an archive without a symbol index")
	}
}

func TestPortNativeSourceGivesEachRowItsFunction(t *testing.T) {
	sections := portGameSections(false)
	native := string(portNativeSource("", false, false, sections, []string{"battle_helper", "", "main.main", "battle_helper"},
		[]portChange{{0, "battle_helper", 5}}, 2))
	for _, want := range []string{
		"void PORT_GAME_CALL row_0(void) __asm__(\"battle_helper\");\nvoid PORT_GAME_CALL row_1(void) __asm__(\"main.main\");\n",
		"static const port_game_function_t natives[4] = {\n    row_0,\n    0,\n    row_1,\n    row_0,\n};\n",
		"row < 4 ? (uint32_t)(uintptr_t)natives[row] : 0;",
		"const port_game_function_t port_game_main = row_1;\n",
		"\".pushsection .text.sorted.fft_game_0,\\\"ax\\\",@progbits\\n\"\n        \".globl port_game_code_start\\n\"",
		"\".pushsection .text.sorted.fft_game_2,\\\"ax\\\",@progbits\\n\"",
		"void changed_0(void) __asm__(\"battle_helper.changed\");\nvoid original_0(void) __asm__(\"battle_helper.original\");\n",
		"const int port_changed_function_count = 1;\nconst port_changed_function_t port_changed_functions[] = {\n    { 0, 5, changed_0, original_0 },\n};\n",
		"void (*port_changed_targets[])(void) = {\n    changed_0,\n};\n",
		"\"battle_helper:\\n\"\n        \"jmp *port_changed_targets+0\\n\"\n        \".popsection\\n\");",
	} {
		if !strings.Contains(native, want) {
			t.Fatalf("native.c lacks %q:\n%s", want, native)
		}
	}
	wide := string(portNativeSource("", true, false, sections, []string{"battle_helper", "main.main"},
		[]portChange{{0, "battle_helper", 5}, {0, "battle_other", 5}}, 1))
	if want := "\"battle_other:\\n\"\n        \"jmp *port_changed_targets+8(%rip)\\n\"\n"; !strings.Contains(wide, want) {
		t.Fatalf("native.c of a 64-bit program lacks %q:\n%s", want, wide)
	}
	// A 64-bit Windows program: COFF, whose jumps are the wide ones.
	windows := string(portNativeSource("", true, true, portGameSections(true), []string{"battle_helper", "main.main"},
		[]portChange{{0, "battle_helper", 5}}, 1))
	for _, want := range []string{"__asm__(\"main.main\")", "\"jmp *port_changed_targets+0(%rip)\\n\"\n        \".text\\n\");"} {
		if !strings.Contains(windows, want) || strings.Contains(windows, "@function") {
			t.Fatalf("native.c of a 64-bit Windows program lacks %q:\n%s", want, windows)
		}
	}
	if none := string(portNativeSource("", false, false, sections, []string{"main.main"}, nil, 0)); strings.Contains(none, "jmp") ||
		!strings.Contains(none, "const int port_changed_function_count = 0;\n") {
		t.Fatalf("native.c without a changed row:\n%s", none)
	}
	coff := string(portNativeSource("_", false, true, portGameSections(true), []string{"main.main"}, nil, 0))
	for _, want := range []string{"__asm__(\"_main.main\")", "\".section .text$fft_game_0,\\\"x\\\"\\n\"", "\"_port_game_code_end:\\n\"", "\".text\\n\");"} {
		if !strings.Contains(coff, want) {
			t.Fatalf("native.c for COFF lacks %q:\n%s", want, coff)
		}
	}
	if got := string(portSectionLines([]string{".text", ".text.startup"}, sections[1])); got != ".text=.text.sorted.fft_game_1\n.text.startup=.text.sorted.fft_game_1\n" {
		t.Fatalf("section renames:\n%s", got)
	}
}
