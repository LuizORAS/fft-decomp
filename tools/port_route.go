// port_route.go is make port-route: the port's program over scus-94221.bin
// takes make smoke's route, a new game to the save it writes on a memory card
// image, then Continue from that save through Gariland to the world map's
// formation screen, and compares each step's picture with the emulator's of
// the same checkpoint. It then leaves the formation, turns off a change of
// the Developer's Cut that shows there and opens it again.
package main

import (
	"bytes"
	"context"
	"errors"
	"flag"
	"fmt"
	"os"
	"os/exec"
	"path/filepath"
	"strconv"
	"strings"
	"time"
)

// portRouteEnd is the line the program ends the route with, status 4.
const portRouteEnd = "port: the route's last step ends at frame "

// portRouteSave is what the memory card holds once the new game is saved:
// the name of the game's save file, as make smoke checks memcard1.mcd.
const portRouteSave = "BASCUS-94221"

// A step of the route (the program's --step): the function the game calls,
// the buttons tapped until then, the frames after, and the emulator's
// picture of the same checkpoint (a file of the session's directory under
// make smoke's), which must be the same pixel for pixel when same is set;
// lastColumn, what the picture's last column must show, or "".
type portRouteStep struct {
	function, buttons string
	frames            int
	shot              string
	same              bool
	lastColumn        string
}

// What a picture's last column shows.
const (
	portColumnDrawn = "drawn"
	portColumnBlack = "black"
)

// A session of make smoke, as far as the port goes: the program's options
// and its limit in frames.
type portRouteSession struct {
	name   string
	frames int
	args   []string
	steps  []portRouteStep
}

// The two sessions of tools/smoke.lua. The new game taps through the title,
// the name entry and Orbonne, where each turn of a player's unit chooses Wait
// and the first effect request plays Cure 4's effect (an effect file's
// code), then saves. Continue loads that save, fills Gariland's deployment,
// chooses Auto-battle and Save fading life on each turn of a player's unit,
// then on the world map opens WORLD's menu and chooses Formation. The title
// and the first battle's start are the same as the emulator's; the other
// pictures show the screens the timing moves, as the port's CD loads faster
// and its battles part from the emulator's. The last two steps are the
// port's own: Cross leaves the formation for WORLD's menu, where the switch
// full-screen-width goes off (--set-at, as step 6 ends), and Circle opens it
// again. Its last column, which the first opening draws, must then be black,
// as the original game leaves it: the change is turned while the game runs.
var portRouteSessions = []portRouteSession{
	{"new-game", 60000, []string{"--battle-wait", "--battle-effect", "0x004"}, []portRouteStep{
		{"opening.open_title_update_menu", "start", 90, "01-title.png", true, ""},
		{"world.world_name_run_entry_screen", "start", 60, "02-new-game-WORLD-name-entry-run-by-OPEN.png", false, ""},
		{"world.world_name_run_confirmation_menu", "start", 0, "", false, ""},
		{"battle.battle_state_run_game_loop", "circle,start", 240, "04-first-battle-BATTLE-main-loop.png", true, ""},
		{"effect-e004.effect_update_polar_mesh", "circle", 8, "05-effect-code.png", false, ""},
		{"event-card.card_save_run_menu", "circle", 60, "06-overlay-menu-CARD-OUT-save-screen.png", false, ""},
		{"event-card.card_file_write_buffer", "circle", 0, "", false, ""},
		{"", "", 630, "07-save-written.png", false, ""},
	}},
	{"world-map", 80000, []string{"--battle-deploy", "--battle-auto", "--world-formation", "--set-at", "step6:full-screen-width=off"}, []portRouteStep{
		{"opening.open_title_update_menu", "start", 90, "01-title.png", true, ""},
		{"world.world_card_run_menu_screen", "down,start", 60, "02-continue-WORLD-card-screen-run-by-OPEN.png", false, ""},
		{"event-attack.attack_deploy_run_screen", "circle", 90, "03-overlay-menu-ATTACK-OUT-deployment.png", false, ""},
		{"wldcore.wldcore_entrypoint", "circle", 300, "04-world-map-WLDCORE.png", false, ""},
		{"world.world_formation_run_screen", "circle", 90, "05-WORLD-menu-formation-screen.png", false, portColumnDrawn},
		{"world.world_menu_hide_world_map", "cross", 60, "", false, ""},
		{"world.world_formation_run_screen", "circle", 90, "", false, portColumnBlack},
	}},
}

// portRouteCommand is make port-route: after make build EDITION=port, the
// route of a port target's program, linux32's unless named, in
// build/port/TARGET/route, each session's output, pictures and the
// card there.
func (p project) portRouteCommand(args []string) error {
	flags := flag.NewFlagSet("port-route", flag.ContinueOnError)
	name := flags.String("edition", "port", "the edition that builds PORT whose program runs the route")
	target := flags.String("port-target", portDefaultTarget, "the port target whose program runs")
	if err := flags.Parse(args); err != nil {
		return err
	}
	if flags.NArg() != 0 {
		return errors.New("usage: tools port-route [--edition=E] [--port-target=T]")
	}
	config, err := p.loadProjectConfig()
	if err != nil {
		return err
	}
	port := config.portEdition(*name)
	if port == nil {
		return fmt.Errorf("edition %s does not build PORT", *name)
	}
	if !portRunsHere(*target) {
		return fmt.Errorf("the route runs the %s program, which this system does not run: make port-route runs it in the port's image", *target)
	}
	dir := filepath.Join(p.root, "build", port.Name, *target)
	program := filepath.Join(dir, portProgramName)
	if _, err := os.Stat(program); err != nil {
		return fmt.Errorf("no program %s: make build EDITION=%s PORT_TARGET=%s builds it", p.relative(program), port.Name, *target)
	}
	bin := filepath.Join(p.root, targetInput)
	if _, err := os.Stat(bin); err != nil {
		return fmt.Errorf("the route runs over %s at the repository's root: %v", targetInput, err)
	}
	smoke := p.portSmokeDir(config, port)
	route := filepath.Join(dir, "route")
	if err := os.RemoveAll(route); err != nil {
		return err
	}
	card := filepath.Join(route, "memcard1.mcd")
	for _, session := range portRouteSessions {
		shots := filepath.Join(route, session.name)
		if err := os.MkdirAll(shots, 0o755); err != nil {
			return err
		}
		run := append([]string{portSettingsReset, portSettingsAllOn, "--frames", strconv.Itoa(session.frames), "--card1", card, "--shots", shots}, session.args...)
		for _, step := range session.steps {
			run = append(run, "--step", fmt.Sprintf("%s:%s:%d", step.function, step.buttons, step.frames))
		}
		out := shots + ".out"
		ctx, cancel := context.WithTimeout(context.Background(), 20*time.Minute)
		output, err := exec.CommandContext(ctx, program, append(run, bin)...).CombinedOutput()
		cancel()
		if writeErr := os.WriteFile(out, output, 0o644); writeErr != nil {
			return writeErr
		}
		// The route's end is the last of the port's lines: what the game
		// printed itself comes out of its buffer at the exit, after it.
		lines := strings.Split(strings.TrimRight(string(output), "\n"), "\n")
		last := ""
		reached := map[int]string{}
		for _, line := range lines {
			if !strings.HasPrefix(line, "port: ") {
				continue
			}
			last = line
			var number int
			if _, scanErr := fmt.Sscanf(line, "port: step %d:", &number); scanErr == nil {
				reached[number] = line[strings.LastIndex(line, " at frame ")+len(" at frame "):]
			}
		}
		var exit *exec.ExitError
		if !errors.As(err, &exit) || exit.ExitCode() != 4 || !strings.HasPrefix(last, portRouteEnd) {
			return fmt.Errorf("port-route %s: the program did not take every step and end with \"%s...\" (%s): %v; %s",
				session.name, strings.TrimPrefix(portRouteEnd, "port: "), p.relative(out), err, strings.TrimPrefix(last, "port: "))
		}
		fmt.Printf("port-route %s: every step taken, the route ends at frame %s (%s)\n", session.name,
			strings.TrimPrefix(last, portRouteEnd), p.relative(out))
		for i, step := range session.steps {
			what := step.function
			if what == "" {
				what = fmt.Sprintf("%d frames", step.frames)
			} else {
				what += " at frame " + reached[i+1]
			}
			shot := filepath.Join(shots, fmt.Sprintf("step-%02d.png", i+1))
			if _, err := os.Stat(shot); err != nil {
				return fmt.Errorf("port-route %s: step %d wrote no picture: %v", session.name, i+1, err)
			}
			compared := ""
			if step.shot != "" && smoke != "" {
				reference := filepath.Join(smoke, session.name, step.shot)
				if _, err := os.Stat(reference); err == nil {
					differ, err := portShotDifference(shot, reference)
					if err != nil {
						return err
					}
					if step.same && differ > 0 {
						return fmt.Errorf("port-route %s: step %d's picture %s is not the emulator's %s: %d pixels differ",
							session.name, i+1, p.relative(shot), p.relative(reference), differ)
					}
					compared = fmt.Sprintf(", %d pixels differ from the emulator's %s", differ, step.shot)
					if differ == 0 {
						compared = ", the emulator's " + step.shot + " pixel for pixel"
					}
				}
			}
			if step.lastColumn != "" {
				drawn, height, err := portLastColumn(shot)
				if err != nil {
					return err
				}
				if (drawn > 0) != (step.lastColumn == portColumnDrawn) {
					return fmt.Errorf("port-route %s: step %d's picture %s has %d of %d pixels of its last column drawn, and it must be %s",
						session.name, i+1, p.relative(shot), drawn, height, step.lastColumn)
				}
				compared += fmt.Sprintf("; its last column is %s (%d of %d pixels)", step.lastColumn, drawn, height)
			}
			fmt.Printf("port-route %s: step %d, %s: %s%s\n", session.name, i+1, what, p.relative(shot), compared)
		}
		if session.name == "new-game" {
			data, err := os.ReadFile(card)
			if err != nil || !bytes.Contains(data, []byte(portRouteSave)) {
				return fmt.Errorf("port-route new-game: the card %s holds no save of the game (%s)", p.relative(card), portRouteSave)
			}
			fmt.Printf("port-route new-game: the card %s holds the game's save file %s\n", p.relative(card), portRouteSave)
		}
	}
	if smoke == "" {
		fmt.Printf("port-route: no PS1 edition has the port's options but %s, so its pictures are not compared\n", portOption)
	} else if _, err := os.Stat(smoke); err != nil {
		fmt.Printf("port-route: no pictures of the emulator in %s (make smoke), so the route's are not compared\n", p.relative(smoke))
	}
	return nil
}
