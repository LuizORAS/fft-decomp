package main

import (
	"fmt"
	"strings"
	"testing"
)

func TestSwitchesReadAndWriteCanonically(t *testing.T) {
	file, err := parseSwitches([]byte("# Switches.\ngroups:\n  - {name: rules, title: Rules}\n  - {name: screens, title: Screens}\nswitches:\n" +
		"  - {name: names, group: screens, when: load, title: \"Names, right\"}\n" +
		"  - {name: oil, group: rules, when: now, title: Oil, functions: [battle_b, battle_a]}\n"))
	if err != nil {
		t.Fatal(err)
	}
	want := "# Switches.\ngroups:\n  - {name: rules, title: Rules}\n  - {name: screens, title: Screens}\n\nswitches:\n" +
		"  - {name: oil, group: rules, when: now, title: Oil, functions: [battle_a, battle_b]}\n" +
		"  - {name: names, group: screens, when: load, title: \"Names, right\"}\n"
	if got := string(renderSwitches(file)); got != want {
		t.Fatalf("canonical form:\n%s", got)
	}
	if _, err := parseSwitches([]byte("groups: []\nswitches:\n  - {name: oil, kind: rules}\n")); err == nil {
		t.Fatal("an unknown key read")
	}
}

// switchesTestConfig is an edition that builds PORT over a BATTLE with two
// changed functions and one that is not, one edit, and the switches that hold
// them.
func switchesTestConfig() *projectConfig {
	battle := &moduleSpec{ID: "battle", path: "target/battle.yaml", Functions: []functionSpec{
		{Name: "battle_a", Change: []string{"FIX_BUGS"}}, {Name: "battle_b", Change: []string{"FIX_BUGS"}}, {Name: "battle_c"}}}
	return &projectConfig{
		Modules:  []*moduleSpec{battle},
		byID:     map[string]*moduleSpec{"battle": battle},
		Editions: &editionsFile{Editions: []buildEdition{{Name: "port", Options: []string{"FIX_BUGS", "PORT"}}}},
		Edits:    &editsFile{Edits: []dataEdit{{Module: "battle", Addr: 0x80067200, Bytes: []byte{1}, Option: "FIX_BUGS", Switch: "names"}}},
		Switches: &switchesFile{
			Groups: []switchGroup{{"rules", "Rules"}, {"screens", "Screens"}},
			Switches: []changeSwitch{
				{"oil", "rules", "now", "Oil", []string{"battle_a", "battle_b"}},
				{"names", "screens", "load", "Names", nil},
			}},
	}
}

func TestValidateSwitchesCoversEachChangeOnce(t *testing.T) {
	for _, test := range []struct {
		change func(*projectConfig)
		want   string // "" when the switches pass
	}{
		{func(*projectConfig) {}, ""},
		{func(c *projectConfig) { c.Switches.Switches[0].Functions = []string{"battle_a"} }, "target/battle.yaml battle: battle_b changes under FIX_BUGS, and no switch"},
		{func(c *projectConfig) { c.Switches.Switches[1].Functions = []string{"battle_a"} }, "battle_a is in oil and in names"},
		{func(c *projectConfig) { c.Switches.Switches[1].Functions = []string{"battle_c"} }, "holds battle_c, which is no function an option changes"},
		{func(c *projectConfig) { c.Modules[0].Functions[1].Name = "battle_a" }, "a name 2 changed functions share"},
		{func(c *projectConfig) { c.Edits.Edits[0].Switch = "" }, "the edit at battle 0x80067200 names \"\", which is no switch"},
		{func(c *projectConfig) { c.Edits.Edits[0].Switch = "oil" }, "the switch names holds no function, and no edit"},
		{func(c *projectConfig) { c.Switches.Switches[1].When = "later" }, "takes effect \"later\""},
		{func(c *projectConfig) { c.Switches.Switches[1].Group = "rules" }, "the group screens has no switch"},
		{func(c *projectConfig) { c.Switches.Switches[1].Group = "none" }, "is in \"none\", which is no group"},
		{func(c *projectConfig) { c.Switches.Switches[1].Name = "rules" }, "the switch rules has a name the file gives twice"},
		{func(c *projectConfig) { c.Switches.Groups[0].Name = "all" }, "the group all has a name"},
		{func(c *projectConfig) { c.Switches.Switches[1].Name = "Names" }, "is not a lowercase name with dashes"},
		{func(c *projectConfig) { c.Switches.Switches[1].Title = " " }, "the switch names has no title"},
		{func(c *projectConfig) { c.Switches = nil }, "no switch of target/switches.yaml holds it"},
		{func(c *projectConfig) { c.Editions.Editions[0].Options = []string{"FIX_BUGS"} }, "no edition of target/editions.yaml builds PORT"},
	} {
		config := switchesTestConfig()
		test.change(config)
		var problems []string
		validateSwitches(config, func(format string, args ...any) { problems = append(problems, fmt.Sprintf(format, args...)) })
		got := strings.Join(problems, "\n")
		if (test.want == "") != (got == "") || !strings.Contains(got, test.want) {
			t.Fatalf("want %q, got:\n%s", test.want, got)
		}
	}
}

func TestPortSwitchesTable(t *testing.T) {
	table, err := portSwitchesTable(switchesTestConfig(), &buildEdition{Name: "port"})
	if err != nil {
		t.Fatal(err)
	}
	for _, want := range []string{
		"const port_switch_group_t port_switch_groups[] = {\n    {\"rules\", \"Rules\"},\n    {\"screens\", \"Screens\"},\n};\nconst int port_switch_group_count = 2;\n",
		"const port_switch_t port_switches[] = {\n    {\"oil\", 0, PORT_SWITCH_NOW, \"Oil\"},\n    {\"names\", 1, PORT_SWITCH_LOAD, \"Names\"},\n};\nconst int port_switch_count = 2;\n",
		"int port_switch_on[] = {1, 1};\n",
	} {
		if !strings.Contains(string(table), want) {
			t.Fatalf("the table lacks %q:\n%s", want, table)
		}
	}
}

func TestRenameConfigFunctionFollowsTheSwitches(t *testing.T) {
	config := switchesTestConfig()
	if _, _, err := renameConfigFunction(config, "battle_a", "battle_oil"); err != nil {
		t.Fatal(err)
	}
	if got := config.Switches.Switches[0].Functions[0]; got != "battle_oil" {
		t.Fatalf("after the rename the switch holds %s", got)
	}
}
