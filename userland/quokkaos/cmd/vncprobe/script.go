package main

import (
	"errors"
	"fmt"
	"strings"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/rfb"
)

var (
	// errScript is a -click or -drag that is not numbers.
	errScript = errors.New("vncprobe: -click is x,y and -drag x0,y0,x1,y1")
	// errType is -type text that is not printable ASCII (its keysyms are the
	// characters themselves only there).
	errType = errors.New("vncprobe: -type takes printable ASCII")
	// errKey is a -key that is not a named key or Control+<letter>.
	errKey = errors.New("vncprobe: -key is Escape, Return, BackSpace, Tab or Control+<a-z>")
)

// namedKeys are the keys -key presses, by name: their X keysyms.
var namedKeys = map[string]uint32{"Escape": 0xff1b, "Return": 0xff0d, "BackSpace": 0xff08, "Tab": 0xff09}

// dragSteps is how many moves a drag is made of: a desktop sees it move.
const dragSteps = 12

// script turns the flags into a viewer's events: the click, the drag (press,
// moves, release), each character typed, then the named key (each pressed
// and released).
func script(click, drag, typed, key string) ([]rfb.InputEvent, error) {
	var out []rfb.InputEvent
	if click != "" {
		var x, y int
		if _, err := fmt.Sscanf(click, "%d,%d", &x, &y); err != nil {
			return nil, errScript
		}
		out = append(out, rfb.InputEvent{X: x, Y: y, Buttons: 1}, rfb.InputEvent{X: x, Y: y})
	}
	if drag != "" {
		d, err := dragOf(drag)
		if err != nil {
			return nil, err
		}
		out = append(out, d...)
	}
	t, err := typedEvents(typed)
	if err != nil {
		return nil, err
	}
	k, err := keyEvents(key)
	if err != nil {
		return nil, err
	}
	return append(append(out, t...), k...), nil
}

// press is a key pressed and released.
func press(keysym uint32) []rfb.InputEvent {
	return []rfb.InputEvent{{Key: true, Keysym: keysym, Down: true}, {Key: true, Keysym: keysym}}
}

// typedEvents is each character of printable ASCII text pressed and released.
func typedEvents(typed string) ([]rfb.InputEvent, error) {
	var out []rfb.InputEvent
	for _, r := range typed {
		if r < 0x20 || r > 0x7e {
			return nil, errType
		}
		out = append(out, press(uint32(r))...) // #nosec G115 -- printable ASCII just above
	}
	return out, nil
}

// controlPrefix chords a letter with the left Control key.
const controlPrefix = "Control+"

// controlL is Control_L's keysym.
const controlL = 0xffe3

// keyEvents is the named key pressed and released, or a Control chord:
// Control down, the letter pressed and released, Control up ("": none).
func keyEvents(key string) ([]rfb.InputEvent, error) {
	if key == "" {
		return nil, nil
	}
	if letter, ok := strings.CutPrefix(key, controlPrefix); ok {
		if len(letter) != 1 || letter[0] < 'a' || letter[0] > 'z' {
			return nil, errKey
		}
		chord := []rfb.InputEvent{{Key: true, Keysym: controlL, Down: true}}
		chord = append(chord, press(uint32(letter[0]))...)
		return append(chord, rfb.InputEvent{Key: true, Keysym: controlL}), nil
	}
	sym, ok := namedKeys[key]
	if !ok {
		return nil, errKey
	}
	return press(sym), nil
}

func dragOf(drag string) ([]rfb.InputEvent, error) {
	var x0, y0, x1, y1 int
	if _, err := fmt.Sscanf(drag, "%d,%d,%d,%d", &x0, &y0, &x1, &y1); err != nil {
		return nil, errScript
	}
	out := []rfb.InputEvent{{X: x0, Y: y0}, {X: x0, Y: y0, Buttons: 1}}
	for i := 1; i <= dragSteps; i++ {
		out = append(out, rfb.InputEvent{X: x0 + (x1-x0)*i/dragSteps, Y: y0 + (y1-y0)*i/dragSteps, Buttons: 1})
	}
	return append(out, rfb.InputEvent{X: x1, Y: y1}), nil
}
