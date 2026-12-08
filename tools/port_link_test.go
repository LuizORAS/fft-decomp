package main

import (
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
		Functions: []functionSpec{{Addr: 0x80010000, Size: 8, Name: "main_tick"}},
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
	} {
		if got := binder.nativeName(test.module, test.name); got != test.want {
			t.Fatalf("native name of %s %s: %s", test.module, test.name, got)
		}
	}
}

func TestPortDataLabelsQualifyOnlyWhatMeansSeveralThings(t *testing.T) {
	bindings := []portBinding{
		{kind: portData, module: mainModuleID, name: "g_main_value", addr: 0x80010800},
		{kind: portData, module: "battle", name: "g_main_value", addr: 0x80010800},
		{kind: portData, module: "battle", name: "g_sound_pending", addr: 0x80067800},
		{kind: portData, module: "world", name: "g_sound_pending", addr: 0x800e0800},
		{kind: portData, module: "event-attack", name: "g_sound_pending", addr: 0x80067800},
		{kind: portData, module: "battle", name: "g_camera_coord", addr: 0x80067810},
		{kind: portData, module: "battle", name: "g_camera_coord", addr: 0x80067820},
	}
	labels := portDataLabels(bindings)
	for index, want := range []string{"g_main_value", "g_main_value", "battle.g_sound_pending", "world.g_sound_pending",
		"event_attack.g_sound_pending", "battle.g_camera_coord.80067810", "battle.g_camera_coord.80067820"} {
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
	traps := string(portTrapsSource("_", map[string]string{portTrapSymbol("world", "battle_helper"): "world calls battle_helper"}))
	for _, want := range []string{
		"void port_trap(const char *call) __attribute__((noreturn));\n",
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
