// port_switches.go reads, checks and canonically writes target/switches.yaml:
// the switches with which the native port turns each change of the
// Developer's Cut on and off at run time, by group. A PS1 edition builds its
// options in; the port holds both versions of each function an option changes
// (bindPort) and the bytes of each data edit (portLoaderTable), and a switch
// names the functions and the edits (their rows in edits.yaml name it) that
// go together. make build EDITION=port writes them for the program
// (build/<edition>/switches.c, src/port/changes.h).
package main

import (
	"bytes"
	"errors"
	"fmt"
	"maps"
	"os"
	"os/exec"
	"path/filepath"
	"regexp"
	"slices"
	"sort"
	"strings"
	"unicode/utf16"

	"gopkg.in/yaml.v3"
)

const switchesPath = modulesConfigDir + "/switches.yaml"

// portSwitchesName is the switches' table in build/<edition>.
const portSwitchesName = "switches.c"

// portSwitchAll is the name the program's settings give every switch.
const portSwitchAll = "all"

// switchesFile is target/switches.yaml.
type switchesFile struct {
	Comment  string
	Groups   []switchGroup
	Switches []changeSwitch
}

type switchGroup struct {
	Name  string `yaml:"name"`
	Title string `yaml:"title"`
}

// changeSwitch is a switch: Title says what the game does with it on, When
// when a change of it takes effect (switchWhens), Functions are the function
// rows it gives the Developer's Cut's version.
type changeSwitch struct {
	Name      string   `yaml:"name"`
	Group     string   `yaml:"group"`
	When      string   `yaml:"when"`
	Title     string   `yaml:"title"`
	Functions []string `yaml:"functions"`
}

type switchesYAML struct {
	Groups   []switchGroup  `yaml:"groups"`
	Switches []changeSwitch `yaml:"switches"`
}

// switchWhens are when a switch's change takes effect, each with its value in
// the program (port_switch_when_e).
var switchWhens = map[string]string{
	"now":     "PORT_SWITCH_NOW",
	"battle":  "PORT_SWITCH_BATTLE",
	"screen":  "PORT_SWITCH_SCREEN",
	"load":    "PORT_SWITCH_LOAD",
	"restart": "PORT_SWITCH_RESTART",
}

var switchNamePattern = regexp.MustCompile(`^[a-z][a-z0-9]*(-[a-z0-9]+)*$`)

func parseSwitches(data []byte) (*switchesFile, error) {
	decoder := yaml.NewDecoder(bytes.NewReader(data))
	decoder.KnownFields(true)
	var file switchesYAML
	if err := decoder.Decode(&file); err != nil {
		return nil, err
	}
	return &switchesFile{Comment: leadingComment(data), Groups: file.Groups, Switches: file.Switches}, nil
}

// renderSwitches writes the canonical form: the groups in the order written,
// then the switches by group, those of a group in the order written, each
// with its functions sorted, one flow mapping per line.
func renderSwitches(file *switchesFile) []byte {
	order := map[string]int{}
	for index, group := range file.Groups {
		order[group.Name] = index
	}
	switches := slices.Clone(file.Switches)
	sort.SliceStable(switches, func(i, j int) bool { return order[switches[i].Group] < order[switches[j].Group] })
	var out bytes.Buffer
	if file.Comment != "" {
		out.WriteString(file.Comment + "\n")
	}
	out.WriteString("groups:\n")
	for _, group := range file.Groups {
		fmt.Fprintf(&out, "  - {name: %s, title: %s}\n", yamlText(group.Name), yamlText(group.Title))
	}
	out.WriteString("\nswitches:\n")
	for _, s := range switches {
		fields := []string{"name: " + yamlText(s.Name), "group: " + yamlText(s.Group), "when: " + yamlText(s.When), "title: " + yamlText(s.Title)}
		if len(s.Functions) > 0 {
			functions := slices.Clone(s.Functions)
			sort.Strings(functions)
			for index, name := range functions {
				functions[index] = yamlText(name)
			}
			fields = append(fields, "functions: ["+strings.Join(functions, ", ")+"]")
		}
		fmt.Fprintf(&out, "  - {%s}\n", strings.Join(fields, ", "))
	}
	return out.Bytes()
}

// index is the switch name's place in the file, or -1.
func (file *switchesFile) index(name string) int {
	return slices.IndexFunc(file.Switches, func(s changeSwitch) bool { return s.Name == name })
}

// indexOfFunction is the place of the switch that holds the function name, or
// -1.
func (file *switchesFile) indexOfFunction(name string) int {
	return slices.IndexFunc(file.Switches, func(s changeSwitch) bool { return slices.Contains(s.Functions, name) })
}

// validateSwitches checks, when an edition builds PORT, that the switches
// cover the changes: each function row an option changes and each data edit in
// one switch, which exists; and that each switch and group has a name of its
// own, a title and something in it.
func validateSwitches(config *projectConfig, fail func(string, ...any)) {
	if !config.buildsPort() {
		if config.Switches != nil {
			fail("%s names the port's switches, and no edition of %s builds %s", switchesPath, editionsPath, portOption)
		}
		return
	}
	file := config.Switches
	if file == nil {
		file = &switchesFile{}
	}
	names, groups, used := map[string]bool{portSwitchAll: true}, map[string]bool{}, map[string]bool{}
	named := func(kind, name, title string) {
		switch {
		case !switchNamePattern.MatchString(name):
			fail("%s: the %s %q is not a lowercase name with dashes", switchesPath, kind, name)
		case names[name]:
			fail("%s: the %s %s has a name the file gives twice, or %q, which stands for every switch", switchesPath, kind, name, portSwitchAll)
		case strings.TrimSpace(title) == "":
			fail("%s: the %s %s has no title", switchesPath, kind, name)
		}
		names[name] = true
	}
	for _, group := range file.Groups {
		named("group", group.Name, group.Title)
		groups[group.Name] = true
	}
	changed := map[string]int{} // the rows an option changes, by name
	for _, m := range config.Modules {
		for _, f := range m.Functions {
			if len(f.Change) > 0 {
				changed[f.Name]++
			}
		}
	}
	edits := map[string]int{}
	if config.Edits != nil {
		for _, e := range config.Edits.Edits {
			if file.index(e.Switch) < 0 {
				fail("%s: the edit at %s names %q, which is no switch of %s", editsPath, e.where(), e.Switch, switchesPath)
			}
			edits[e.Switch]++
		}
	}
	holder := map[string]string{}
	for _, s := range file.Switches {
		named("switch", s.Name, s.Title)
		if !groups[s.Group] {
			fail("%s: the switch %s is in %q, which is no group of the file", switchesPath, s.Name, s.Group)
		}
		used[s.Group] = true
		if switchWhens[s.When] == "" {
			fail("%s: the switch %s takes effect %q, which is none of now, battle, screen, load and restart", switchesPath, s.Name, s.When)
		}
		if len(s.Functions) == 0 && edits[s.Name] == 0 {
			fail("%s: the switch %s holds no function, and no edit of %s names it", switchesPath, s.Name, editsPath)
		}
		for _, name := range s.Functions {
			switch {
			case changed[name] == 0:
				fail("%s: the switch %s holds %s, which is no function an option changes", switchesPath, s.Name, name)
			case changed[name] > 1:
				fail("%s: the switch %s holds %s, a name %d changed functions share; a switch names one", switchesPath, s.Name, name, changed[name])
			case holder[name] != "":
				fail("%s: %s is in %s and in %s", switchesPath, name, holder[name], s.Name)
			}
			holder[name] = s.Name
		}
	}
	for _, group := range file.Groups {
		if !used[group.Name] {
			fail("%s: the group %s has no switch", switchesPath, group.Name)
		}
	}
	for _, m := range config.Modules {
		for _, f := range m.Functions {
			if len(f.Change) > 0 && holder[f.Name] == "" {
				fail("%s %s: %s changes under %s, and no switch of %s holds it", m.path, m.ID, f.Name, strings.Join(f.Change, " and "), switchesPath)
			}
		}
	}
}

// portSwitchesTable is switches.c for edition: the groups and the switches,
// in the file's order, and each switch's state, on at first
// (src/port/changes.h).
func portSwitchesTable(config *projectConfig, edition *buildEdition) ([]byte, error) {
	file := config.Switches
	if file == nil {
		file = &switchesFile{}
	}
	var out, groups, switches bytes.Buffer
	fmt.Fprintf(&out, "/* Written by make build EDITION=%s from %s: the switches of the\n"+
		" * Developer's Cut's changes (src/port/changes.h). */\n#include \"changes.h\"\n\n", edition.Name, switchesPath)
	for _, group := range file.Groups {
		fmt.Fprintf(&groups, "    {%s, %s},\n", cStringLiteral(group.Name), cStringLiteral(group.Title))
	}
	for _, s := range file.Switches {
		group := slices.IndexFunc(file.Groups, func(g switchGroup) bool { return g.Name == s.Group })
		when := switchWhens[s.When]
		if group < 0 || when == "" {
			return nil, fmt.Errorf("%s: the switch %s has no group or no when (make check-config)", switchesPath, s.Name)
		}
		fmt.Fprintf(&switches, "    {%s, %d, %s, %s},\n", cStringLiteral(s.Name), group, when, cStringLiteral(s.Title))
	}
	writeCArray(&out, "port_switch_group_t", "port_switch_groups", groups.Bytes(), "{0}")
	fmt.Fprintf(&out, "const int port_switch_group_count = %d;\n\n", len(file.Groups))
	writeCArray(&out, "port_switch_t", "port_switches", switches.Bytes(), "{0}")
	fmt.Fprintf(&out, "const int port_switch_count = %d;\n\nint port_switch_on[] = {%s};\n",
		len(file.Switches), strings.TrimSuffix(strings.Repeat("1, ", max(len(file.Switches), 1)), ", "))
	return out.Bytes(), nil
}

// testPortSettings runs the program for its settings alone (--list-settings,
// which needs no disc): every switch of target/switches.yaml must be there,
// on; turned off and on again by itself (--set), each must turn its own
// functions and data edits and no other, as the program's jumps say; a
// settings file must take a name, a group and all in the order of its lines,
// leave out what it does not understand and say which line that is, in UTF-8
// or UTF-16; the list it writes must read back as the same settings; and a
// name that is no switch on the command line must end the program with status 2.
func (p project) testPortSettings(config *projectConfig, dir, target, program string) error {
	file := config.Switches
	if file == nil || len(file.Switches) == 0 {
		return nil
	}
	name := filepath.Join(dir, "test", "settings.txt")
	if err := os.MkdirAll(filepath.Dir(name), 0o755); err != nil {
		return err
	}
	failed := func(format string, args ...any) error {
		return fmt.Errorf("port %s: the program's settings: %s", target, fmt.Sprintf(format, args...))
	}
	// list runs the program over a settings file of these bytes: the switches
	// it lists as on, the list and what it said on stderr.
	list := func(settings []byte, options ...string) (map[string]bool, []byte, string, error) {
		if err := os.WriteFile(name, settings, 0o644); err != nil {
			return nil, nil, "", err
		}
		var stdout, stderr bytes.Buffer
		run := exec.Command(program, append([]string{"--settings", name, "--list-settings"}, options...)...)
		run.Stdout, run.Stderr = &stdout, &stderr
		if err := run.Run(); err != nil {
			return nil, nil, "", failed("--list-settings %s: %v\n%s", strings.Join(options, " "), err, stderr.String())
		}
		states, at := map[string]bool{}, 0
		for _, line := range strings.Split(stdout.String(), "\n") {
			setting, state, ok := strings.Cut(line, " = ")
			if !ok || strings.HasPrefix(line, "#") {
				continue
			}
			if at >= len(file.Switches) || file.Switches[at].Name != setting || state != "on" && state != "off" {
				return nil, nil, "", failed("--list-settings lists \"%s\" where %s has another switch", line, switchesPath)
			}
			states[setting] = state == "on"
			at++
		}
		if at != len(file.Switches) {
			return nil, nil, "", failed("--list-settings lists %d switches of the %d", at, len(file.Switches))
		}
		return states, stdout.Bytes(), stderr.String(), nil
	}
	expect := func(what string, states map[string]bool, on func(changeSwitch) bool) error {
		for _, s := range file.Switches {
			if states[s.Name] != on(s) {
				return failed("%s: %s is on: %v, not %v", what, s.Name, states[s.Name], on(s))
			}
		}
		return nil
	}

	// Each switch by itself, off and on again.
	edits := map[string]int{}
	if config.Edits != nil {
		for _, e := range config.Edits.Edits {
			edits[e.Switch]++
		}
	}
	var options, want []string
	functions := 0
	for _, s := range file.Switches {
		turned := map[string]bool{}
		for _, m := range config.Modules {
			for _, f := range m.Functions {
				if slices.Contains(s.Functions, f.Name) {
					turned[f.Name] = true
				}
			}
		}
		functions += len(turned)
		for _, state := range []string{"off", "on"} {
			options = append(options, "--set", s.Name+"="+state)
			line := fmt.Sprintf("port: %s is %s: %d functions and %d data edits change", s.Name, state, len(turned), edits[s.Name])
			if len(turned) > 0 {
				line += ": " + strings.Join(slices.Sorted(maps.Keys(turned)), " ")
			}
			want = append(want, line)
		}
	}
	states, listed, said, err := list(nil, options...)
	if err != nil {
		return err
	}
	if err := expect("each switch turned off and on again", states, func(changeSwitch) bool { return true }); err != nil {
		return err
	}
	var got []string
	for _, line := range strings.Split(strings.TrimSpace(said), "\n") {
		if head, names, ok := strings.Cut(line, " change: "); ok {
			sorted := strings.Fields(names)
			sort.Strings(sorted)
			line = head + " change: " + strings.Join(sorted, " ")
		}
		got = append(got, line)
	}
	for index := range want {
		if index >= len(got) || got[index] != want[index] {
			return failed("--set %s said \"%s\", not \"%s\"", options[2*index+1], strings.Join(got[min(index, len(got)):min(index+1, len(got))], ""), want[index])
		}
	}

	// A file whose lines name all, a group and a switch, and two it leaves out.
	last := file.Switches[len(file.Switches)-1]
	first := file.Switches[0]
	text := fmt.Sprintf("# A comment\r\n%s = off\r\n\r\n  %s=ON  # its group\r\nno-such-switch = on\r\n%s = maybe\r\n%s = off",
		portSwitchAll, last.Group, first.Name, last.Name)
	mixed := func(s changeSwitch) bool { return s.Group == last.Group && s.Name != last.Name }
	wide := []byte{0xff, 0xfe}
	for _, unit := range utf16.Encode([]rune(text)) {
		wide = append(wide, byte(unit), byte(unit>>8))
	}
	for what, settings := range map[string][]byte{"a file in UTF-8": []byte("\xef\xbb\xbf" + text), "a file in UTF-16": wide} {
		states, output, said, err := list(settings)
		if err != nil {
			return err
		}
		if err := expect(what, states, mixed); err != nil {
			return err
		}
		if strings.Count(said, "left out") != 2 || !strings.Contains(said, "line 5: \"no-such-switch = on\"") || !strings.Contains(said, "line 6: \""+first.Name+" = maybe\"") {
			return failed("%s: lines 5 and 6 are to be left out, and the program said:\n%s", what, said)
		}
		again, repeated, said, err := list(output)
		if err != nil {
			return err
		}
		if err := expect("the list read back", again, mixed); err != nil {
			return err
		}
		if said != "" || !bytes.Equal(repeated, output) {
			return failed("the list read back gives another list\n%s", said)
		}
	}
	if err := os.WriteFile(name, listed, 0o644); err != nil {
		return err
	}
	var exit *exec.ExitError
	if err := exec.Command(program, "--settings", name, "--set", "no-such-switch=on", "--list-settings").Run(); !errors.As(err, &exit) || exit.ExitCode() != 2 {
		return failed("--set no-such-switch=on did not end the program with status 2: %v", err)
	}
	fmt.Printf("port %s: the program's settings: each of the %d switches turns its own functions and data edits, %d functions in all, and turns them back; its settings file reads back\n",
		target, len(file.Switches), functions)
	return nil
}
