package main

import (
	"errors"
	"fmt"
	"strings"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/rfb"
)

var (
	// errScript is a -click or -drag that is not numbers.
	errScript = errors.New("vncprobe: -click is x,y, -drag x0,y0,x1,y1 and -wheel x,y,n (n notches, not 0, at most 100)")
	// errRows is a -rows that is not five numbers that make a rectangle.
	errRows = errors.New("vncprobe: -rows is first,last,bytes-a-row,left,right: last after first, right after left, inside a row")
	// errType is -type text that is not printable ASCII (its keysyms are the
	// characters themselves only there).
	errType = errors.New("vncprobe: -type takes printable ASCII")
	// errKey is a -key that is not a named key or Control+<letter>.
	errKey = errors.New("vncprobe: -key is Escape, Return, BackSpace, Tab, F4, Super, Print, Up, Down, Page_Up, Page_Down, Control+<a-z>, Control+Shift+<a-z>, Super+Shift+<0-9>, or Alt+ or Super+ and one of those names")
)

// namedKeys are the keys -key presses, by name: their X keysyms.
var namedKeys = map[string]uint32{"Escape": 0xff1b, "Return": 0xff0d, "BackSpace": 0xff08, "Tab": 0xff09,
	"F4": 0xffc1, "Super": 0xffeb, "Up": 0xff52, "Down": 0xff54, "Page_Up": 0xff55, "Page_Down": 0xff56, "Print": 0xff61}

// dragSteps is how many moves a drag is made of: a desktop sees it move.
const dragSteps = 12

// wheelUp and wheelDown are RFB's buttons 4 and 5: one notch each press.
const (
	wheelUp   = 1 << 3
	wheelDown = 1 << 4
)

// request is what the flags ask for, as given.
type request struct {
	click  string // "x,y"
	double bool   // the click twice in a row: a double click
	right  bool   // the click with the right button (RFB's bit 2), not the left
	move   string // "x,y": the pointer put there, no button: a hover
	wheel  string // "x,y,n": n notches at (x, y), down when positive
	drag   string // "x0,y0,x1,y1"
	typed  string
	key    string
}

// script turns the flags into a viewer's events: the click (twice for a
// double click), the wheel's notches, the drag (press, moves, release), each
// character typed, then the named key (each pressed and released).
func script(r request) ([]rfb.InputEvent, error) {
	out, err := pointerEvents(r)
	if err != nil {
		return nil, err
	}
	t, err := typedEvents(r.typed)
	if err != nil {
		return nil, err
	}
	k, err := keyEvents(r.key)
	if err != nil {
		return nil, err
	}
	return append(append(out, t...), k...), nil
}

// pointerEvents is the click, the move, the wheel and the drag, in that order.
func pointerEvents(r request) ([]rfb.InputEvent, error) {
	var out []rfb.InputEvent
	if r.click != "" {
		var x, y int
		if _, err := fmt.Sscanf(r.click, "%d,%d", &x, &y); err != nil {
			return nil, errScript
		}
		out = append(out, clickOf(x, y, r.right)...)
		if r.double {
			out = append(out, clickOf(x, y, r.right)...)
		}
	}
	if r.move != "" {
		var x, y int
		if _, err := fmt.Sscanf(r.move, "%d,%d", &x, &y); err != nil {
			return nil, errScript
		}
		out = append(out, rfb.InputEvent{X: x, Y: y})
	}
	w, err := wheelOf(r.wheel)
	if err != nil {
		return nil, err
	}
	d, err := dragOf(r.drag)
	if err != nil {
		return nil, err
	}
	return append(append(out, w...), d...), nil
}

// wheelMost bounds a -wheel's notches: a probe, not a flood.
const wheelMost = 100

// wheelOf is n notches of the wheel at (x, y): each a wheel button pressed
// and released, as a viewer sends them ("": none).
func wheelOf(wheel string) ([]rfb.InputEvent, error) {
	if wheel == "" {
		return nil, nil
	}
	var x, y, n int
	if _, err := fmt.Sscanf(wheel, "%d,%d,%d", &x, &y, &n); err != nil || n == 0 || n > wheelMost || n < -wheelMost {
		return nil, errScript
	}
	button := uint8(wheelDown)
	if n < 0 {
		button, n = wheelUp, -n
	}
	out := []rfb.InputEvent{{X: x, Y: y}}
	for range n {
		out = append(out, rfb.InputEvent{X: x, Y: y, Buttons: button}, rfb.InputEvent{X: x, Y: y})
	}
	return out, nil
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

// controlShiftPrefix chords a letter with the left Control and Shift keys
// (a terminal's paste, Control+Shift+v).
const controlShiftPrefix = "Control+Shift+"

// controlL and shiftL are Control_L's and Shift_L's keysyms.
const (
	controlL = 0xffe3
	shiftL   = 0xffe1
)

// controlChord is a lower-case letter pressed and released with Control
// held, and Shift too when asked.
func controlChord(letter string, shift bool) ([]rfb.InputEvent, error) {
	if len(letter) != 1 || letter[0] < 'a' || letter[0] > 'z' {
		return nil, errKey
	}
	chord := []rfb.InputEvent{{Key: true, Keysym: controlL, Down: true}}
	if shift {
		chord = append(chord, rfb.InputEvent{Key: true, Keysym: shiftL, Down: true})
	}
	chord = append(chord, press(uint32(letter[0]))...)
	if shift {
		chord = append(chord, rfb.InputEvent{Key: true, Keysym: shiftL})
	}
	return append(chord, rfb.InputEvent{Key: true, Keysym: controlL}), nil
}

// altL and superL are Alt_L's and Super_L's keysyms.
const (
	altL   = 0xffe9
	superL = 0xffeb
)

// superShiftPrefix chords a digit with the Windows and Shift keys: the
// screenshot tool's keys (Super+Shift+3, 4, 5).
const superShiftPrefix = "Super+Shift+"

// superShiftChord is a digit pressed and released with Super and Shift held.
func superShiftChord(digit string) ([]rfb.InputEvent, error) {
	if len(digit) != 1 || digit[0] < '0' || digit[0] > '9' {
		return nil, errKey
	}
	chord := []rfb.InputEvent{{Key: true, Keysym: superL, Down: true}, {Key: true, Keysym: shiftL, Down: true}}
	chord = append(chord, press(uint32(digit[0]))...)
	return append(chord, rfb.InputEvent{Key: true, Keysym: shiftL}, rfb.InputEvent{Key: true, Keysym: superL}), nil
}

// heldKeys are the keys a named key can be chorded with ("Alt+F4",
// "Super+Up"), by their prefix.
var heldKeys = map[string]uint32{"Alt+": altL, "Super+": superL}

// heldWith splits a chord into the named key and the keysym held with it
// (0: none).
func heldWith(key string) (string, uint32) {
	for prefix, sym := range heldKeys {
		if name, ok := strings.CutPrefix(key, prefix); ok {
			return name, sym
		}
	}
	return key, 0
}

// keyEvents is the named key pressed and released, or a chord: Control or
// Alt down, the key pressed and released, the modifier up ("": none).
func keyEvents(key string) ([]rfb.InputEvent, error) {
	if key == "" {
		return nil, nil
	}
	if letter, ok := strings.CutPrefix(key, controlShiftPrefix); ok {
		return controlChord(letter, true)
	}
	if letter, ok := strings.CutPrefix(key, controlPrefix); ok {
		return controlChord(letter, false)
	}
	if digit, ok := strings.CutPrefix(key, superShiftPrefix); ok {
		return superShiftChord(digit)
	}
	name, held := heldWith(key)
	sym, ok := namedKeys[name]
	if !ok {
		return nil, errKey
	}
	if held == 0 {
		return press(sym), nil
	}
	chord := append([]rfb.InputEvent{{Key: true, Keysym: held, Down: true}}, press(sym)...)
	return append(chord, rfb.InputEvent{Key: true, Keysym: held}), nil
}

// dragOf is a drag with the left button from one point to another ("": none).
func dragOf(drag string) ([]rfb.InputEvent, error) {
	if drag == "" {
		return nil, nil
	}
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

// clickOf is a press and a release at (x, y): the left button, or the right
// one (RFB's bit 2).
func clickOf(x, y int, right bool) []rfb.InputEvent {
	button := uint8(1)
	if right {
		button = 4
	}
	return []rfb.InputEvent{{X: x, Y: y, Buttons: button}, {X: x, Y: y}}
}
